#include "replication/ReplicationJson.hpp"

#include <stdexcept>

namespace tecflix::users {

namespace {

constexpr int kFirstStatus = static_cast<int>(ReservationStatus::Active);
constexpr int kLastStatus = static_cast<int>(ReservationStatus::Expired);

}  // namespace

nlohmann::json userToJson(const User& user) {
    return nlohmann::json{{"id", user.id},
                          {"username", user.username},
                          {"email", user.email},
                          {"passwordHash", user.passwordHash},
                          {"quotaBytes", user.quotaBytes},
                          {"usedBytes", user.usedBytes}};
}

User userFromJson(const nlohmann::json& json) {
    User user;
    user.id = json.at("id").get<std::string>();
    user.username = json.at("username").get<std::string>();
    user.email = json.at("email").get<std::string>();
    user.passwordHash = json.at("passwordHash").get<std::string>();
    user.quotaBytes = json.at("quotaBytes").get<std::uint64_t>();
    user.usedBytes = json.at("usedBytes").get<std::uint64_t>();
    return user;
}

nlohmann::json reservationToJson(const Reservation& reservation) {
    return nlohmann::json{{"id", reservation.id},
                          {"userId", reservation.userId},
                          {"bytes", reservation.bytes},
                          {"status", static_cast<int>(reservation.status)},
                          {"createdAt", reservation.createdAt},
                          {"expiresAt", reservation.expiresAt}};
}

Reservation reservationFromJson(const nlohmann::json& json) {
    Reservation reservation;
    reservation.id = json.at("id").get<std::string>();
    reservation.userId = json.at("userId").get<std::string>();
    reservation.bytes = json.at("bytes").get<std::uint64_t>();
    const int status = json.at("status").get<int>();
    if (status < kFirstStatus || status > kLastStatus) {
        throw std::invalid_argument("estado de reserva desconocido");
    }
    reservation.status = static_cast<ReservationStatus>(status);
    reservation.createdAt = json.at("createdAt").get<std::int64_t>();
    reservation.expiresAt = json.at("expiresAt").get<std::int64_t>();
    return reservation;
}

nlohmann::json snapshotToJson(const ReplicaSnapshot& snapshot) {
    nlohmann::json users = nlohmann::json::array();
    for (const User& user : snapshot.users) {
        users.push_back(userToJson(user));
    }
    nlohmann::json reservations = nlohmann::json::array();
    for (const Reservation& reservation : snapshot.reservations) {
        reservations.push_back(reservationToJson(reservation));
    }
    return nlohmann::json{{"users", std::move(users)}, {"reservations", std::move(reservations)}};
}

ReplicaSnapshot snapshotFromJson(const nlohmann::json& json) {
    ReplicaSnapshot snapshot;
    for (const auto& item : json.at("users")) {
        snapshot.users.push_back(userFromJson(item));
    }
    for (const auto& item : json.at("reservations")) {
        snapshot.reservations.push_back(reservationFromJson(item));
    }
    return snapshot;
}

}  // namespace tecflix::users
