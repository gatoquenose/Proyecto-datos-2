#include "replication/ReplicatedReservationRepository.hpp"

#include "replication/ReplicationSuppression.hpp"

namespace tecflix::users {

ReplicatedReservationRepository::ReplicatedReservationRepository(IReservationRepository& inner, IReplicaClient& replica)
    : inner_(inner), replica_(replica) {}

bool ReplicatedReservationRepository::add(const Reservation& reservation) {
    const bool added = inner_.add(reservation);
    if (added && !ReplicationSuppression::active()) {
        static_cast<void>(replica_.pushReservation(reservation));
    }
    return added;
}

void ReplicatedReservationRepository::update(const Reservation& reservation) {
    inner_.update(reservation);
    if (!ReplicationSuppression::active()) {
        static_cast<void>(replica_.pushReservation(reservation));
    }
}

std::optional<Reservation> ReplicatedReservationRepository::find(std::string_view id) const {
    return inner_.find(id);
}

std::vector<Reservation> ReplicatedReservationRepository::findActiveExpiredBy(std::int64_t now) const {
    return inner_.findActiveExpiredBy(now);
}

void ReplicatedReservationRepository::forEach(const std::function<void(const Reservation&)>& visit) const {
    inner_.forEach(visit);
}

}  // namespace tecflix::users
