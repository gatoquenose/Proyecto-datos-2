#pragma once

#include <nlohmann/json.hpp>

#include "domain/Reservation.hpp"
#include "domain/User.hpp"
#include "replication/ReplicaClient.hpp"

namespace tecflix::users {

// Formato en que viajan los datos entre nodos. Los "...FromJson" lanzan std::invalid_argument
// (o una excepción de nlohmann) si falta un campo o tiene un valor imposible.
[[nodiscard]] nlohmann::json userToJson(const User& user);
[[nodiscard]] User userFromJson(const nlohmann::json& json);
[[nodiscard]] nlohmann::json reservationToJson(const Reservation& reservation);
[[nodiscard]] Reservation reservationFromJson(const nlohmann::json& json);
[[nodiscard]] nlohmann::json snapshotToJson(const ReplicaSnapshot& snapshot);
[[nodiscard]] ReplicaSnapshot snapshotFromJson(const nlohmann::json& json);

}  // namespace tecflix::users
