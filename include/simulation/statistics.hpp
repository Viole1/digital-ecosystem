#pragma once

#include "core/resource.hpp"

#include <array>
#include <cstdint>

// Cumulative counters since the start of the simulation.
struct SimulationStatistics {
	std::uint64_t births{};
	std::uint64_t mutated_births{};     // births where the child genome differs from the parent
	// Every death with zero energy left, whatever drained it. deaths_by_predation and
	// deaths_by_reproduction below are *subsets* of this counter (so deaths_by_no_energy +
	// deaths_by_age + deaths_by_thirst is still the total number of deaths); what remains after subtracting them is
	// plain starvation: maintenance and movement costs outrunning harvesting.
	std::uint64_t deaths_by_no_energy{};
	std::uint64_t deaths_by_age{};
	std::uint64_t deaths_by_predation{};     // victims an ATTACK left without energy
	std::uint64_t deaths_by_reproduction{};  // parents that spent their last energy on an offspring
	// Organisms with energy left that died of dehydration. Not a subset of anything: the total
	// number of deaths is deaths_by_no_energy + deaths_by_age + deaths_by_thirst.
	std::uint64_t deaths_by_thirst{};
	std::uint64_t organic_deposited{};       // energy dead organisms left in the organic pools
	std::uint64_t vm_errors{};          // organisms whose VM entered the Error state
	std::uint64_t energy_stolen{};      // energy taken from victims by ATTACK and LEECH
	std::uint64_t kills{};              // victims that an ATTACK left without energy
	// Energy moved from each environment pool into organisms, indexed by ResourceType. For the
	// Water pool it is the hydration drunk (passively and by HARVEST).
	std::array<std::uint64_t, ResourceCount> energy_harvested{};
	// Sums over organisms that have already died (completed life cycles).
	std::uint64_t dead_lifespan_sum{};
	std::uint64_t dead_offspring_sum{};

	// High-water marks. Unlike the population/generation of the organisms currently alive (see
	// PopulationSnapshot), these never drop back down, so they still describe a run accurately
	// after everyone has died -- e.g. for an end-of-run summary once the population hits zero.
	std::uint64_t max_generation_reached{};
	std::uint64_t peak_population{};
};
