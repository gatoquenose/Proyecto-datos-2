#include "replication/ReplicaSynchronizer.hpp"

#include "replication/ReplicationSuppression.hpp"

namespace tecflix::users {

void applyReplicatedUser(IUserRepository& users, const User& user) {
    const ReplicationSuppression suppression;
    if (users.findById(user.id)) {
        static_cast<void>(users.modify(user.id, [&user](User& current) {
            current.email = user.email;
            current.passwordHash = user.passwordHash;
            current.usedBytes = user.usedBytes;
        }));
        return;
    }
    static_cast<void>(users.add(user));
}

std::optional<CatchUpReport> catchUpFromPeer(IReplicaClient& peer, IUserRepository& users, QuotaService& quota) {
    const auto snapshot = peer.fetchSnapshot();
    if (!snapshot) {
        return std::nullopt;
    }
    CatchUpReport report;
    for (const User& user : snapshot->users) {
        applyReplicatedUser(users, user);
        ++report.users;
    }
    for (const Reservation& reservation : snapshot->reservations) {
        quota.applyReplicatedReservation(reservation);
        ++report.reservations;
    }
    return report;
}

}  // namespace tecflix::users
