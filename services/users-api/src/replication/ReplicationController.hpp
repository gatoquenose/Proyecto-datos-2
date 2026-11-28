#pragma once

#include <httplib.h>

#include <string>

#include "api/TracedRouter.hpp"
#include "domain/IIdGenerator.hpp"
#include "domain/IUserRepository.hpp"
#include "service/QuotaService.hpp"

namespace tecflix::users {

// Endpoints /internal/replication/... que usa el OTRO nodo para copiar aquí sus cambios y para pedir
// una copia completa al arrancar. Se protegen con el mismo token de servicio que /internal/quota.
class ReplicationController {
public:
    ReplicationController(IUserRepository& users, QuotaService& quota, std::string serviceToken, const IIdGenerator& traceIds);

    void registerRoutes(TracedRouter& router) const;

private:
    void putUser(const httplib::Request& request, httplib::Response& response) const;
    void deleteUser(const httplib::Request& request, httplib::Response& response) const;
    void putReservation(const httplib::Request& request, httplib::Response& response) const;
    void snapshot(const httplib::Request& request, httplib::Response& response) const;

    bool authenticate(const httplib::Request& request, httplib::Response& response, const std::string& traceId) const;

    IUserRepository& users_;
    QuotaService& quota_;
    std::string serviceToken_;
    const IIdGenerator& traceIds_;
};

}  // namespace tecflix::users
