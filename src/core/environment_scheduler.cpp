#include "core/environment_scheduler.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

EnvironmentScheduler::EnvironmentScheduler(std::vector<EnvironmentPhase> phases)
    : phases_(std::move(phases))
{
    const auto ordered = std::adjacent_find(
        phases_.begin(), phases_.end(),
        [](const EnvironmentPhase& left, const EnvironmentPhase& right) {
            return left.start_tick >= right.start_tick;
        });

    if (ordered != phases_.end()) {
        throw std::invalid_argument("Phase start ticks must be strictly increasing");
    }
}

void EnvironmentScheduler::apply(Environment& environment, std::uint64_t tick) const {
    // The first phase that starts after `tick`; the one before it is current.
    const auto next = std::upper_bound(
        phases_.begin(), phases_.end(), tick,
        [](std::uint64_t value, const EnvironmentPhase& phase) {
            return value < phase.start_tick;
        });

    if (next != phases_.begin()) {
        const auto& phase = *(next - 1);
        environment.set_rates(phase.regeneration_rate, phase.harvest_rate);
    }
}
