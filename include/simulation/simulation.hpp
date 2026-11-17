#pragma once

#include "core/environment.hpp"
#include "core/environment_scheduler.hpp"
#include "core/organism.hpp"
#include "core/resource.hpp"
#include "core/world.hpp"
#include "genetics/genome_mutator.hpp"
#include "genetics/random_generator.hpp"
#include "simulation/events.hpp"
#include "simulation/statistics.hpp"
#include "vm/virtual_machine.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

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
	std::vector<SimulationObserver*> observers_;

	std::uint64_t next_organism_id_{ 1 };
	std::uint64_t current_tick_{};

	Organism* find_organism(std::uint64_t organism_id);

	std::vector<std::uint64_t> service_order() const;

	void service_organism(Organism& organism);

	void run_vm(Organism& organism);

	// What the organism can see: its own cell and the four neighbors.
	VMContext look_around(const Organism& organism) const;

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

	void record_death(const Organism& organism);

	void notify_born(const OrganismBorn& event) const noexcept;

	void remove_dead_organisms();

	void process_replication_requests(const std::vector<std::uint64_t>& order);

	bool is_dead(const Organism& organism) const;
};