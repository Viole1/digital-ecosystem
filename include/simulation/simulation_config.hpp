#pragma once

#include "core/resource.hpp"
#include "genetics/genome_mutator.hpp"

#include <array>
#include <cstdint>

// New energy that appears in random cells of one resource, `per_tick` drops of `amount` every tick.
// A cell keeps at most its capacity. Drops use their own random stream, so they never change mutations.
struct EnergyDrops {
	std::uint32_t per_tick{};
	std::uint32_t amount{};
};

struct SimulationConfig {
	std::uint32_t maximum_population{ 100 };
	std::uint32_t maximum_age{ 1000 };
	std::uint32_t death_energy_return_percent{ 50 };
	std::uint32_t instruction_budget_per_tick{ 8 };
	MutationConfig mutation{};
	std::uint64_t random_seed{ 1 };
	std::array<EnergyDrops, ResourceCount> drops{};   // indexed by ResourceType
};
