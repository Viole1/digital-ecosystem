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

// Smoothly scales resource regeneration up and down over a four-season cycle (see SeasonCycle).
// Disabled by default so every existing scenario and test keeps its exact current behavior unless
// it opts in.
struct SeasonConfig {
	bool enabled{ false };
	std::uint64_t season_ticks{ 10000 };       // length of one season, ~5.2 minutes at 32 ticks/s
	std::uint64_t transition_ticks{ 4000 };    // tail of each season spent blending into the next
};

// Hydration: organisms get thirsty, drink from the water pool of their cell, lose energy-gathering
// efficiency when dehydrated and die of thirst (see EnergyCosts). Disabled by default.
struct WaterConfig {
	bool enabled{ false };
};

// Organic matter: dead organisms leave energy in the organic pool of their cell, where it can be
// harvested (scavenged) until it decays into chemical energy. Disabled by default; when disabled,
// returned energy goes into the light pool as it always did.
struct OrganicConfig {
	bool enabled{ false };
};

struct SimulationConfig {
	std::uint32_t maximum_population{ 100 };
	std::uint32_t maximum_age{ 1000 };
	std::uint32_t death_energy_return_percent{ 50 };
	std::uint32_t instruction_budget_per_tick{ 8 };
	MutationConfig mutation{};
	std::uint64_t random_seed{ 1 };
	std::array<EnergyDrops, ResourceCount> drops{};   // indexed by ResourceType
	SeasonConfig season{};
	WaterConfig water{};
	OrganicConfig organic{};
};
