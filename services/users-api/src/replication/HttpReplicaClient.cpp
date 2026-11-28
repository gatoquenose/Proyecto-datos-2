#include "replication/HttpReplicaClient.hpp"

#include <httplib.h>

#include <exception>
#include <utility>

#include "replication/ReplicationJson.hpp"

namespace tecflix::users {

namespace {

constexpr const char* kBase = "/api/v1/internal/replication";
constexpr int kStatusOk = 200;
constexpr int kStatusNoContent = 204;
constexpr int kMillisPerSecond = 1000;

bool accepted(const httplib::Result& result) {
    return result && (result->status == kStatusOk || result->status == kStatusNoContent);
}

}  // namespace

HttpReplicaClient::HttpReplicaClient(std::string host, int port, std::string serviceToken,
                                     std::chrono::milliseconds timeout, std::chrono::milliseconds pauseAfterFailure)
    : host_(std::move(host)),
      port_(port),
      serviceToken_(std::move(serviceToken)),
      timeout_(timeout),
      pauseAfterFailure_(pauseAfterFailure) {}

std::int64_t HttpReplicaClient::nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool HttpReplicaClient::paused() const {
    return nowMs() < pausedUntilMs_.load();
}

void HttpReplicaClient::pauseFromNow() {
    pausedUntilMs_.store(nowMs() + pauseAfterFailure_.count());
}

bool HttpReplicaClient::pushUser(const User& user) {
    if (paused()) {
        return false;
    }
    httplib::Client client(host_, port_);
    client.set_connection_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    client.set_read_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    client.set_write_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    const httplib::Headers headers{{"Authorization", "Bearer " + serviceToken_}};
    const auto result =
        client.Put(std::string{kBase} + "/users/" + user.id, headers, userToJson(user).dump(), "application/json");
    if (!accepted(result)) {
        pauseFromNow();
        return false;
    }
    return true;
}

bool HttpReplicaClient::pushUserRemoved(std::string_view userId) {
    if (paused()) {
        return false;
    }
    httplib::Client client(host_, port_);
    client.set_connection_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    client.set_read_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    const httplib::Headers headers{{"Authorization", "Bearer " + serviceToken_}};
    const auto result = client.Delete(std::string{kBase} + "/users/" + std::string{userId}, headers);
    if (!accepted(result)) {
        pauseFromNow();
        return false;
    }
    return true;
}

bool HttpReplicaClient::pushReservation(const Reservation& reservation) {
    if (paused()) {
        return false;
    }
    httplib::Client client(host_, port_);
    client.set_connection_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    client.set_read_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    client.set_write_timeout(0, static_cast<int>(timeout_.count()) * kMillisPerSecond);
    const httplib::Headers headers{{"Authorization", "Bearer " + serviceToken_}};
    const auto result = client.Put(std::string{kBase} + "/reservations/" + reservation.id, headers,
                                   reservationToJson(reservation).dump(), "application/json");
    if (!accepted(result)) {
        pauseFromNow();
        return false;
    }
    return true;
}

std::optional<ReplicaSnapshot> HttpReplicaClient::fetchSnapshot() {
    // El arranque siempre intenta: no respeta la pausa de las escrituras.
    httplib::Client client(host_, port_);
    client.set_connection_timeout(2, 0);
    client.set_read_timeout(30, 0);
    const httplib::Headers headers{{"Authorization", "Bearer " + serviceToken_}};
    const auto result = client.Get(std::string{kBase} + "/snapshot", headers);
    if (!result || result->status != kStatusOk) {
        return std::nullopt;
    }
    try {
        return snapshotFromJson(nlohmann::json::parse(result->body));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

}  // namespace tecflix::users
