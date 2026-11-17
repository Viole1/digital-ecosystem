#pragma once

#include "core/environment.hpp"
#include "core/environment_scheduler.hpp"
#include "core/organism.hpp"
#include "core/resource.hpp"
#include "genetics/genome_mutator.hpp"
#include "genetics/random_generator.hpp"
#include "simulation/events.hpp"
#include "simulation/statistics.hpp"
#include "vm/virtual_machine.hpp"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

struct SimulationConfig {
	std::uint32_t maximum_population{ 100 };
	std::uint32_t maximum_age{ 1000 };
	std::uint32_t death_energy_return_percent{ 50 };
	std::uint32_t instruction_budget_per_tick{ 8 };
	MutationConfig mutation{};
	std::uint64_t random_seed{ 1 };
};

class Simulation {
public:
	// Without a chemical pool the world has no chemical energy.
	explicit Simulation(
		SimulationConfig config = {},
		Environment light = {},
		Environment chemical = Environment{ 0, 1, 0, 0 }
	);

	// Adds an initial (generation 0) organism. The genome must be valid.
	void add_organism(Genome genome);
	bool request_replication(std::uint64_t organism_id);

	// Observers are not owned and must outlive the simulation. Add them before the
	// first organism to see every birth.
	void add_observer(SimulationObserver& observer);

	// Changes the rates of one pool over time. Applied at the start of every tick.
	void set_schedule(ResourceType type, EnvironmentScheduler scheduler);

	void tick();
	const std::vector<Organism>& organisms() const;
	const Environment& environment(ResourceType type = ResourceType::Light) const;
	const SimulationStatistics& statistics() const;
	std::uint64_t current_tick() const;

private:
	SimulationConfig config_;
	std::array<Environment, ResourceCount> environments_;
	std::array<EnvironmentScheduler, ResourceCount> schedulers_;
	VirtualMachine vm_;
	GenomeMutator mutator_;
	RandomGenerator random_;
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

	void harvest(
		Organism& organism,
		std::uint32_t requested,
		ResourceType resource,
		std::array<std::uint32_t, ResourceCount>& harvested_this_tick
	);

	void record_death(const Organism& organism);

	void notify_born(const OrganismBorn& event) const noexcept;

	void remove_dead_organisms();

	void process_replication_requests(const std::vector<std::uint64_t>& order);

	bool is_dead(const Organism& organism) const;
};