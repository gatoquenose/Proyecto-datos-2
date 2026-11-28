#include "replication/ReplicatedUserRepository.hpp"

#include "replication/ReplicationSuppression.hpp"

namespace tecflix::users {

ReplicatedUserRepository::ReplicatedUserRepository(IUserRepository& inner, IReplicaClient& replica)
    : inner_(inner), replica_(replica) {}

void ReplicatedUserRepository::replicate(std::string_view id) {
    if (ReplicationSuppression::active()) {
        return;
    }
    if (const auto user = inner_.findById(id)) {
        static_cast<void>(replica_.pushUser(*user));
    }
}

AddResult ReplicatedUserRepository::add(const User& user) {
    const AddResult result = inner_.add(user);
    if (result == AddResult::Added) {
        replicate(user.id);
    }
    return result;
}

UpdateResult ReplicatedUserRepository::update(const User& user) {
    const UpdateResult result = inner_.update(user);
    if (result == UpdateResult::Updated) {
        replicate(user.id);
    }
    return result;
}

UpdateResult ReplicatedUserRepository::modify(std::string_view id, const std::function<void(User&)>& change) {
    const UpdateResult result = inner_.modify(id, change);
    if (result == UpdateResult::Updated) {
        replicate(id);
    }
    return result;
}

bool ReplicatedUserRepository::remove(std::string_view id) {
    const bool removed = inner_.remove(id);
    if (removed && !ReplicationSuppression::active()) {
        static_cast<void>(replica_.pushUserRemoved(id));
    }
    return removed;
}

std::optional<User> ReplicatedUserRepository::findById(std::string_view id) const {
    return inner_.findById(id);
}

std::optional<User> ReplicatedUserRepository::findByUsername(std::string_view username) const {
    return inner_.findByUsername(username);
}

std::optional<User> ReplicatedUserRepository::findByEmail(std::string_view email) const {
    return inner_.findByEmail(email);
}

UsageTotals ReplicatedUserRepository::usageTotals() const {
    return inner_.usageTotals();
}

void ReplicatedUserRepository::forEachUser(const std::function<void(const User&)>& visit) const {
    inner_.forEachUser(visit);
}

}  // namespace tecflix::users
