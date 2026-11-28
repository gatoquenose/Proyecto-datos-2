#pragma once

namespace tecflix::users {

// Mientras existe en un hilo, los repositorios replicados NO envían lo que escriben al otro nodo.
// Se usa al aplicar un cambio que llegó desde el otro nodo: si lo reenviara, los dos nodos se
// mandarían el mismo cambio sin parar.
class ReplicationSuppression {
public:
    ReplicationSuppression();
    ~ReplicationSuppression();

    ReplicationSuppression(const ReplicationSuppression&) = delete;
    ReplicationSuppression& operator=(const ReplicationSuppression&) = delete;
    ReplicationSuppression(ReplicationSuppression&&) = delete;
    ReplicationSuppression& operator=(ReplicationSuppression&&) = delete;

    [[nodiscard]] static bool active();

private:
    bool previous_;
};

}  // namespace tecflix::users
