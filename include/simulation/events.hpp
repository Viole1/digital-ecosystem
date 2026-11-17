#pragma once

#include "genetics/genome_diff.hpp"

#include <cstdint>
#include <vector>

struct OrganismBorn {
    std::uint64_t id{};
    std::uint64_t parent_id{};      // 0 for organisms added with add_organism()
    std::uint32_t generation{};
    std::uint64_t tick{};
    std::vector<GenomeChange> changes;   // empty when the genome was copied exactly
};

struct OrganismDied {
    std::uint64_t id{};
    std::uint64_t tick{};
};

// Receives simulation events synchronously, in the middle of tick() or add_organism().
// Handlers must not throw and must not call back into the Simulation.
class SimulationObserver {
public:
    virtual ~SimulationObserver() = default;

    virtual void on_organism_born(const OrganismBorn& event) noexcept = 0;
    virtual void on_organism_died(const OrganismDied& event) noexcept = 0;
};
