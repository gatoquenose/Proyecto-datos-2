#include "replication/ReplicationSuppression.hpp"

namespace tecflix::users {

namespace {
thread_local bool suppressed = false;
}  // namespace

ReplicationSuppression::ReplicationSuppression() : previous_(suppressed) {
    suppressed = true;
}

ReplicationSuppression::~ReplicationSuppression() {
    suppressed = previous_;
}

bool ReplicationSuppression::active() {
    return suppressed;
}

}  // namespace tecflix::users
