#pragma once

#include "core/environment.hpp"

#include <cstdint>
#include <vector>

// From start_tick on, the pool uses these rates (until the next phase starts).
struct EnvironmentPhase {
    std::uint64_t start_tick{};
    std::uint32_t regeneration_rate{};
    std::uint32_t harvest_rate{};
};

// Changes the rates of an Environment over time. The scheduler keeps no state:
// the rates depend only on the tick number, so runs stay reproducible.
class EnvironmentScheduler {
public:
    EnvironmentScheduler() = default;

    // Phases must have strictly increasing start ticks.
    explicit EnvironmentScheduler(std::vector<EnvironmentPhase> phases);

    // Sets the rates of the latest phase that has started by `tick`.
    // Before the first phase the environment is left unchanged.
    void apply(Environment& environment, std::uint64_t tick) const;

    const std::vector<EnvironmentPhase>& phases() const { return phases_; }

private:
    std::vector<EnvironmentPhase> phases_;
};
