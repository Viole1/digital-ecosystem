#include "simulation/simulation.hpp"
#include "core/energy_costs.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

Simulation::Simulation(
    SimulationConfig config,
    Environment light,
    Environment chemical
)
    : config_(config),
      environments_{ std::move(light), std::move(chemical) },
      mutator_(config.mutation),
      random_(config.random_seed)
{
    if (config_.maximum_population == 0) {
        throw std::invalid_argument("Maximum population must be at least 1");
    }

    if (config_.maximum_age == 0) {
        throw std::invalid_argument("Maximum age must be at least 1");
    }

    if (config_.death_energy_return_percent > 100) {
        throw std::invalid_argument(
            "Death energy return percentage cannot exceed 100"
        );
    }

    if (config_.instruction_budget_per_tick == 0) {
        throw std::invalid_argument("Instruction budget must be at least 1");
    }
}

void Simulation::add_organism(Genome genome) {
    if (!genome.is_valid()) {
        throw std::invalid_argument(
            "Genome must contain 1..64 instructions of 4 bytes each"
        );
    }

    if (organisms_.size() >= config_.maximum_population) {
        throw std::runtime_error("Maximum population reached");
    }

    const auto id = next_organism_id_;
    organisms_.push_back(Organism{
        .id = id,
        .parent_id = 0,
        .genome = std::move(genome),
        .state = {},
        .energy = EnergyCosts::InitialEnergy,
        .age = 0,
        .generation = 0
    });
    ++next_organism_id_;

    notify_born({ .id = id, .parent_id = 0, .generation = 0, .tick = current_tick_, .changes = {} });
}

void Simulation::add_observer(SimulationObserver& observer) {
    observers_.push_back(&observer);
}

void Simulation::notify_born(const OrganismBorn& event) const noexcept {
    for (auto* observer : observers_) {
        observer->on_organism_born(event);
    }
}

bool Simulation::request_replication(std::uint64_t organism_id) {
    if (find_organism(organism_id) == nullptr) {
        return false;
    }

    return replication_requests_.insert(organism_id).second;
}

void Simulation::set_schedule(ResourceType type, EnvironmentScheduler scheduler) {
    schedulers_[static_cast<std::size_t>(type)] = std::move(scheduler);
}

void Simulation::tick() {
    ++current_tick_;

    // 1. Apply the scheduled rates and regenerate environmental resources.
    for (std::size_t i = 0; i < ResourceCount; ++i) {
        schedulers_[i].apply(environments_[i], current_tick_);
        environments_[i].regenerate();
    }

    // 2. Maintenance, aging and VM execution for organisms that exist now.
    // Offspring are created later in this tick and start acting on the next one.
    const auto order = service_order();

    for (const auto id : order) {
        service_organism(*find_organism(id));
    }

    // 3. Remove dead organisms and return part of their energy to the environment.
    remove_dead_organisms();

    // 4. Process reproduction requests in the same order as the service order.
    process_replication_requests(order);

    // 5. Requests that were not fulfilled are not carried over to the next tick.
    replication_requests_.clear();
}

Organism* Simulation::find_organism(std::uint64_t organism_id) {
    const auto it = std::find_if(
        organisms_.begin(),
        organisms_.end(),
        [organism_id](const Organism& organism) {
            return organism.id == organism_id;
        }
    );

    return it == organisms_.end() ? nullptr : &*it;
}

// Ids in ascending order, rotated each tick so that
// no organism always acts first (and gets the resources first).
std::vector<std::uint64_t> Simulation::service_order() const {
    std::vector<std::uint64_t> order;
    order.reserve(organisms_.size());

    for (const auto& organism : organisms_) {
        order.push_back(organism.id);
    }

    if (!order.empty()) {
        const auto shift = (current_tick_ - 1) % order.size();
        std::rotate(
            order.begin(),
            order.begin() + static_cast<std::ptrdiff_t>(shift),
            order.end()
        );
    }

    return order;
}

void Simulation::service_organism(Organism& organism) {
    if (is_dead(organism)) {
        return;
    }

    ++organism.age;
    organism.energy -= std::min(organism.energy, EnergyCosts::Maintenance);

    if (is_dead(organism)) {
        return;
    }

    // Sleeping, halted and failed organisms still age and pay maintenance.
    if (organism.state.sleep_ticks_remaining > 0) {
        --organism.state.sleep_ticks_remaining;
        return;
    }

    if (organism.state.status != VMStatus::Ready) {
        return;
    }

    run_vm(organism);
}

void Simulation::run_vm(Organism& organism) {
    std::array<std::uint32_t, ResourceCount> harvested_this_tick{};

    // The budget covers the whole tick, even when the VM is resumed after an action.
    for (std::uint32_t budget = config_.instruction_budget_per_tick; budget > 0; --budget) {
        const VMContext context{ { environments_[0].available_energy(), environments_[1].available_energy() } };
        const VMStepResult result = vm_.step(organism, context);

        // An organism with a failed VM is never stepped again, so it is counted once.
        if (organism.state.status == VMStatus::Error) {
            ++statistics_.vm_errors;
        }

        switch (result.action) {
        case VMAction::None:
            break;

        case VMAction::Harvest:
            harvest(organism, result.harvest_amount, result.harvest_resource, harvested_this_tick);
            break;

        case VMAction::Replicate:
            replication_requests_.insert(organism.id);
            break;

        case VMAction::Sleep:
            return;
        }

        if (organism.energy == 0 || organism.state.status != VMStatus::Ready) {
            return;
        }
    }
}

// An organism may take at most harvest_rate energy per tick from each pool,
// no matter how many times HARVEST is executed.
void Simulation::harvest(
    Organism& organism,
    std::uint32_t requested,
    ResourceType resource,
    std::array<std::uint32_t, ResourceCount>& harvested_this_tick
) {
    const auto index = static_cast<std::size_t>(resource);
    auto& environment = environments_[index];

    const auto tick_limit = environment.harvest_rate() - harvested_this_tick[index];
    const auto free_capacity = EnergyCosts::MaximumEnergy - organism.energy;

    const auto amount = environment.harvest(
        std::min({ requested, tick_limit, free_capacity })
    );

    organism.energy += amount;
    harvested_this_tick[index] += amount;
    statistics_.energy_harvested[index] += amount;
}

void Simulation::process_replication_requests(const std::vector<std::uint64_t>& order) {
    for (const auto id : order) {
        if (!replication_requests_.contains(id)) {
            continue;
        }

        // Dead parents were already removed.
        Organism* parent = find_organism(id);

        if (parent == nullptr
            || organisms_.size() >= config_.maximum_population
            || parent->energy < EnergyCosts::Reproduction
            || parent->generation == std::numeric_limits<std::uint32_t>::max()
            || next_organism_id_ == std::numeric_limits<std::uint64_t>::max()) {
            continue;
        }

        // Everything that can throw happens first and works on copies. If it throws,
        // the parent, the statistics, the ids and the random generator stay unchanged.
        // Mutations are applied only now, when the birth is certain. The parent genome stays unchanged.
        RandomGenerator random = random_;
        Organism offspring{
            .id = next_organism_id_,
            .parent_id = id,
            .genome = mutator_.mutate(parent->genome, random),
            .state = {},
            .energy = EnergyCosts::OffspringEnergy,
            .age = 0,
            .generation = parent->generation + 1
        };
        const OrganismBorn born{
            .id = offspring.id,
            .parent_id = id,
            .generation = offspring.generation,
            .tick = current_tick_,
            .changes = diff_genomes(parent->genome, offspring.genome)
        };

        // This may reallocate the vector, so the parent is looked up again afterwards.
        organisms_.push_back(std::move(offspring));

        // From here on nothing throws.
        random_ = random;
        ++next_organism_id_;
        parent = find_organism(id);

        parent->energy -= EnergyCosts::Reproduction;
        ++parent->offspring;
        ++statistics_.births;
        if (!born.changes.empty()) {
            ++statistics_.mutated_births;
        }
        notify_born(born);

        // A parent that spent all its energy dies at once and returns nothing.
        if (parent->energy == 0) {
            record_death(*parent);
            ++statistics_.deaths_by_no_energy;
            std::erase_if(organisms_, [id](const Organism& organism) {
                return organism.id == id;
            });
        }
    }
}

bool Simulation::is_dead(const Organism& organism) const {
    return organism.energy == 0 || organism.age >= config_.maximum_age;
}

void Simulation::record_death(const Organism& organism) {
    statistics_.dead_lifespan_sum += organism.age;
    statistics_.dead_offspring_sum += organism.offspring;

    for (auto* observer : observers_) {
        observer->on_organism_died({ organism.id, current_tick_ });
    }
}

void Simulation::remove_dead_organisms() {
    auto it = organisms_.begin();

    while (it != organisms_.end()) {
        if (!is_dead(*it)) {
            ++it;
            continue;
        }

        record_death(*it);

        if (it->energy == 0) {
            ++statistics_.deaths_by_no_energy;
        } else {
            ++statistics_.deaths_by_age;
        }

        const auto returned_energy =
            static_cast<std::uint64_t>(it->energy) * config_.death_energy_return_percent / 100;
        environments_[static_cast<std::size_t>(ResourceType::Light)]
            .return_energy(static_cast<std::uint32_t>(returned_energy));
        it = organisms_.erase(it);
    }
}

const std::vector<Organism>& Simulation::organisms() const {
    return organisms_;
}

const Environment& Simulation::environment(ResourceType type) const {
    return environments_[static_cast<std::size_t>(type)];
}

const SimulationStatistics& Simulation::statistics() const {
    return statistics_;
}

std::uint64_t Simulation::current_tick() const {
    return current_tick_;
}
