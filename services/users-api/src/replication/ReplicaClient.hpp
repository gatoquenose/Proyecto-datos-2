#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "domain/Reservation.hpp"
#include "domain/User.hpp"

namespace tecflix::users {

// Copia completa del estado que se replica: usuarios activos y todas las reservas.
struct ReplicaSnapshot {
    std::vector<User> users;
    std::vector<Reservation> reservations;
};

// Canal hacia el otro nodo. Todos los métodos devuelven false (o nullopt) si el otro nodo no respondió:
// una réplica caída nunca debe impedir que este nodo atienda peticiones.
class IReplicaClient {
public:
    IReplicaClient() = default;
    IReplicaClient(const IReplicaClient&) = delete;
    IReplicaClient& operator=(const IReplicaClient&) = delete;
    IReplicaClient(IReplicaClient&&) = delete;
    IReplicaClient& operator=(IReplicaClient&&) = delete;
    virtual ~IReplicaClient() = default;

    virtual bool pushUser(const User& user) = 0;
    virtual bool pushUserRemoved(std::string_view userId) = 0;
    virtual bool pushReservation(const Reservation& reservation) = 0;
    [[nodiscard]] virtual std::optional<ReplicaSnapshot> fetchSnapshot() = 0;
};

// Replicación apagada (no hay otro nodo configurado): no copia nada.
class NullReplicaClient final : public IReplicaClient {
public:
    bool pushUser(const User& /*user*/) override { return true; }
    bool pushUserRemoved(std::string_view /*userId*/) override { return true; }
    bool pushReservation(const Reservation& /*reservation*/) override { return true; }
    [[nodiscard]] std::optional<ReplicaSnapshot> fetchSnapshot() override { return std::nullopt; }
};

}  // namespace tecflix::users
