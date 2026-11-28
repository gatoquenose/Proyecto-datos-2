#include "replication/ReplicationController.hpp"

#include <exception>
#include <string_view>

#include "api/ApiResponses.hpp"
#include "api/BearerToken.hpp"
#include "api/HttpStatus.hpp"
#include "replication/ReplicaSynchronizer.hpp"
#include "replication/ReplicationJson.hpp"
#include "replication/ReplicationSuppression.hpp"
#include "tecflix/auth/ConstantTime.hpp"

namespace tecflix::users {

namespace {

constexpr std::string_view kBase = "/api/v1/internal/replication";

void sendNoContent(httplib::Response& response) {
    response.status = http_status::kNoContent;
}

}  // namespace

ReplicationController::ReplicationController(IUserRepository& users, QuotaService& quota, std::string serviceToken,
                                             const IIdGenerator& traceIds)
    : users_(users), quota_(quota), serviceToken_(std::move(serviceToken)), traceIds_(traceIds) {}

void ReplicationController::registerRoutes(TracedRouter& router) const {
    using Request = httplib::Request;
    using Response = httplib::Response;
    const std::string base{kBase};
    router.Put(base + "/users/:id", [this](const Request& req, Response& res) { putUser(req, res); });
    router.Delete(base + "/users/:id", [this](const Request& req, Response& res) { deleteUser(req, res); });
    router.Put(base + "/reservations/:id", [this](const Request& req, Response& res) { putReservation(req, res); });
    router.Get(base + "/snapshot", [this](const Request& req, Response& res) { snapshot(req, res); });
}

bool ReplicationController::authenticate(const httplib::Request& request, httplib::Response& response,
                                         const std::string& traceId) const {
    const std::string header = request.get_header_value("Authorization");
    const std::string_view token = bearerToken(header);
    if (token.empty()) {
        sendError(response, http_status::kUnauthorized, "MISSING_TOKEN", "Falta el token de servicio", traceId);
        return false;
    }
    if (!tecflix::auth::constantTimeEquals(token, serviceToken_)) {
        sendError(response, http_status::kUnauthorized, "INVALID_TOKEN", "El token de servicio no es válido", traceId);
        return false;
    }
    return true;
}

void ReplicationController::putUser(const httplib::Request& request, httplib::Response& response) const {
    const std::string traceId = traceIds_.next();
    if (!authenticate(request, response, traceId)) {
        return;
    }
    const auto body = readJsonBody(request, response, traceId);
    if (!body) {
        return;
    }
    try {
        const User user = userFromJson(*body);
        if (user.id != request.path_params.at("id")) {
            sendError(response, http_status::kBadRequest, "VALIDATION_ERROR", "El id no coincide con la ruta", traceId);
            return;
        }
        applyReplicatedUser(users_, user);
    } catch (const std::exception&) {
        sendError(response, http_status::kBadRequest, "VALIDATION_ERROR", "Usuario replicado inválido", traceId);
        return;
    }
    sendNoContent(response);
}

void ReplicationController::deleteUser(const httplib::Request& request, httplib::Response& response) const {
    const std::string traceId = traceIds_.next();
    if (!authenticate(request, response, traceId)) {
        return;
    }
    {
        const ReplicationSuppression suppression;
        static_cast<void>(users_.remove(request.path_params.at("id")));
    }
    sendNoContent(response);
}

void ReplicationController::putReservation(const httplib::Request& request, httplib::Response& response) const {
    const std::string traceId = traceIds_.next();
    if (!authenticate(request, response, traceId)) {
        return;
    }
    const auto body = readJsonBody(request, response, traceId);
    if (!body) {
        return;
    }
    try {
        const Reservation reservation = reservationFromJson(*body);
        if (reservation.id != request.path_params.at("id")) {
            sendError(response, http_status::kBadRequest, "VALIDATION_ERROR", "El id no coincide con la ruta", traceId);
            return;
        }
        quota_.applyReplicatedReservation(reservation);
    } catch (const std::exception&) {
        sendError(response, http_status::kBadRequest, "VALIDATION_ERROR", "Reserva replicada inválida", traceId);
        return;
    }
    sendNoContent(response);
}

void ReplicationController::snapshot(const httplib::Request& request, httplib::Response& response) const {
    const std::string traceId = traceIds_.next();
    if (!authenticate(request, response, traceId)) {
        return;
    }
    ReplicaSnapshot copy;
    users_.forEachUser([&copy](const User& user) { copy.users.push_back(user); });
    copy.reservations = quota_.snapshotReservations();
    sendJson(response, http_status::kOk, snapshotToJson(copy));
}

}  // namespace tecflix::users
