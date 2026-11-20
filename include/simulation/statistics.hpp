#pragma once

#include "core/resource.hpp"

#include <array>
#include <cstdint>

// Cumulative counters since the start of the simulation.
struct SimulationStatistics {
	std::uint64_t births{};
	std::uint64_t mutated_births{};     // births where the child genome differs from the parent
	std::uint64_t deaths_by_no_energy{};
	std::uint64_t deaths_by_age{};
	std::uint64_t vm_errors{};          // organisms whose VM entered the Error state
	std::uint64_t energy_stolen{};      // energy taken from victims by ATTACK and LEECH
	std::uint64_t kills{};              // victims that an ATTACK left without energy
	// Energy moved from each environment pool into organisms, indexed by ResourceType.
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
