#include "auth/Argon2PasswordHasher.hpp"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>
#include <thread>

#include "domain/User.hpp"
#include "tecflix/auth/CryptoRuntime.hpp"

namespace tecflix::users {

// El hash más largo que produce libsodium debe caber en el campo del registro.
static_assert(crypto_pwhash_STRBYTES - 1 <= kMaxPasswordHashLength, "el hash debe caber en users.dat");

Argon2Params Argon2Params::interactive() {
    return {crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE};
}

Argon2Params Argon2Params::minimumForTests() {
    return {crypto_pwhash_OPSLIMIT_MIN, crypto_pwhash_MEMLIMIT_MIN};
}

namespace {

// Libera el cupo al salir, incluso si el calculo lanza una excepcion.
struct SlotGuard {
    explicit SlotGuard(std::counting_semaphore<256>& s) : slots(s) { slots.acquire(); }
    ~SlotGuard() { slots.release(); }
    SlotGuard(const SlotGuard&) = delete;
    SlotGuard& operator=(const SlotGuard&) = delete;
    std::counting_semaphore<256>& slots;
};

std::ptrdiff_t hashConcurrency() {
    if (const char* value = std::getenv("USERS_HASH_CONCURRENCY"); value != nullptr && *value != '\0') {
        const long parsed = std::strtol(value, nullptr, 10);
        if (parsed >= 1 && parsed <= 256) return parsed;
    }
    return std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(std::thread::hardware_concurrency()), 2, 8);
}

}  // namespace

Argon2PasswordHasher::Argon2PasswordHasher(Argon2Params params)
    : params_(params), slots_(std::make_shared<std::counting_semaphore<256>>(hashConcurrency())) {
    tecflix::auth::ensureCryptoReady();
}

std::string Argon2PasswordHasher::hash(std::string_view password) const {
    SlotGuard guard{*slots_};
    std::array<char, crypto_pwhash_STRBYTES> output{};
    const int result = crypto_pwhash_str_alg(output.data(), password.data(), password.size(), params_.opsLimit,
                                             params_.memLimitBytes, crypto_pwhash_ALG_ARGON2ID13);
    if (result != 0) {
        throw std::runtime_error("no se pudo calcular el hash de la contraseña");
    }
    return std::string{output.data()};
}

bool Argon2PasswordHasher::verify(std::string_view password, std::string_view hash) const {
    if (hash.size() >= crypto_pwhash_STRBYTES) {
        return false;
    }
    const std::string terminated{hash};  // copia con '\0' final, como exige libsodium
    SlotGuard guard{*slots_};
    return crypto_pwhash_str_verify(terminated.c_str(), password.data(), password.size()) == 0;
}

}  // namespace tecflix::users
