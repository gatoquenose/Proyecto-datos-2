#pragma once

#include <string>

#include "domain/IUserRepository.hpp"
#include "replication/ReplicaClient.hpp"

namespace tecflix::users {

// Decorador: cada cambio que se guarda bien en este nodo se copia al otro (el estado final del usuario,
// no la operación). Si copiar falla, la petición NO falla: el otro nodo se pone al día al arrancar.
class ReplicatedUserRepository final : public IUserRepository {
public:
    ReplicatedUserRepository(IUserRepository& inner, IReplicaClient& replica);

    AddResult add(const User& user) override;
    UpdateResult update(const User& user) override;
    UpdateResult modify(std::string_view id, const std::function<void(User&)>& change) override;
    bool remove(std::string_view id) override;

    [[nodiscard]] std::optional<User> findById(std::string_view id) const override;
    [[nodiscard]] std::optional<User> findByUsername(std::string_view username) const override;
    [[nodiscard]] std::optional<User> findByEmail(std::string_view email) const override;
    [[nodiscard]] UsageTotals usageTotals() const override;
    void forEachUser(const std::function<void(const User&)>& visit) const override;

private:
    void replicate(std::string_view id);

    IUserRepository& inner_;
    IReplicaClient& replica_;
};

}  // namespace tecflix::users
