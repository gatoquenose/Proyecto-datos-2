#pragma once

#include "domain/IReservationRepository.hpp"
#include "replication/ReplicaClient.hpp"

namespace tecflix::users {

// Igual que ReplicatedUserRepository, pero para las reservas de cuota.
class ReplicatedReservationRepository final : public IReservationRepository {
public:
    ReplicatedReservationRepository(IReservationRepository& inner, IReplicaClient& replica);

    bool add(const Reservation& reservation) override;
    void update(const Reservation& reservation) override;
    [[nodiscard]] std::optional<Reservation> find(std::string_view id) const override;
    [[nodiscard]] std::vector<Reservation> findActiveExpiredBy(std::int64_t now) const override;
    void forEach(const std::function<void(const Reservation&)>& visit) const override;

private:
    IReservationRepository& inner_;
    IReplicaClient& replica_;
};

}  // namespace tecflix::users
