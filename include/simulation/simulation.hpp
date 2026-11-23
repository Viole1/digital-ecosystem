#pragma once

#include "core/environment.hpp"
#include "core/environment_scheduler.hpp"
#include "core/organism.hpp"
#include "core/resource.hpp"
#include "core/world.hpp"
#include "genetics/genome_mutator.hpp"
#include "genetics/random_generator.hpp"
#include "simulation/events.hpp"
#include "simulation/simulation_config.hpp"
#include "simulation/simulation_state.hpp"
#include "simulation/statistics.hpp"
#include "vm/virtual_machine.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

class Simulation {
public:
	// A world of one cell: all organisms share one pool per resource.
	// Without a chemical pool the world has no chemical energy.
	explicit Simulation(
		SimulationConfig config = {},
		Environment light = {},
		Environment chemical = Environment{ 0, 1, 0, 0 }
	);

	// A world of many cells; see World.
	Simulation(SimulationConfig config, World world);

	// Continues from a saved state, see state(). Throws std::invalid_argument if the state is not consistent:
	// an invalid configuration, an organism with an invalid genome or outside of the world,
	// organisms that are not sorted by id, or ids that are not below next_organism_id.
	explicit Simulation(SimulationState state);

	// A copy of everything that decides how the simulation continues.
	SimulationState state() const;

	// Adds an initial (generation 0) organism in the given cell. The genome must be valid
	// and the position must be inside of the world.
	void add_organism(Genome genome, Position position = {});
	bool request_replication(std::uint64_t organism_id);

	// Observers are not owned and must outlive the simulation. Add them before the
	// first organism to see every birth.
	void add_observer(SimulationObserver& observer);

	// Changes the rates of one resource over time, in every cell at once. Applied at the start of every tick.
	// It overwrites the rates of single cells, so use it only in worlds where all cells share the same rates.
	void set_schedule(ResourceType type, EnvironmentScheduler scheduler);

	void tick();
	const std::vector<Organism>& organisms() const;
	const World& world() const;
	const SimulationConfig& config() const;
	const SimulationStatistics& statistics() const;
	std::uint64_t current_tick() const;

private:
	SimulationConfig config_;
	World world_;
	std::array<EnvironmentScheduler, ResourceCount> schedulers_;
	VirtualMachine vm_;
	GenomeMutator mutator_;
	RandomGenerator random_;            // mutations
	RandomGenerator drop_random_;       // where energy drops
	RandomGenerator movement_random_;   // MOVE Random
	SimulationStatistics statistics_;

	// Always sorted by id: new organisms get the largest id and are appended.
	std::vector<Organism> organisms_;

	std::set<std::uint64_t> replication_requests_;

	// Victims an ATTACK left without energy during the current tick, so remove_dead_organisms()
	// can tell a kill from starvation. Always empty between ticks.
	std::vector<std::uint64_t> killed_this_tick_;

	std::vector<SimulationObserver*> observers_;

	std::uint64_t next_organism_id_{ 1 };
	std::uint64_t current_tick_{};

	// Reused every tick by service_order() instead of being allocated anew: the ids it holds are
	// overwritten in place, so a tick only pays for growing this buffer the first time the
	// population reaches a new high, not on every single tick.
	mutable std::vector<std::uint64_t> order_;

	// How many living (energy > 0) organisms occupy each cell, indexed by crowd_index(position).
	// Rebuilt once per tick (see rebuild_crowd_counts()) instead of being recomputed by scanning
	// every organism on every SENSE: that scan used to dominate tick() for larger populations.
	// Consequence: crowd sensing reflects the layout at the start of the tick, not actions taken
	// earlier in the same tick by other organisms (energy sensing is unaffected, it reads the
	// world grid directly and is always live). move() keeps this snapshot in sync for an
	// organism's own moves, so an organism always correctly excludes itself from its own cell.
	std::vector<std::uint16_t> crowd_counts_;

	// How much of the water can be drunk this tick (1 = all of it, less while it is frozen).
	// Derived from the season at the start of every tick, never saved.
	double water_access_{ 1.0 };

	Organism* find_organism(std::uint64_t organism_id);

	const std::vector<std::uint64_t>& service_order() const;

	void service_organism(Organism& organism);

	void run_vm(Organism& organism);

	// What the organism can see: its own cell and the four neighbors.
	VMContext look_around(const Organism& organism) const;

	std::size_t crowd_index(Position position) const noexcept;
	void rebuild_crowd_counts();

	void harvest(
		Organism& organism,
		std::uint32_t requested,
		ResourceType resource,
		std::array<std::uint32_t, ResourceCount>& harvested_this_tick
	);

	// Moves one cell; at the edge of the world, or when no neighbor is better, nothing happens
	// and nothing is paid.
	void move(Organism& organism, MoveMode mode);

	// Takes energy from the richest other organism in the same cell, at most once per organism per tick.
	void steal(Organism& thief, bool is_attack, bool& stole_this_tick);

	void drop_energy();

	// Organic matter of every cell rots away; part of it becomes chemical energy.
	void decay_organic();

	// Passive drinking from the water of the organism's cell.
	void drink(Organism& organism);

	// Percentage of the harvested energy an organism keeps; lower when it is dehydrated.
	std::uint32_t harvest_efficiency_percent(const Organism& organism) const noexcept;

	// What a dead organism leaves behind in its cell.
	void leave_remains(const Organism& organism);

	void record_death(const Organism& organism);

	void notify_born(const OrganismBorn& event) const noexcept;

	void remove_dead_organisms();

	void process_replication_requests(const std::vector<std::uint64_t>& order);

	bool is_dead(const Organism& organism) const;
};