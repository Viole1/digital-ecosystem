#pragma once

#include "core/environment_scheduler.hpp"
#include "core/organism.hpp"
#include "core/world.hpp"
#include "simulation/simulation_config.hpp"
#include "simulation/statistics.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

// Everything that decides how a simulation continues, as plain data. A Simulation built from the state of
// another one gives exactly the same future. Observers (such as the LineageTracker) are not part of it.
struct SimulationState {
	SimulationConfig config;
	World world;
	std::array<EnvironmentScheduler, ResourceCount> schedulers;

	// The generators of mutations, of energy drops and of MOVE Random, see RandomGenerator::state().
	std::array<std::uint64_t, 3> random_states{};

	SimulationStatistics statistics;
	std::vector<Organism> organisms;                 // sorted by id
	std::set<std::uint64_t> replication_requests;    // requests made between two ticks
	std::uint64_t next_organism_id{ 1 };
	std::uint64_t current_tick{};
};
