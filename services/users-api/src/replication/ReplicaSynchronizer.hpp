#pragma once

#include <cstddef>
#include <optional>

#include "domain/IUserRepository.hpp"
#include "replication/ReplicaClient.hpp"
#include "service/QuotaService.hpp"

namespace tecflix::users {

struct CatchUpReport {
    std::size_t users = 0;
    std::size_t reservations = 0;
};

// Aplica un usuario que llegó del otro nodo: si ya existe se actualizan sus campos cambiantes
// (email, contraseña y espacio usado); si no, se crea. No lo reenvía.
void applyReplicatedUser(IUserRepository& users, const User& user);

// Al arrancar: pide al otro nodo una copia completa y la aplica. Devuelve nullopt si el otro nodo no respondió
// (el servicio arranca igual con lo que tenga).
// Los usuarios eliminados mientras este nodo estaba caído no se eliminan aquí (limitación documentada).
[[nodiscard]] std::optional<CatchUpReport> catchUpFromPeer(IReplicaClient& peer, IUserRepository& users, QuotaService& quota);

}  // namespace tecflix::users
