#include "simulation/simulation.hpp"
#include "core/energy_costs.hpp"
#include "core/season_cycle.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

Simulation::Simulation(SimulationConfig config, Environment light, Environment chemical)
    : Simulation(config, World(1, 1, light, chemical))
{
}

Simulation::Simulation(SimulationConfig config, World world)
    : Simulation(SimulationState{
        .config = config,
        .world = std::move(world),
        .random_states = {
            config.random_seed,
            config.random_seed ^ 0xA5A5A5A5A5A5A5A5ULL,   // energy drops
            config.random_seed ^ 0x5A5A5A5A5A5A5A5AULL    // MOVE Random
        }
    })
{
}

Simulation::Simulation(SimulationState state)
    : config_(state.config),
      world_(std::move(state.world)),
      schedulers_(std::move(state.schedulers)),
      mutator_(state.config.mutation),
      random_(state.random_states[0]),
      drop_random_(state.random_states[1]),
      movement_random_(state.random_states[2]),
      statistics_(state.statistics),
      organisms_(std::move(state.organisms)),
      replication_requests_(std::move(state.replication_requests)),
      next_organism_id_(state.next_organism_id),
      current_tick_(state.current_tick)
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

    if (organisms_.size() > config_.maximum_population) {
        throw std::invalid_argument("There are more organisms than the maximum population");
    }

    std::uint64_t previous_id = 0;
    for (const auto& organism : organisms_) {
        if (!organism.genome.is_valid()
            || !world_.contains(organism.position)
            || organism.id <= previous_id
            || organism.id >= next_organism_id_
            || organism.hydration > EnergyCosts::MaximumHydration) {
            throw std::invalid_argument("An organism in the state is not consistent");
        }
        previous_id = organism.id;
    }
}

SimulationState Simulation::state() const {
    return SimulationState{
        .config = config_,
        .world = world_,
        .schedulers = schedulers_,
        .random_states = { random_.state(), drop_random_.state(), movement_random_.state() },
        .statistics = statistics_,
        .organisms = organisms_,
        .replication_requests = replication_requests_,
        .next_organism_id = next_organism_id_,
        .current_tick = current_tick_
    };
}

void Simulation::add_organism(Genome genome, Position position) {
    if (!genome.is_valid()) {
        throw std::invalid_argument(
            "Genome must contain 1..64 instructions of 4 bytes each"
        );
    }

    if (!world_.contains(position)) {
        throw std::invalid_argument("Position is outside of the world");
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
        .generation = 0,
        .offspring = 0,
        .position = position
    });
    ++next_organism_id_;
    statistics_.peak_population = std::max(statistics_.peak_population, static_cast<std::uint64_t>(organisms_.size()));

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

    water_access_ = config_.season.enabled
        ? SeasonCycle(config_.season.season_ticks, config_.season.transition_ticks).state_at(current_tick_).water_access
        : 1.0;

    // 1. Apply the scheduled rates, regenerate environmental resources and drop new energy.
    for (std::size_t i = 0; i < ResourceCount; ++i) {
        const auto type = static_cast<ResourceType>(i);

        // Seasons scale each cell's *base* rate (its fixed, biome-designed intensity), not the
        // mutable "current" rate set_rates() just wrote -- otherwise the scaling would compound
        // every tick instead of always starting from the same fixed point. One SeasonCycle is
        // constructed per resource type per tick: cheap (two integers, no heap) and avoids adding
        // a season_cycle_ member that would need to stay in sync with config_.season.
        const double season_factor = config_.season.enabled
            ? SeasonCycle(config_.season.season_ticks, config_.season.transition_ticks).multiplier(type, current_tick_)
            : 1.0;

        for (auto& cell : world_.cells(type)) {
            schedulers_[i].apply(cell, current_tick_);
            if (config_.season.enabled) {
                const auto scaled = static_cast<std::uint32_t>(
                    std::lround(cell.base_regeneration_rate() * season_factor));
                cell.set_rates(scaled, cell.harvest_rate());
            }
            cell.regenerate();
        }
    }
    drop_energy();
    if (config_.organic.enabled) {
        decay_organic();
    }

    // 2. Maintenance, aging and VM execution for organisms that exist now.
    // Offspring are created later in this tick and start acting on the next one.
    const auto& order = service_order();

    // Snapshot of who lives where, used by every look_around() call this tick (see crowd_counts_).
    rebuild_crowd_counts();

    for (const auto id : order) {
        auto* organism = find_organism(id);
        service_organism(*organism);
    }

    // 3. Remove dead organisms and return part of their energy to the environment.
    remove_dead_organisms();

    // 4. Process reproduction requests in the same order as the service order.
    process_replication_requests(order);

    // 5. Requests that were not fulfilled are not carried over to the next tick.
    replication_requests_.clear();

    statistics_.peak_population =
        std::max(statistics_.peak_population, static_cast<std::uint64_t>(organisms_.size()));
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
// no organism always acts first (and gets the resources first). Reuses order_ across calls (see
// its declaration): only the first few ticks after a population high actually grow the buffer.
const std::vector<std::uint64_t>& Simulation::service_order() const {
    order_.clear();
    order_.reserve(organisms_.size());

    for (const auto& organism : organisms_) {
        order_.push_back(organism.id);
    }

    if (!order_.empty()) {
        const auto shift = (current_tick_ - 1) % order_.size();
        std::rotate(
            order_.begin(),
            order_.begin() + static_cast<std::ptrdiff_t>(shift),
            order_.end()
        );
    }

    return order_;
}

void Simulation::service_organism(Organism& organism) {
    if (is_dead(organism)) {
        return;
    }

    ++organism.age;
    organism.energy -= std::min(organism.energy, EnergyCosts::Maintenance);

    if (config_.water.enabled) {
        drink(organism);
        organism.hydration -= std::min(organism.hydration, EnergyCosts::ThirstPerTick);
    }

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
    bool stole_this_tick = false;

    // The budget covers the whole tick, even when the VM is resumed after an action.
    for (std::uint32_t budget = config_.instruction_budget_per_tick; budget > 0; --budget) {
        const auto context = look_around(organism);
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

        case VMAction::Move:
            move(organism, result.move);
            break;

        case VMAction::Attack:
            steal(organism, true, stole_this_tick);
            break;

        case VMAction::Leech:
            steal(organism, false, stole_this_tick);
            break;

        case VMAction::Sleep:
            return;
        }

        if (organism.energy == 0 || organism.state.status != VMStatus::Ready) {
            return;
        }
    }
}

std::size_t Simulation::crowd_index(Position position) const noexcept {
    return static_cast<std::size_t>(position.y) * world_.width() + position.x;
}

// Scans every organism once per tick instead of once per SENSE: with instruction_budget_per_tick
// steps per organism, the old per-call scan made a tick cost O(population^2 * budget) instead of
// O(population). See crowd_counts_ for the resulting (documented) one-tick staleness trade-off.
void Simulation::rebuild_crowd_counts() {
    crowd_counts_.assign(static_cast<std::size_t>(world_.width()) * world_.height(), 0);
    for (const auto& organism : organisms_) {
        if (organism.energy > 0) {
            ++crowd_counts_[crowd_index(organism.position)];
        }
    }
}

VMContext Simulation::look_around(const Organism& organism) const {
    // The cells in the order of the SENSE operand c: own cell, then North, East, South, West.
    std::array<std::optional<Position>, SenseLookCount> cells;
    cells[0] = organism.position;
    for (std::size_t d = 0; d < DirectionCount; ++d) {
        cells[1 + d] = world_.neighbor(organism.position, static_cast<Direction>(d));
    }

    VMContext context;
    for (std::size_t look = 0; look < SenseLookCount; ++look) {
        if (!cells[look]) {
            continue;
        }

        for (std::size_t i = 0; i < ResourceCount; ++i) {
            context.energy[i][look] = world_.cell(static_cast<ResourceType>(i), *cells[look]).available_energy();
        }

        context.crowd[look] = crowd_counts_[crowd_index(*cells[look])];
    }

    // The organism itself is alive and is always included in crowd_counts_ at its own (current)
    // cell -- move() keeps that invariant true even after a move earlier in the same tick -- so it
    // must be subtracted back out here, it is never part of "other organisms".
    --context.crowd[0];

    return context;
}

void Simulation::move(Organism& organism, MoveMode mode) {
    const auto random_direction = [&] {
        return static_cast<Direction>(movement_random_.next_below(DirectionCount));
    };

    // The first neighbor (North, East, South, West) with strictly more than `floor` and than every neighbor
    // before it.
    const auto richest_neighbor = [](const VMContext::LookValues& values, std::uint64_t floor) {
        std::optional<Direction> best;
        for (std::size_t d = 0; d < DirectionCount; ++d) {
            if (values[1 + d] > floor) {
                floor = values[1 + d];
                best = static_cast<Direction>(d);
            }
        }
        return best;
    };

    std::optional<Direction> direction;

    if (mode == MoveMode::Random) {
        direction = random_direction();
    } else if (static_cast<std::size_t>(mode) < DirectionCount) {
        direction = static_cast<Direction>(mode);
    } else {
        const auto context = look_around(organism);

        if (mode == MoveMode::TowardCrowd) {
            // A predator that sees no prey keeps searching.
            direction = richest_neighbor(context.crowd, 0);
            if (!direction) {
                direction = random_direction();
            }
        } else {
            auto type = ResourceType::Light;
            if (mode == MoveMode::TowardChemical) {
                type = ResourceType::Chemical;
            } else if (mode == MoveMode::TowardOrganic) {
                type = ResourceType::Organic;
            } else if (mode == MoveMode::TowardWater) {
                type = ResourceType::Water;
            }
            const auto& values = context.energy[static_cast<std::size_t>(type)];
            direction = richest_neighbor(values, values[0]);
        }
    }

    const auto target = direction ? world_.neighbor(organism.position, *direction) : std::nullopt;
    if (!target) {
        return;
    }

    organism.energy -= std::min(organism.energy, EnergyCosts::Migration);
    // Keep the crowd snapshot in sync for this organism's own cell, so later look_around() calls
    // in this same tick (its own or another organism's) still see an accurate count.
    --crowd_counts_[crowd_index(organism.position)];
    organism.position = *target;
    ++crowd_counts_[crowd_index(organism.position)];
}

void Simulation::steal(Organism& thief, bool is_attack, bool& stole_this_tick) {
    if (stole_this_tick) {
        return;
    }

    // Ties go to the lowest id, because organisms are sorted by id.
    Organism* victim = nullptr;
    for (auto& other : organisms_) {
        if (other.id != thief.id && other.energy > 0 && other.position == thief.position
            && (victim == nullptr || other.energy > victim->energy)) {
            victim = &other;
        }
    }
    if (victim == nullptr) {
        return;
    }

    stole_this_tick = true;

    const auto amount = is_attack ? EnergyCosts::AttackAmount : EnergyCosts::LeechAmount;
    const auto gain_percent = is_attack ? EnergyCosts::AttackGainPercent : EnergyCosts::LeechGainPercent;

    // A leech leaves the victim alive.
    const auto available = is_attack ? victim->energy : victim->energy - 1;
    const auto taken = std::min(amount, available);
    const auto gained = std::min(taken * gain_percent / 100, EnergyCosts::MaximumEnergy - thief.energy);

    victim->energy -= taken;
    thief.energy += gained;
    statistics_.energy_stolen += taken;
    if (victim->energy == 0) {
        ++statistics_.kills;
        killed_this_tick_.push_back(victim->id);
    }
}

void Simulation::drop_energy() {
    for (std::size_t i = 0; i < ResourceCount; ++i) {
        const auto type = static_cast<ResourceType>(i);

        for (std::uint32_t n = 0; n < config_.drops[i].per_tick; ++n) {
            const Position position{
                static_cast<std::uint16_t>(drop_random_.next_below(world_.width())),
                static_cast<std::uint16_t>(drop_random_.next_below(world_.height()))
            };
            // return_energy() adds energy up to the capacity of the cell.
            world_.cell(type, position).return_energy(config_.drops[i].amount);
        }
    }
}

// An organism may take at most harvest_rate energy per tick from each resource, no matter how many times
// HARVEST is executed. The rate is the one of the cell the organism is in when it harvests.
void Simulation::harvest(
    Organism& organism,
    std::uint32_t requested,
    ResourceType resource,
    std::array<std::uint32_t, ResourceCount>& harvested_this_tick
) {
    const auto index = static_cast<std::size_t>(resource);
    auto& environment = world_.cell(resource, organism.position);
    const bool is_water = resource == ResourceType::Water;

    // Water can only be drunk when the water mechanic is on, and a frozen cell yields less of it.
    if (is_water && !config_.water.enabled) {
        return;
    }

    const auto rate = is_water
        ? static_cast<std::uint32_t>(std::lround(environment.harvest_rate() * water_access_))
        : environment.harvest_rate();
    const auto tick_limit = rate > harvested_this_tick[index] ? rate - harvested_this_tick[index] : 0;
    const auto free_capacity = is_water
        ? EnergyCosts::MaximumHydration - organism.hydration
        : EnergyCosts::MaximumEnergy - organism.energy;

    const auto amount = environment.harvest(
        std::min({ requested, tick_limit, free_capacity })
    );

    if (is_water) {
        organism.hydration += amount;
    } else {
        // A dehydrated organism wastes part of what it takes from the environment.
        organism.energy += amount * harvest_efficiency_percent(organism) / 100;
    }
    harvested_this_tick[index] += amount;
    statistics_.energy_harvested[index] += amount;
}

std::uint32_t Simulation::harvest_efficiency_percent(const Organism& organism) const noexcept {
    if (!config_.water.enabled || organism.hydration >= EnergyCosts::HydrationComfort) {
        return 100;
    }

    const auto lost = 100 - EnergyCosts::DehydratedEfficiencyPercent;
    return EnergyCosts::DehydratedEfficiencyPercent + lost * organism.hydration / EnergyCosts::HydrationComfort;
}

void Simulation::drink(Organism& organism) {
    const auto wanted = static_cast<std::uint32_t>(std::lround(EnergyCosts::PassiveDrink * water_access_));
    const auto free_capacity = EnergyCosts::MaximumHydration - organism.hydration;

    const auto amount = world_.cell(ResourceType::Water, organism.position)
        .harvest(std::min(wanted, free_capacity));

    organism.hydration += amount;
    statistics_.energy_harvested[static_cast<std::size_t>(ResourceType::Water)] += amount;
}

void Simulation::decay_organic() {
    // Cold slows decay down: while the ground is frozen over, matter only rots every second tick.
    if (water_access_ < 0.75 && current_tick_ % 2 == 0) {
        return;
    }

    auto chemical = world_.cells(ResourceType::Chemical);
    auto organic = world_.cells(ResourceType::Organic);
    for (std::size_t i = 0; i < organic.size(); ++i) {
        const auto stored = organic[i].available_energy();
        if (stored == 0) {
            continue;
        }

        const auto rotten = organic[i].decay(static_cast<std::uint32_t>(
            std::max<std::uint64_t>(1, stored * EnergyCosts::OrganicDecayPercent / 100)));
        chemical[i].return_energy(rotten * EnergyCosts::OrganicToChemicalPercent / 100);
    }
}

void Simulation::leave_remains(const Organism& organism) {
    const auto returned =
        static_cast<std::uint64_t>(organism.energy) * config_.death_energy_return_percent / 100;

    if (!config_.organic.enabled) {
        world_.cell(ResourceType::Light, organism.position).return_energy(static_cast<std::uint32_t>(returned));
        return;
    }

    auto& organic = world_.cell(ResourceType::Organic, organism.position);
    const auto before = organic.available_energy();
    organic.return_energy(static_cast<std::uint32_t>(returned) + EnergyCosts::CorpseEnergy);
    statistics_.organic_deposited += organic.available_energy() - before;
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
            || (config_.water.enabled && parent->hydration < EnergyCosts::ReproductionMinHydration)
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
            .generation = parent->generation + 1,
            .offspring = 0,
            .position = parent->position,
            .hydration = config_.water.enabled ? EnergyCosts::OffspringHydration : EnergyCosts::MaximumHydration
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
        statistics_.max_generation_reached =
            std::max(statistics_.max_generation_reached, static_cast<std::uint64_t>(born.generation));
        statistics_.peak_population =
            std::max(statistics_.peak_population, static_cast<std::uint64_t>(organisms_.size()));
        notify_born(born);

        // A parent that spent all its energy dies at once; only its body is left behind.
        if (parent->energy == 0) {
            record_death(*parent);
            ++statistics_.deaths_by_no_energy;
            ++statistics_.deaths_by_reproduction;
            leave_remains(*parent);
            std::erase_if(organisms_, [id](const Organism& organism) {
                return organism.id == id;
            });
        }
    }
}

bool Simulation::is_dead(const Organism& organism) const {
    return organism.energy == 0 || organism.age >= config_.maximum_age
        || (config_.water.enabled && organism.hydration == 0);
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
            if (std::find(killed_this_tick_.begin(), killed_this_tick_.end(), it->id) != killed_this_tick_.end()) {
                ++statistics_.deaths_by_predation;
            }
        } else if (config_.water.enabled && it->hydration == 0) {
            ++statistics_.deaths_by_thirst;
        } else {
            ++statistics_.deaths_by_age;
        }

        leave_remains(*it);
        it = organisms_.erase(it);
    }

    killed_this_tick_.clear();
}

const std::vector<Organism>& Simulation::organisms() const {
    return organisms_;
}

const World& Simulation::world() const {
    return world_;
}

const SimulationConfig& Simulation::config() const {
    return config_;
}

const SimulationStatistics& Simulation::statistics() const {
    return statistics_;
}

std::uint64_t Simulation::current_tick() const {
    return current_tick_;
}
