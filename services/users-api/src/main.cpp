#include <httplib.h>

#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include "api/Cors.hpp"

#include "api/HealthController.hpp"
#include "api/InternalQuotaController.hpp"
#include "api/ServerSetup.hpp"
#include "api/TracedRouter.hpp"
#include "api/UsersController.hpp"
#include "auth/Argon2PasswordHasher.hpp"
#include "auth/UuidV4Generator.hpp"
#include "config/Config.hpp"
#include "config/ProcessEnvironment.hpp"
#include "replication/HttpReplicaClient.hpp"
#include "replication/ReplicaClient.hpp"
#include "replication/ReplicaSynchronizer.hpp"
#include "replication/ReplicatedReservationRepository.hpp"
#include "replication/ReplicatedUserRepository.hpp"
#include "replication/ReplicationController.hpp"
#include "service/QuotaService.hpp"
#include "service/ReservationSweeper.hpp"
#include "service/UserService.hpp"
#include "storage/BTree.hpp"
#include "storage/FilePageStore.hpp"
#include "storage/FileReservationRepository.hpp"
#include "storage/FileUserRepository.hpp"
#include "storage/FileWriteAheadLog.hpp"
#include "storage/IndexRebuilder.hpp"
#include "storage/LockedUserRepository.hpp"
#include "storage/UserFile.hpp"
#include "tecflix/auth/JwtSigner.hpp"
#include "tecflix/auth/JwtVerifier.hpp"
#include "tecflix/auth/SystemClock.hpp"
#include "tecflix/telemetry/GaugeRegistry.hpp"
#include "tecflix/telemetry/OtelHttpServerMetrics.hpp"
#include "tecflix/telemetry/ProcessGauges.hpp"
#include "tecflix/telemetry/TelemetrySetup.hpp"
#include "telemetry/ActivityTracker.hpp"
#include "telemetry/InstrumentedPageStore.hpp"
#include "telemetry/InstrumentedUserRepository.hpp"
#include "telemetry/OtelUsersMetrics.hpp"
#include "telemetry/TraceAwareIdGenerator.hpp"

namespace {

constexpr const char* kBindAddress = "0.0.0.0";
constexpr const char* kServiceVersion = "1.0.0";
constexpr const char* kUsersFileName = "users.dat";
constexpr const char* kIndexFileName = "users.idx";
constexpr const char* kWalFileName = "users.wal";
constexpr const char* kReservationsFileName = "reservations.dat";
constexpr const char* kReservationsIndexFileName = "reservations.idx";
constexpr std::string_view kRebuildIndexFlag = "--rebuild-index";
constexpr const char* kReadinessProbeId = "00000000-0000-0000-0000-000000000000";

// Log estructurado en JSON, una línea por evento.
void logEvent(std::ostream& stream, const std::string& level, const std::string& message) {
    stream << nlohmann::json{{"level", level}, {"service", "users-api"}, {"message", message}}.dump() << '\n' << std::flush;
}

std::string describe(const tecflix::users::RebuildReport& report) {
    return "registros leídos: " + std::to_string(report.recordsScanned) + ", indexados: " +
           std::to_string(report.indexed) + ", eliminados omitidos: " + std::to_string(report.deletedSkipped) +
           ", dañados omitidos: " + std::to_string(report.corruptSkipped) +
           ", duplicados omitidos: " + std::to_string(report.duplicatesSkipped);
}

// Mantenimiento manual: `users-api --rebuild-index` rehace users.idx desde users.dat y termina.
// Detener el servicio antes: no se debe reconstruir mientras otro proceso usa los archivos.
int rebuildIndexCommand(const std::filesystem::path& dataDirectory) {
    const tecflix::users::RebuildReport report =
        tecflix::users::rebuildUserIndexFile(dataDirectory / kUsersFileName, dataDirectory / kIndexFileName);
    logEvent(std::cout, "info", "índice reconstruido (" + describe(report) + ")");
    return report.corruptSkipped == 0 ? EXIT_SUCCESS : EXIT_FAILURE;  // 1 = hay registros dañados que revisar
}

// Medidores que se consultan periódicamente: los comunes (CPU, memoria, disco), el almacenamiento
// total de los usuarios y los usuarios activos.
struct Gauges {
    explicit Gauges(const opentelemetry::nostd::shared_ptr<opentelemetry::metrics::Meter>& meter) : registry(meter) {}

    tecflix::telemetry::GaugeRegistry registry;
    std::unique_ptr<tecflix::telemetry::ProcessSampler> process;
};

std::unique_ptr<Gauges> registerGauges(const opentelemetry::nostd::shared_ptr<opentelemetry::metrics::Meter>& meter,
                                       const std::filesystem::path& dataDirectory,
                                       const tecflix::users::IUserRepository& users,
                                       tecflix::users::ActivityTracker& activity) {
    auto gauges = std::make_unique<Gauges>(meter);
    gauges->process = tecflix::telemetry::registerProcessGauges(gauges->registry, dataDirectory);
    gauges->registry.addInteger("storage_used_bytes", "Bytes de cuota usados por todos los usuarios", "By",
                                [&users] { return static_cast<std::int64_t>(users.usageTotals().usedBytes); });
    gauges->registry.addInteger("storage_quota_bytes", "Bytes de cuota asignados a todos los usuarios", "By",
                                [&users] { return static_cast<std::int64_t>(users.usageTotals().quotaBytes); });
    gauges->registry.addInteger("active_users", "Usuarios con actividad en los últimos 15 minutos", "{user}",
                                [&activity] { return static_cast<std::int64_t>(activity.activeCount()); });
    return gauges;
}

}  // namespace

// Aquí se arma todo el servicio: cada pieza recibe lo que necesita por el constructor.
int main(int argc, char** argv) {
    using namespace tecflix::users;
    try {
        const ProcessEnvironment environment;
        const Config config = Config::fromEnvironment(environment);
        std::filesystem::create_directories(config.dataDirectory);
        if (argc > 1 && std::string_view{argv[1]} == kRebuildIndexFlag) {
            return rebuildIndexCommand(config.dataDirectory);
        }
        // Si el índice no coincide con users.dat (borrado, dañado o una caída a medias) se rehace antes de atender.
        if (const auto report = ensureUserIndex(config.dataDirectory / kUsersFileName, config.dataDirectory / kIndexFileName)) {
            logEvent(std::cerr, "warn", "el índice de usuarios estaba dañado o incompleto y se reconstruyó (" + describe(*report) + ")");
        }

        // La telemetría se enciende primero y se apaga al final (envía lo que quede pendiente).
        const tecflix::telemetry::TelemetrySetup telemetry{{config.serviceName, kServiceVersion, config.otlpEndpoint,
                                                            config.metricExportInterval,
                                                            {"http_request_duration_seconds",
                                                             "users_btree_search_duration_seconds"}}};
        const auto meter = telemetry.meter();
        tecflix::telemetry::OtelHttpServerMetrics httpMetrics{meter};
        OtelUsersMetrics usersMetrics{meter};

        const tecflix::auth::SystemClock clock;
        const UuidV4Generator uuids;
        const TraceAwareIdGenerator traceIds{uuids};  // para los errores: el id de la traza activa
        const Argon2PasswordHasher hasher{Argon2Params::interactive()};

        UserFile usersFile{config.dataDirectory / kUsersFileName};
        FilePageStore userPages{config.dataDirectory / kIndexFileName};
        InstrumentedPageStore measuredUserPages{userPages, usersMetrics};
        BTree index{measuredUserPages};
        FileWriteAheadLog userLog{config.dataDirectory / kWalFileName};
        FileUserRepository fileRepository{usersFile, index, userLog};
        // Si el proceso anterior cayó a mitad de una escritura, se termina antes de atender peticiones.
        if (fileRepository.recoverPending()) {
            logEvent(std::cerr, "warn", "se rehizo una operación de usuarios que había quedado a medias (WAL)");
        }
        LockedUserRepository lockedRepository{fileRepository};
        // Replicación con el otro nodo: sin USERS_PEER_HOST no copia nada (comportamiento de la V1).
        NullReplicaClient noReplica;
        std::unique_ptr<HttpReplicaClient> peerReplica;
        if (!config.peerHost.empty()) {
            peerReplica = std::make_unique<HttpReplicaClient>(config.peerHost, config.peerPort, config.serviceToken);
        }
        IReplicaClient& replica = peerReplica ? static_cast<IReplicaClient&>(*peerReplica) : noReplica;
        ReplicatedUserRepository replicatedRepository{lockedRepository, replica};
        InstrumentedUserRepository repository{replicatedRepository, usersMetrics};

        const tecflix::auth::JwtSigner signer{config.jwtSecret, clock, config.jwtLifetime};
        const tecflix::auth::JwtVerifier verifier{config.jwtSecret, clock};
        UserService service{repository, hasher, uuids, signer, config.defaultQuotaBytes};

        FilePageStore reservationPages{config.dataDirectory / kReservationsIndexFileName};
        BTree reservationIndex{reservationPages};
        FileReservationRepository reservations{config.dataDirectory / kReservationsFileName, reservationIndex};
        ReplicatedReservationRepository replicatedReservations{reservations, replica};
        QuotaService quota{repository, replicatedReservations, clock, config.reservationLifetime};
        if (peerReplica) {
            // Antes de atender, se pide al otro nodo todo lo que este se perdió mientras estuvo apagado.
            constexpr int kCatchUpAttempts = 3;
            std::optional<CatchUpReport> caught;
            for (int attempt = 1; attempt <= kCatchUpAttempts && !caught; ++attempt) {
                caught = catchUpFromPeer(*peerReplica, repository, quota);
                if (!caught && attempt < kCatchUpAttempts) {
                    std::this_thread::sleep_for(std::chrono::seconds{1});
                }
            }
            if (caught) {
                logEvent(std::cout, "info", "replicación: copia del otro nodo aplicada (" + std::to_string(caught->users) +
                                                " usuarios, " + std::to_string(caught->reservations) + " reservas)");
            } else {
                logEvent(std::cerr, "warn", "replicación: el otro nodo no respondió; se arranca con los datos locales");
            }
        }
        quota.expireDueReservations();  // al arrancar se recuperan las reservas que vencieron mientras estaba apagado
        const ReservationSweeper sweeper{quota, std::chrono::duration_cast<std::chrono::milliseconds>(config.reservationSweepInterval)};

        ActivityTracker activity{clock};
        const auto gauges = registerGauges(meter, config.dataDirectory, repository, activity);

        httplib::Server server;
        // Por defecto cpp-httplib usa pocos hilos y cada conexion keep-alive ocupa uno aunque este inactiva:
        // con muchos clientes las peticiones nuevas esperaban hasta que otra conexion se cerraba.
        {
            long threads = 64;
            if (const char* value = std::getenv("USERS_THREADS"); value != nullptr && *value != '\0') {
                const long parsed = std::strtol(value, nullptr, 10);
                if (parsed >= 2 && parsed <= 1024) threads = parsed;
            }
            server.new_task_queue = [threads] { return new httplib::ThreadPool(static_cast<std::size_t>(threads)); };
        }
        configureServer(server, traceIds);
        const char* originEnv = std::getenv("FRONTEND_ORIGIN");
        const std::string frontendOrigin = (originEnv && *originEnv) ? originEnv : "http://localhost:5173";
        tecflix::users::configureCors(server, frontendOrigin);
        // "Listo" = el archivo de usuarios responde (una búsqueda de prueba no falla).
        const HealthController health{[&repository] {
            static_cast<void>(repository.findById(kReadinessProbeId));
            return true;
        }, traceIds};
        health.registerRoutes(server);
        TracedRouter router{server, httpMetrics, traceIds, config.serviceName};
        const UsersController users{service, verifier, traceIds, activity, config.jwtLifetime};
        users.registerRoutes(router);
        const InternalQuotaController internalQuota{quota, config.serviceToken, traceIds};
        internalQuota.registerRoutes(router);
        const ReplicationController replication{repository, quota, config.serviceToken, traceIds};
        replication.registerRoutes(router);

        logEvent(std::cout, "info", "users-api escuchando en el puerto " + std::to_string(config.port));
        if (!server.listen(kBindAddress, config.port)) {
            logEvent(std::cerr, "error", "no se pudo abrir el puerto " + std::to_string(config.port));
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        logEvent(std::cerr, "error", error.what());
        return EXIT_FAILURE;
    }
}
