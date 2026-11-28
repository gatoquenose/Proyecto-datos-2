#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

#include "replication/ReplicaClient.hpp"

namespace tecflix::users {

// Habla con el otro nodo por HTTP (endpoints /api/v1/internal/replication/...), con el token de servicio.
// Tiempos cortos: si el otro nodo no responde, se deja de intentar unos segundos para no frenar las peticiones.
class HttpReplicaClient final : public IReplicaClient {
public:
    HttpReplicaClient(std::string host, int port, std::string serviceToken,
                      std::chrono::milliseconds timeout = std::chrono::milliseconds{1500},
                      std::chrono::milliseconds pauseAfterFailure = std::chrono::milliseconds{5000});

    bool pushUser(const User& user) override;
    bool pushUserRemoved(std::string_view userId) override;
    bool pushReservation(const Reservation& reservation) override;
    [[nodiscard]] std::optional<ReplicaSnapshot> fetchSnapshot() override;

private:
    [[nodiscard]] bool paused() const;
    void pauseFromNow();
    [[nodiscard]] static std::int64_t nowMs();

    std::string host_;
    int port_;
    std::string serviceToken_;
    std::chrono::milliseconds timeout_;
    std::chrono::milliseconds pauseAfterFailure_;
    std::atomic<std::int64_t> pausedUntilMs_{0};
};

}  // namespace tecflix::users
