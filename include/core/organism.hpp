#pragma once

#include <cstdint>
#include "core/energy_costs.hpp"
#include "core/position.hpp"
#include "genetics/genome.hpp"
#include "vm/vm_state.hpp"

struct Organism {
    std::uint64_t id{};
    std::uint64_t parent_id{};      // 0 for initial organisms
    
    Genome genome;
    VMState state;
    
    std::uint32_t energy{};
    std::uint32_t age{};
    std::uint32_t generation{};
    std::uint32_t offspring{};
    Position position{};            // the cell the organism is in
    // Only meaningful when SimulationConfig::water is enabled; a full tank otherwise.
    std::uint32_t hydration{ EnergyCosts::MaximumHydration };
};