#include "shared_state.hpp"

#include <cstring>

void shared_state_init(SharedState& shared) {
    shared.mutex = xSemaphoreCreateMutex();
    // PublicState is plain, trivially-copyable data (see shared_state.hpp); memset it in place
    // rather than assigning a `PublicState{}` temporary, which -- at a few KB, mostly the
    // organisms array -- would be constructed on the calling task's stack first.
    std::memset(&shared.state, 0, sizeof(shared.state));
    shared.ready = false;
    shared.simulation = nullptr;
    shared.lineage = nullptr;
    shared.colors = nullptr;
}

void shared_state_copy(SharedState& shared, PublicState& out) {
    SharedStateLock lock(shared);
    out = shared.state;    // a plain struct copy between two already-existing objects, no temporary
}

bool shared_state_is_ready(SharedState& shared) {
    SharedStateLock lock(shared);
    return shared.ready;
}
