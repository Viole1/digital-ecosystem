#include "analytics/evolution_analytics.hpp"
#include "analytics/lineage_color.hpp"
#include "analytics/lineage_tracker.hpp"
#include "analytics/organism_inspector.hpp"
#include "core/energy_costs.hpp"
#include "core/season_cycle.hpp"
#include "experiments/scenarios.hpp"
#include "experiments/strategies.hpp"
#include "genetics/genome_diff.hpp"
#include "genetics/genome_edit.hpp"
#include "genetics/genome_mutator.hpp"
#include "persistence/replay.hpp"
#include "simulation/simulation.hpp"
#include "vm/disassembler.hpp"
#include "vm/virtual_machine.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {

int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            ++failures;                                                     \
            std::cout << "FAILED line " << __LINE__ << ": " #condition "\n"; \
        }                                                                   \
    } while (false)

constexpr auto SenseEnergy = static_cast<std::uint8_t>(SenseTarget::OwnEnergy);
constexpr auto SenseAge = static_cast<std::uint8_t>(SenseTarget::Age);
constexpr auto SenseLight = static_cast<std::uint8_t>(SenseTarget::LightEnergy);
constexpr auto SenseChemical = static_cast<std::uint8_t>(SenseTarget::ChemicalEnergy);

Organism make_organism(Genome genome) {
    return Organism{
        .id = 1,
        .genome = std::move(genome),
        .state = {},
        .energy = EnergyCosts::InitialEnergy,
        .age = 0,
        .generation = 0
    };
}

VMStepResult step(Organism& organism, std::uint64_t light_energy = 0, std::uint64_t chemical_energy = 0) {
    VMContext context;
    context.energy[static_cast<std::size_t>(ResourceType::Light)][0] = light_energy;
    context.energy[static_cast<std::size_t>(ResourceType::Chemical)][0] = chemical_energy;
    return VirtualMachine{}.step(organism, context);
}

// The energy of the cell in a one-cell world.
std::uint64_t cell_energy(const Simulation& simulation, ResourceType type = ResourceType::Light) {
    return simulation.world().cell(type, {}).available_energy();
}

void run_steps(Organism& organism, int count) {
    for (int i = 0; i < count; ++i) {
        step(organism);
    }
}

// ---- VM ----

void test_arithmetic_and_halt() {
    auto organism = make_organism(encode_program({
        {Opcode::Load, 0, 5, 0},
        {Opcode::Load, 1, 0xFD, 0xFF},  // -3
        {Opcode::Add, 2, 0, 1},
        {Opcode::Sub, 3, 0, 1},
        {Opcode::Halt, 0, 0, 0},
    }));

    run_steps(organism, 5);

    CHECK(organism.state.registers[2] == 2);
    CHECK(organism.state.registers[3] == 8);
    CHECK(organism.state.status == VMStatus::Halted);
    CHECK(organism.state.instruction_pointer == 4);
    CHECK(organism.energy == EnergyCosts::InitialEnergy - 5 * EnergyCosts::InstructionExecution);
}

void test_load_uses_16_bit_constant() {
    auto organism = make_organism(encode_program({ {Opcode::Load, 0, 0x34, 0x12} }));

    step(organism);

    CHECK(organism.state.registers[0] == 0x1234);
}

void test_jumps() {
    // r0 = 0, r1 = 1
    auto jz = make_organism(encode_program({
        {Opcode::Load, 1, 1, 0},
        {Opcode::Jz, 0, 3, 0},   // r0 == 0 -> jump
        {Opcode::Jz, 1, 3, 0},   // not reached
        {Opcode::Nop, 0, 0, 0},
    }));
    run_steps(jz, 2);
    CHECK(jz.state.instruction_pointer == 3);

    auto jz_not_taken = make_organism(encode_program({
        {Opcode::Load, 0, 1, 0},
        {Opcode::Jz, 0, 3, 0},   // r0 != 0 -> continue
        {Opcode::Nop, 0, 0, 0},
        {Opcode::Nop, 0, 0, 0},
    }));
    run_steps(jz_not_taken, 2);
    CHECK(jz_not_taken.state.instruction_pointer == 2);

    auto jlt = make_organism(encode_program({
        {Opcode::Load, 1, 1, 0},
        {Opcode::Jlt, 0, 1, 3},  // 0 < 1 -> jump
        {Opcode::Nop, 0, 0, 0},
        {Opcode::Jmp, 0, 0, 0},
    }));
    run_steps(jlt, 3);
    CHECK(jlt.state.instruction_pointer == 0);
}

void test_sense() {
    auto organism = make_organism(encode_program({
        {Opcode::Sense, 0, SenseEnergy, 0},
        {Opcode::Sense, 1, SenseAge, 0},
        {Opcode::Sense, 2, SenseLight, 0},
        {Opcode::Sense, 3, SenseChemical, 0},
    }));
    organism.age = 7;

    step(organism, 500, 70);
    step(organism, 500, 70);
    step(organism, 500, 70);
    step(organism, 500, 70);

    CHECK(organism.state.registers[0] == EnergyCosts::InitialEnergy - 1);
    CHECK(organism.state.registers[1] == 7);
    CHECK(organism.state.registers[2] == 500);
    CHECK(organism.state.registers[3] == 70);
}

void test_harvest_selects_resource() {
    auto organism = make_organism(encode_program({
        {Opcode::Load, 0, 4, 0},
        {Opcode::Harvest, 0, 0, 0},
        {Opcode::Harvest, 0, 1, 0},
    }));

    step(organism);
    const auto light = step(organism);
    const auto chemical = step(organism);

    CHECK(light.harvest_resource == ResourceType::Light);
    CHECK(chemical.harvest_resource == ResourceType::Chemical);
    CHECK(chemical.harvest_amount == 4);
}

void test_actions() {
    auto organism = make_organism(encode_program({
        {Opcode::Load, 0, 4, 0},
        {Opcode::Harvest, 0, 0, 0},
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Sleep, 2, 0, 0},
    }));

    step(organism);
    const auto harvest = step(organism);
    const auto replicate = step(organism);
    const auto sleep = step(organism);

    CHECK(harvest.action == VMAction::Harvest && harvest.harvest_amount == 4);
    CHECK(replicate.action == VMAction::Replicate);
    CHECK(sleep.action == VMAction::Sleep);
    CHECK(organism.state.sleep_ticks_remaining == 2);
    CHECK(organism.state.instruction_pointer == 4);
}

void expect_error(Genome genome, VMError expected, std::uint32_t expected_cost) {
    auto organism = make_organism(std::move(genome));

    const auto result = step(organism);

    CHECK(result.action == VMAction::None);
    CHECK(organism.state.status == VMStatus::Error);
    CHECK(organism.state.error == expected);
    CHECK(organism.state.instruction_pointer == 0);
    CHECK(organism.energy == EnergyCosts::InitialEnergy - expected_cost);
}

void test_errors() {
    constexpr auto cost = EnergyCosts::InstructionExecution;

    expect_error(encode_program({ {static_cast<Opcode>(0xFF), 0, 0, 0} }), VMError::UnknownOpcode, cost);
    expect_error(encode_program({ {Opcode::Load, 4, 1, 0} }), VMError::InvalidRegister, cost);
    expect_error(encode_program({ {Opcode::Add, 0, 1, 9} }), VMError::InvalidRegister, cost);
    expect_error(encode_program({ {Opcode::Jmp, 5, 0, 0} }), VMError::InvalidAddress, cost);
    expect_error(encode_program({ {Opcode::Sense, 0, 8, 0} }), VMError::InvalidSelector, cost);
    expect_error(encode_program({ {Opcode::Harvest, 0, 4, 0} }), VMError::InvalidSelector, cost);

    // Walking off the end of the genome fetches nothing, so it is free.
    auto organism = make_organism(encode_program({ {Opcode::Nop, 0, 0, 0} }));
    run_steps(organism, 2);
    CHECK(organism.state.error == VMError::ProgramCounterOutOfRange);
    CHECK(organism.energy == EnergyCosts::InitialEnergy - cost);
}

void test_overflow_and_negative_harvest() {
    auto overflow = make_organism(encode_program({ {Opcode::Add, 0, 0, 0} }));
    overflow.state.registers[0] = std::numeric_limits<std::int32_t>::max();
    step(overflow);
    CHECK(overflow.state.error == VMError::ArithmeticOverflow);
    CHECK(overflow.state.registers[0] == std::numeric_limits<std::int32_t>::max());

    auto negative = make_organism(encode_program({ {Opcode::Harvest, 0, 0, 0} }));
    negative.state.registers[0] = -1;
    step(negative);
    CHECK(negative.state.error == VMError::InvalidAmount);
}

void test_last_energy_prevents_action() {
    auto organism = make_organism(encode_program({ {Opcode::Load, 0, 5, 0} }));
    organism.energy = 1;

    step(organism);

    CHECK(organism.energy == 0);
    CHECK(organism.state.registers[0] == 0);
}

// ---- Simulation ----

void test_invalid_input_is_rejected() {
    bool rejected = false;
    try {
        Simulation simulation({ .maximum_population = 0 });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);

    Simulation simulation;
    for (const auto& bytes : { std::vector<std::uint8_t>{}, std::vector<std::uint8_t>{ 1, 2, 3 },
                               std::vector<std::uint8_t>(Genome::InstructionSize * (Genome::MaxInstructions + 1)) }) {
        rejected = false;
        try {
            simulation.add_organism(Genome{ bytes });
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        CHECK(rejected);
    }
}

void test_budget_limits_infinite_loop() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(encode_program({ {Opcode::Jmp, 0, 0, 0} }));

    simulation.tick();

    const auto& organism = simulation.organisms().front();
    const auto expected_cost = EnergyCosts::Maintenance + 8 * EnergyCosts::InstructionExecution;
    CHECK(organism.energy == EnergyCosts::InitialEnergy - expected_cost);
}

void test_harvest_is_limited_per_tick() {
    Simulation simulation({}, Environment{ 1000, 10000, 10, 5 });
    simulation.add_organism(encode_program({
        {Opcode::Load, 0, 100, 0},
        {Opcode::Harvest, 0, 0, 0},
        {Opcode::Jmp, 1, 0, 0},
    }));

    simulation.tick();

    // 8 instructions and maintenance cost 10 energy, harvesting gives at most 5.
    CHECK(simulation.organisms().front().energy == EnergyCosts::InitialEnergy - 10 + 5);
    CHECK(cell_energy(simulation) == 1000 + 10 - 5);
}

void test_harvest_limit_is_per_pool() {
    Simulation simulation({}, Environment{ 1000, 10000, 0, 5 }, Environment{ 1000, 10000, 0, 3 });
    simulation.add_organism(encode_program({
        {Opcode::Load, 0, 100, 0},
        {Opcode::Harvest, 0, 0, 0},
        {Opcode::Harvest, 0, 1, 0},
        {Opcode::Halt, 0, 0, 0},
    }));

    simulation.tick();

    CHECK(cell_energy(simulation) == 995);
    CHECK(cell_energy(simulation, ResourceType::Chemical) == 997);
    CHECK(simulation.statistics().energy_harvested[0] == 5);
    CHECK(simulation.statistics().energy_harvested[1] == 3);

    // Maintenance 2 and 4 instructions cost 6 energy, harvesting gives 8.
    CHECK(simulation.organisms().front().energy == EnergyCosts::InitialEnergy - 6 + 8);
}

void test_environment_tracks_base_regeneration_rate() {
    // The plain constructor treats its regeneration_rate as the base -- the common case, where a
    // cell's "current" rate is simply whatever it was built with.
    Environment environment{ 0, 1000, 10, 1 };
    CHECK(environment.base_regeneration_rate() == 10);

    // set_rates() (used by EnvironmentScheduler and by seasonal scaling) changes the current rate
    // but must never move the base, or repeated seasonal scaling would compound every tick.
    environment.set_rates(3, 1);
    CHECK(environment.regeneration_rate() == 3 && environment.base_regeneration_rate() == 10);

    // The 5-argument constructor (used only when restoring a snapshot) can set base independently
    // of the current rate, so a cell resumed mid-season keeps its true biome base.
    Environment restored{ 0, 1000, 3, 1, 10 };
    CHECK(restored.regeneration_rate() == 3 && restored.base_regeneration_rate() == 10);
}

void test_season_cycle_holds_then_blends_smoothly() {
    const SeasonCycle seasons(100, 20);

    // Most of a season (ticks 0..79) holds its named multiplier exactly.
    auto spring_start = seasons.state_at(0);
    CHECK(spring_start.index == 0);
    CHECK(spring_start.light_multiplier == Seasons[0].light_multiplier);

    auto spring_hold_end = seasons.state_at(79);
    CHECK(spring_hold_end.index == 0);
    CHECK(spring_hold_end.light_multiplier == Seasons[0].light_multiplier);

    // The last 20 ticks (80..99) blend linearly towards summer: halfway through the transition
    // (tick 90, blend = (90-80)/20 = 0.5) the multiplier should be halfway between spring's and
    // summer's.
    const auto halfway = seasons.state_at(90);
    const auto expected = (Seasons[0].light_multiplier + Seasons[1].light_multiplier) / 2.0;
    CHECK(std::abs(halfway.light_multiplier - expected) < 0.01);

    // Right at the season boundary (tick 100) it has fully become summer's value, with no jump
    // (same value as the limit approached just before it).
    const auto summer_start = seasons.state_at(100);
    CHECK(summer_start.index == 1);
    CHECK(std::abs(summer_start.light_multiplier - Seasons[1].light_multiplier) < 0.001);

    // The cycle wraps: tick 400 (4 seasons later) is identical to tick 0.
    const auto wrapped = seasons.state_at(400);
    CHECK(wrapped.index == 0 && wrapped.light_multiplier == spring_start.light_multiplier);

    // multiplier() picks the right resource out of state_at().
    CHECK(seasons.multiplier(ResourceType::Light, 0) == Seasons[0].light_multiplier);
    CHECK(seasons.multiplier(ResourceType::Chemical, 0) == Seasons[0].chemical_multiplier);

    bool rejected_zero_length = false;
    try {
        SeasonCycle(0, 0);
    } catch (const std::invalid_argument&) {
        rejected_zero_length = true;
    }
    CHECK(rejected_zero_length);

    bool rejected_long_transition = false;
    try {
        SeasonCycle(100, 100);
    } catch (const std::invalid_argument&) {
        rejected_long_transition = true;
    }
    CHECK(rejected_long_transition);
}

void test_simulation_scales_regeneration_with_season() {
    SimulationConfig config;
    config.season.enabled = true;
    config.season.season_ticks = 100;
    config.season.transition_ticks = 20;

    // A cell whose base rate is 10: at tick 1 (deep in spring) it should regenerate by spring's
    // light multiplier applied to that base, not by the raw base rate.
    Simulation simulation(config, Environment{ 0, 1000, 10, 0 });
    simulation.tick();

    const auto expected = static_cast<std::uint64_t>(std::lround(10 * Seasons[0].light_multiplier));
    CHECK(cell_energy(simulation) == expected);

    // Disabled by default: an otherwise identical simulation keeps its exact base rate forever.
    Simulation steady({}, Environment{ 0, 1000, 10, 0 });
    steady.tick();
    CHECK(cell_energy(steady) == 10);
}

void test_assign_biomes_covers_every_cell_and_is_deterministic() {
    RandomGenerator random_a(7);
    RandomGenerator random_b(7);
    const auto biomes_a = assign_biomes(32, 20, random_a);
    const auto biomes_b = assign_biomes(32, 20, random_b);

    CHECK(biomes_a.size() == 32u * 20u);
    CHECK(biomes_a == biomes_b);   // same seed, same map

    // Every cell got one of the four known biomes (an invalid enum value would mean a bug in the
    // nearest-seed search), and, with 8 seeds scattered over 640 cells, more than one biome type
    // actually shows up (it would be a suspicious generator if every cell landed on one biome).
    std::set<Biome> seen;
    for (const auto biome : biomes_a) {
        CHECK(biome == Biome::LightPlains || biome == Biome::ChemicalFields
            || biome == Biome::Wasteland || biome == Biome::Transitional);
        seen.insert(biome);
    }
    CHECK(seen.size() > 1);
}

void test_barren_cells_hold_no_energy() {
    // A zero-capacity cell is allowed (it is how the Wasteland biome is built) and stays empty
    // whatever regeneration or drops try to put in it.
    const Environment barren{ 0, 0, 0, 0 };
    CHECK(barren.maximum_energy() == 0);
    CHECK(barren.available_energy() == 0);

    Simulation simulation({}, Environment{ 0, 0, 5, 0 });
    for (int i = 0; i < 10; ++i) {
        simulation.tick();
    }
    CHECK(cell_energy(simulation) == 0);
}

void test_demo_world_has_empty_wasteland() {
    const auto start = make_demo_snapshot();
    const auto& world = start.simulation.world;
    std::size_t barren_cells = 0;
    std::size_t rich_cells = 0;
    const auto lights = world.cells(ResourceType::Light);
    const auto chemicals = world.cells(ResourceType::Chemical);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const auto& light = lights[i];
        const auto& chemical = chemicals[i];
        if (light.maximum_energy() == 0 && chemical.maximum_energy() == 0) {
            CHECK(light.available_energy() == 0 && chemical.available_energy() == 0);
            ++barren_cells;
        } else {
            ++rich_cells;
        }
    }
    CHECK(barren_cells > 0);
    CHECK(rich_cells > barren_cells);
}

void test_scheduler_applies_phase_rates() {
    const EnvironmentScheduler scheduler({ { 10, 5, 1 }, { 20, 7, 2 } });
    Environment environment{ 0, 1000, 1, 1 };

    scheduler.apply(environment, 9);
    CHECK(environment.regeneration_rate() == 1 && environment.harvest_rate() == 1);

    scheduler.apply(environment, 10);
    CHECK(environment.regeneration_rate() == 5 && environment.harvest_rate() == 1);

    scheduler.apply(environment, 19);
    CHECK(environment.regeneration_rate() == 5);

    scheduler.apply(environment, 1000);
    CHECK(environment.regeneration_rate() == 7 && environment.harvest_rate() == 2);

    bool rejected = false;
    try {
        EnvironmentScheduler({ { 10, 1, 1 }, { 10, 2, 2 } });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

void test_simulation_follows_schedule() {
    Simulation simulation({}, Environment{ 0, 1000, 10, 0 });
    simulation.set_schedule(ResourceType::Light, EnvironmentScheduler({ { 0, 10, 0 }, { 3, 50, 0 } }));

    simulation.tick();
    simulation.tick();
    CHECK(cell_energy(simulation) == 20);

    simulation.tick();
    CHECK(cell_energy(simulation) == 70);
}

void test_replication() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(encode_program({
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    }));

    simulation.tick();

    CHECK(simulation.organisms().size() == 2);
    const auto& parent = simulation.organisms()[0];
    const auto& child = simulation.organisms()[1];
    CHECK(parent.energy == EnergyCosts::InitialEnergy - 2 - 2 - EnergyCosts::Reproduction);
    CHECK(child.energy == EnergyCosts::OffspringEnergy);
    CHECK(child.generation == 1);
    CHECK(child.age == 0);
    CHECK(child.state.instruction_pointer == 0);

    simulation.tick();
    CHECK(simulation.organisms()[1].age == 1);
}

void test_replication_exhaustion_is_counted_as_its_own_death_cause() {
    // A parent whose energy is exactly the reproduction cost when it replicates spends everything
    // on the child and dies at once; that death is exhaustion by reproduction, not starvation or
    // predation. The idle prefix length that lands on exactly that energy depends on the cost
    // constants (and on how many instructions run per tick), so try every length instead of
    // hard-coding one.
    int exhausted_runs = 0;
    for (int idle_ticks = 0; idle_ticks < 60; ++idle_ticks) {
        Genome program;
        for (int i = 0; i < idle_ticks; ++i) {
            const auto nop = encode_program({ {Opcode::Nop, 0, 0, 0} });
            program.instructions.insert(program.instructions.end(), nop.instructions.begin(), nop.instructions.end());
        }
        const auto tail = encode_program({ {Opcode::Replicate, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} });
        program.instructions.insert(program.instructions.end(), tail.instructions.begin(), tail.instructions.end());

        Simulation simulation({}, Environment{ 0, 100, 0, 0 });
        simulation.add_organism(program);
        for (int i = 0; i < idle_ticks + 1; ++i) {
            simulation.tick();
        }
        const auto& stats = simulation.statistics();
        if (stats.deaths_by_reproduction > 0) {
            ++exhausted_runs;
            CHECK(stats.deaths_by_no_energy >= stats.deaths_by_reproduction);
        }
        CHECK(stats.deaths_by_predation == 0);
    }
    CHECK(exhausted_runs >= 1);
}

void test_replication_respects_population_limit() {
    Simulation simulation({ .maximum_population = 1 }, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(encode_program({ {Opcode::Replicate, 0, 0, 0} }));

    simulation.tick();

    CHECK(simulation.organisms().size() == 1);
    CHECK(simulation.organisms().front().energy == EnergyCosts::InitialEnergy - 2 - 1);
}

void test_sleep_skips_ticks() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(encode_program({
        {Opcode::Sleep, 2, 0, 0},
        {Opcode::Nop, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    }));

    for (int i = 0; i < 3; ++i) {
        simulation.tick();
    }
    CHECK(simulation.organisms().front().state.status == VMStatus::Ready);

    simulation.tick();
    CHECK(simulation.organisms().front().state.status == VMStatus::Halted);
}

void test_halted_organism_still_ages_and_pays_maintenance() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(encode_program({ {Opcode::Halt, 0, 0, 0} }));

    for (int i = 0; i < 3; ++i) {
        simulation.tick();
    }

    const auto& organism = simulation.organisms().front();
    CHECK(organism.age == 3);
    CHECK(organism.energy == EnergyCosts::InitialEnergy - 3 * EnergyCosts::Maintenance - 1);
}

void test_death_at_maximum_age_returns_energy() {
    Simulation simulation({ .maximum_age = 2 }, Environment{ 0, 1000, 0, 0 });
    simulation.add_organism(encode_program({ {Opcode::Halt, 0, 0, 0} }));

    simulation.tick();
    CHECK(simulation.organisms().size() == 1);

    simulation.tick();
    CHECK(simulation.organisms().empty());

    // 100 - 2 maintenance - 1 HALT - 2 maintenance = 95, half of it is returned (rounded down).
    CHECK(cell_energy(simulation) == 47);
}

void test_same_start_gives_same_result() {
    auto run = [] {
        Simulation simulation({}, Environment{ 1000, 10000, 10, 10 });
        simulation.add_organism(encode_program({
            {Opcode::Load, 0, 10, 0},
            {Opcode::Harvest, 0, 0, 0},
            {Opcode::Replicate, 0, 0, 0},
            {Opcode::Sleep, 0, 0, 0},
            {Opcode::Jmp, 1, 0, 0},
        }));
        for (int i = 0; i < 50; ++i) {
            simulation.tick();
        }
        return simulation;
    };

    const auto first = run();
    const auto second = run();

    CHECK(first.organisms().size() == second.organisms().size());
    CHECK(cell_energy(first) == cell_energy(second));
    for (std::size_t i = 0; i < first.organisms().size(); ++i) {
        CHECK(first.organisms()[i].id == second.organisms()[i].id);
        CHECK(first.organisms()[i].energy == second.organisms()[i].energy);
    }
}

// ---- Mutations ----

Genome make_test_genome() {
    return encode_program({
        {Opcode::Load, 1, 130, 0},
        {Opcode::Harvest, 2, 0, 0},
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Jmp, 1, 0, 0},
    });
}

std::size_t count_differences(const Genome& a, const Genome& b) {
    std::size_t differences = 0;
    for (std::size_t i = 0; i < a.instructions.size(); ++i) {
        differences += a.instructions[i] != b.instructions[i];
    }
    return differences;
}

void test_random_generator() {
    RandomGenerator first(42);
    RandomGenerator second(42);
    RandomGenerator other(43);

    bool same = true;
    bool different = false;
    bool in_range = true;
    for (int i = 0; i < 100; ++i) {
        const auto value = first.next_below(10);
        same = same && value == second.next_below(10);
        different = different || value != other.next_below(10);
        in_range = in_range && value < 10;
    }

    CHECK(same);
    CHECK(different);
    CHECK(in_range);
}

void test_mutation_probability_zero_copies_genome() {
    RandomGenerator random(1);
    const auto parent = make_test_genome();

    const auto child = GenomeMutator({ .probability_ppm = 0 }).mutate(parent, random);

    CHECK(child.instructions == parent.instructions);
}

void test_mutation_probability_max_changes_every_byte() {
    RandomGenerator random(1);
    const auto parent = make_test_genome();
    const auto parent_copy = parent;

    const auto child = GenomeMutator({ .probability_ppm = 1'000'000 }).mutate(parent, random);

    CHECK(child.instructions.size() == parent.instructions.size());
    CHECK(count_differences(parent, child) == parent.instructions.size());
    CHECK(parent.instructions == parent_copy.instructions);
}

void test_mutation_rate_is_close_to_probability() {
    RandomGenerator random(7);
    Genome parent;
    parent.instructions.assign(10000, 0x55);

    const auto child = GenomeMutator({ .probability_ppm = 500'000 }).mutate(parent, random);

    const auto changed = count_differences(parent, child);
    CHECK(changed > 4500 && changed < 5500);
}

void test_mutation_is_reproducible() {
    const auto parent = make_test_genome();
    const GenomeMutator mutator({ .probability_ppm = 300'000 });

    RandomGenerator first(5);
    RandomGenerator second(5);
    RandomGenerator other(6);

    CHECK(mutator.mutate(parent, first).instructions == mutator.mutate(parent, second).instructions);
    CHECK(mutator.mutate(parent, first).instructions != mutator.mutate(parent, other).instructions);
}

void test_invalid_mutation_probability_is_rejected() {
    bool rejected = false;
    try {
        GenomeMutator mutator({ .probability_ppm = 1'000'001 });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

void test_offspring_gets_mutated_genome() {
    const auto program = encode_program({
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    });

    Simulation no_mutations({ .mutation = { .probability_ppm = 0 } }, Environment{ 0, 100, 0, 0 });
    no_mutations.add_organism(program);
    no_mutations.tick();
    CHECK(no_mutations.organisms().size() == 2);
    CHECK(no_mutations.organisms()[1].genome.instructions == program.instructions);

    Simulation always_mutate({ .mutation = { .probability_ppm = 1'000'000 } }, Environment{ 0, 100, 0, 0 });
    always_mutate.add_organism(program);
    always_mutate.tick();
    CHECK(always_mutate.organisms().size() == 2);
    CHECK(always_mutate.organisms()[0].genome.instructions == program.instructions);
    CHECK(count_differences(program, always_mutate.organisms()[1].genome) == program.instructions.size());
}

void test_seed_controls_mutations() {
    auto child_genome = [](std::uint64_t seed) {
        Simulation simulation(
            { .mutation = { .probability_ppm = 500'000 }, .random_seed = seed },
            Environment{ 0, 100, 0, 0 });
        simulation.add_organism(make_test_genome());
        simulation.tick();
        return simulation.organisms().at(1).genome.instructions;
    };

    CHECK(child_genome(1) == child_genome(1));
    CHECK(child_genome(1) != child_genome(2));
}

// Whatever the bytes are, the VM must stay inside the genome and never crash.
void test_random_genomes_are_safe_for_vm() {
    RandomGenerator random(99);
    bool safe = true;

    for (int genome_number = 0; genome_number < 200; ++genome_number) {
        Genome genome;
        for (std::size_t i = 0; i < Genome::MaxInstructions * Genome::InstructionSize; ++i) {
            genome.instructions.push_back(static_cast<std::uint8_t>(random.next_below(256)));
        }

        auto organism = make_organism(std::move(genome));
        organism.energy = EnergyCosts::MaximumEnergy;

        for (int i = 0; i < 100; ++i) {
            step(organism, 1000);
            const auto& state = organism.state;
            safe = safe && (state.status != VMStatus::Ready
                || state.instruction_pointer < organism.genome.instruction_count());
        }
    }

    CHECK(safe);
}

// ---- Analytics ----

void test_statistics_count_births_and_mutations() {
    const auto program = encode_program({
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    });

    Simulation exact({ .mutation = { .probability_ppm = 0 } }, Environment{ 0, 100, 0, 0 });
    exact.add_organism(program);
    exact.tick();
    CHECK(exact.statistics().births == 1);
    CHECK(exact.statistics().mutated_births == 0);

    Simulation mutating({ .mutation = { .probability_ppm = 1'000'000 } }, Environment{ 0, 100, 0, 0 });
    mutating.add_organism(program);
    mutating.tick();
    CHECK(mutating.statistics().births == 1);
    CHECK(mutating.statistics().mutated_births == 1);
}

void test_statistics_track_peaks_even_after_decline() {
    const auto program = encode_program({
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    });

    Simulation sim({ .mutation = { .probability_ppm = 0 } }, Environment{ 0, 100, 0, 0 });
    sim.add_organism(program);
    CHECK(sim.statistics().peak_population == 1);
    CHECK(sim.statistics().max_generation_reached == 0);

    sim.tick();
    CHECK(sim.statistics().peak_population == 2);
    CHECK(sim.statistics().max_generation_reached == 1);

    // Both are high-water marks: they must not drop even once the population shrinks again,
    // which is what makes them useful for an end-of-run summary (see SimulationStatistics).
    while (!sim.organisms().empty()) {
        sim.tick();
    }
    CHECK(sim.statistics().peak_population == 2);
    CHECK(sim.statistics().max_generation_reached == 1);
}

void test_statistics_count_deaths_and_errors() {
    const auto halt = encode_program({ {Opcode::Halt, 0, 0, 0} });

    Simulation old_age({ .maximum_age = 2 }, Environment{ 0, 100, 0, 0 });
    old_age.add_organism(halt);
    old_age.tick();
    old_age.tick();
    CHECK(old_age.statistics().deaths_by_age == 1);
    CHECK(old_age.statistics().deaths_by_no_energy == 0);

    Simulation starving({}, Environment{ 0, 100, 0, 0 });
    starving.add_organism(halt);
    for (int i = 0; i < 60; ++i) {
        starving.tick();
    }
    CHECK(starving.statistics().deaths_by_no_energy == 1);
    CHECK(starving.statistics().deaths_by_age == 0);
    // Plain starvation is neither predation nor exhaustion by reproduction.
    CHECK(starving.statistics().deaths_by_predation == 0);
    CHECK(starving.statistics().deaths_by_reproduction == 0);

    Simulation broken({}, Environment{ 0, 100, 0, 0 });
    broken.add_organism(encode_program({ {static_cast<Opcode>(0xFF), 0, 0, 0} }));
    broken.tick();
    broken.tick();
    CHECK(broken.statistics().vm_errors == 1);
}

void test_snapshot() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    const auto halt = encode_program({ {Opcode::Halt, 0, 0, 0} });
    const auto nop = encode_program({ {Opcode::Nop, 0, 0, 0} });
    simulation.add_organism(halt);
    simulation.add_organism(halt);
    simulation.add_organism(nop);

    const auto snapshot = take_snapshot(simulation);

    CHECK(snapshot.population == 3);
    CHECK(snapshot.average_energy == EnergyCosts::InitialEnergy);
    CHECK(snapshot.max_generation == 0);
    CHECK(snapshot.distinct_genomes == 2);
    CHECK(snapshot.dominant_genome_count == 2);

    // An empty population must not cause a division by zero.
    CHECK(take_snapshot(Simulation{}).average_energy == 0);
}

void test_shannon_diversity() {
    Simulation single({}, Environment{ 0, 100, 0, 0 });
    const auto halt = encode_program({ {Opcode::Halt, 0, 0, 0} });
    const auto nop = encode_program({ {Opcode::Nop, 0, 0, 0} });
    single.add_organism(halt);
    single.add_organism(halt);
    CHECK(take_snapshot(single).shannon_diversity == 0);

    Simulation even({}, Environment{ 0, 100, 0, 0 });
    even.add_organism(halt);
    even.add_organism(nop);
    CHECK(std::abs(take_snapshot(even).shannon_diversity - std::log(2.0)) < 1e-12);

    // The same number of distinct genomes, but one genome dominates: lower diversity.
    Simulation skewed({}, Environment{ 0, 100, 0, 0 });
    for (int i = 0; i < 9; ++i) {
        skewed.add_organism(halt);
    }
    skewed.add_organism(nop);
    CHECK(take_snapshot(skewed).shannon_diversity < take_snapshot(even).shannon_diversity);
}

void test_lifespan_and_offspring_count_dead_organisms_only() {
    Simulation simulation({ .maximum_age = 2 }, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(encode_program({
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    }));

    simulation.tick();
    CHECK(take_snapshot(simulation).average_lifespan == 0);

    // The parent dies at age 2 with one child; the living child is not counted.
    simulation.tick();
    const auto snapshot = take_snapshot(simulation);
    CHECK(snapshot.average_lifespan == 2);
    CHECK(snapshot.average_offspring_per_organism == 1);
}

void test_csv_row_matches_header() {
    PopulationSnapshot snapshot;
    snapshot.tick = 3;
    snapshot.population = 2;
    snapshot.light_energy = 10;
    snapshot.chemical_energy = 20;
    snapshot.average_energy = 50;
    snapshot.max_generation = 1;
    snapshot.distinct_genomes = 2;
    snapshot.dominant_genome_count = 1;
    snapshot.shannon_diversity = 0.5;
    snapshot.average_lifespan = 7;
    snapshot.average_offspring_per_organism = 1.5;
    snapshot.totals = { .births = 4, .mutated_births = 1, .deaths_by_no_energy = 2, .deaths_by_age = 3, .vm_errors = 5, .energy_harvested = { 6, 7 } };

    std::ostringstream header;
    std::ostringstream row;
    write_csv_header(header);
    write_csv_row(row, snapshot);

    const auto header_text = header.str();
    const auto row_text = row.str();

    CHECK(row_text == "3,2,10,20,50,1,2,1,0.5,7,1.5,4,1,2,3,5,6,7\n");
    CHECK(std::count(header_text.begin(), header_text.end(), ',')
        == std::count(row_text.begin(), row_text.end(), ','));
}

// ---- World ----

constexpr auto SenseNorth = 1;
constexpr auto SenseEast = 2;

// A world of the given size where every cell has the same pools.
World make_world(std::uint16_t width, std::uint16_t height, std::uint64_t light = 0, std::uint32_t light_rate = 0) {
    return World(width, height, Environment{ light, 1000, light_rate, 10 }, Environment{ 0, 1, 0, 0 });
}

void test_world_geometry() {
    const auto world = make_world(3, 2);

    CHECK(world.contains({ 2, 1 }) && !world.contains({ 3, 0 }) && !world.contains({ 0, 2 }));

    // y grows to the south, so North is y - 1.
    CHECK(world.neighbor({ 1, 1 }, Direction::North) == Position(1, 0));
    CHECK(world.neighbor({ 1, 0 }, Direction::South) == Position(1, 1));
    CHECK(world.neighbor({ 1, 0 }, Direction::East) == Position(2, 0));
    CHECK(world.neighbor({ 1, 0 }, Direction::West) == Position(0, 0));

    CHECK(!world.neighbor({ 0, 0 }, Direction::North));
    CHECK(!world.neighbor({ 0, 0 }, Direction::West));
    CHECK(!world.neighbor({ 2, 1 }, Direction::East));
    CHECK(!world.neighbor({ 2, 1 }, Direction::South));
}

void test_world_cells() {
    auto world = make_world(3, 2, 10);
    world.cell(ResourceType::Light, { 2, 1 }) = Environment{ 50, 1000, 0, 10 };

    CHECK(world.cell(ResourceType::Light, { 0, 0 }).available_energy() == 10);
    CHECK(world.cell(ResourceType::Light, { 2, 1 }).available_energy() == 50);
    CHECK(world.total_energy(ResourceType::Light) == 5 * 10 + 50);
    CHECK(world.total_energy(ResourceType::Chemical) == 0);

    bool out_of_range = false;
    try {
        world.cell(ResourceType::Light, { 3, 0 });
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    CHECK(out_of_range);

    bool rejected = false;
    try {
        make_world(0, 5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

void test_move_and_sense_with_direction() {
    auto organism = make_organism(encode_program({
        {Opcode::Move, static_cast<std::uint8_t>(Direction::South), 0, 0},
        {Opcode::Move, 10, 0, 0},
    }));

    const auto move = step(organism);
    CHECK(move.action == VMAction::Move && move.move == MoveMode::South);
    CHECK(organism.energy == EnergyCosts::InitialEnergy - EnergyCosts::InstructionExecution);

    step(organism);
    CHECK(organism.state.error == VMError::InvalidSelector);

    auto looking = make_organism(encode_program({
        {Opcode::Sense, 0, SenseLight, SenseNorth},
        {Opcode::Sense, 1, SenseLight, SenseEast},
        {Opcode::Sense, 2, SenseLight, 0},
        {Opcode::Sense, 3, SenseLight, 5},
    }));
    VMContext context;
    context.energy[static_cast<std::size_t>(ResourceType::Light)] = { 7, 11, 22, 0, 0 };

    for (int i = 0; i < 3; ++i) {
        VirtualMachine{}.step(looking, context);
    }
    CHECK(looking.state.registers[0] == 11);
    CHECK(looking.state.registers[1] == 22);
    CHECK(looking.state.registers[2] == 7);

    VirtualMachine{}.step(looking, context);
    CHECK(looking.state.error == VMError::InvalidSelector);
}

void test_move_changes_cell_and_costs_energy() {
    Simulation simulation({}, make_world(3, 1));
    simulation.add_organism(encode_program({
        {Opcode::Move, static_cast<std::uint8_t>(Direction::East), 0, 0},
        {Opcode::Halt, 0, 0, 0},
    }), { 1, 0 });

    simulation.tick();

    const auto& organism = simulation.organisms().front();
    CHECK(organism.position == Position(2, 0));
    CHECK(organism.energy == EnergyCosts::InitialEnergy - EnergyCosts::Maintenance
        - 2 * EnergyCosts::InstructionExecution - EnergyCosts::Migration);

    // East of x = 2 is the edge of the world: the organism stays and does not pay for the move.
    Simulation blocked({}, make_world(3, 1));
    blocked.add_organism(encode_program({
        {Opcode::Move, static_cast<std::uint8_t>(Direction::East), 0, 0},
        {Opcode::Halt, 0, 0, 0},
    }), { 2, 0 });

    blocked.tick();
    CHECK(blocked.organisms().front().position == Position(2, 0));
    CHECK(blocked.organisms().front().energy
        == EnergyCosts::InitialEnergy - EnergyCosts::Maintenance - 2 * EnergyCosts::InstructionExecution);
}

void test_cells_have_separate_energy() {
    auto world = make_world(2, 1);
    world.cell(ResourceType::Light, { 1, 0 }) = Environment{ 500, 1000, 0, 5 };

    Simulation simulation({}, world);
    simulation.add_organism(encode_program({
        {Opcode::Load, 0, 100, 0},
        {Opcode::Harvest, 0, 0, 0},
        {Opcode::Sense, 1, SenseLight, SenseEast},
        {Opcode::Halt, 0, 0, 0},
    }), { 1, 0 });

    simulation.tick();

    CHECK(simulation.world().cell(ResourceType::Light, { 1, 0 }).available_energy() == 495);
    CHECK(simulation.world().cell(ResourceType::Light, { 0, 0 }).available_energy() == 0);

    // The east neighbor of the last column does not exist.
    CHECK(simulation.organisms().front().state.registers[1] == 0);

    // An organism on the empty cell next to it sees the energy of the rich cell.
    Simulation neighbor({}, world);
    neighbor.add_organism(encode_program({
        {Opcode::Sense, 0, SenseLight, SenseEast},
        {Opcode::Halt, 0, 0, 0},
    }), { 0, 0 });
    neighbor.tick();
    CHECK(neighbor.organisms().front().state.registers[0] == 500);
}

void test_offspring_and_returned_energy_stay_in_the_cell() {
    SimulationConfig config;
    config.maximum_age = 2;
    Simulation simulation(config, make_world(2, 1, 0, 0));
    simulation.add_organism(encode_program({
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Halt, 0, 0, 0},
    }), { 1, 0 });

    simulation.tick();
    CHECK(simulation.organisms().size() == 2);
    CHECK(simulation.organisms()[1].position == Position(1, 0));

    // The parent dies of old age and returns half of its energy to its own cell only.
    simulation.tick();
    CHECK(simulation.world().cell(ResourceType::Light, { 0, 0 }).available_energy() == 0);
    CHECK(simulation.world().cell(ResourceType::Light, { 1, 0 }).available_energy() > 0);
}

void test_organism_must_be_added_inside_the_world() {
    Simulation simulation({}, make_world(2, 2));
    simulation.add_organism(encode_program({ {Opcode::Halt, 0, 0, 0} }), { 1, 1 });

    bool rejected = false;
    try {
        simulation.add_organism(encode_program({ {Opcode::Halt, 0, 0, 0} }), { 2, 0 });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

void test_schedule_applies_to_every_cell() {
    Simulation simulation({}, make_world(2, 1, 0, 1));
    simulation.set_schedule(ResourceType::Light, EnvironmentScheduler({ { 0, 5, 0 } }));

    simulation.tick();

    CHECK(simulation.world().cell(ResourceType::Light, { 0, 0 }).available_energy() == 5);
    CHECK(simulation.world().cell(ResourceType::Light, { 1, 0 }).available_energy() == 5);
}

void test_climber_steps_towards_more_light() {
    auto world = make_world(3, 1);
    world.cell(ResourceType::Light, { 2, 0 }) = Environment{ 200, 1000, 0, 10 };

    Simulation simulation({}, world);
    simulation.add_organism(make_climber(), { 1, 0 });
    simulation.tick();
    CHECK(simulation.organisms().front().position == Position(2, 0));

    // In a rich cell the climber stays and eats; in a poor cell with nothing richer around it stays too.
    Simulation flat({}, make_world(3, 1, 100));
    flat.add_organism(make_climber(), { 1, 0 });
    flat.tick();
    CHECK(flat.organisms().front().position == Position(1, 0));

    Simulation poor({}, make_world(3, 1, 5));
    poor.add_organism(make_climber(), { 1, 0 });
    poor.tick();
    CHECK(poor.organisms().front().position == Position(1, 0));
}

// ---- Hunters, parasites and wandering ----

constexpr auto SenseCrowd = static_cast<std::uint8_t>(SenseTarget::Crowd);

const Genome idle = encode_program({ {Opcode::Halt, 0, 0, 0} });

// Sleeps after every action, so that it acts once per tick.
Genome attacker_program(Opcode steal) {
    return encode_program({ {steal, 0, 0, 0}, {Opcode::Sleep, 0, 0, 0}, {Opcode::Jmp, 0, 0, 0} });
}

void test_attack_and_leech_actions_and_crowd_sense() {
    auto organism = make_organism(encode_program({
        {Opcode::Attack, 0, 0, 0},
        {Opcode::Leech, 0, 0, 0},
        {Opcode::Sense, 0, SenseCrowd, 1},
    }));

    CHECK(step(organism).action == VMAction::Attack);
    CHECK(step(organism).action == VMAction::Leech);

    VMContext context;
    context.crowd = { 0, 3, 0, 0, 0 };
    VirtualMachine{}.step(organism, context);
    CHECK(organism.state.registers[0] == 3);
}

void test_attack_steals_from_richest_in_cell() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(idle);
    simulation.add_organism(encode_program({ {Opcode::Attack, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} }));

    simulation.tick();

    const auto& victim = simulation.organisms()[0];
    const auto& thief = simulation.organisms()[1];
    constexpr auto base = EnergyCosts::InitialEnergy - EnergyCosts::Maintenance - EnergyCosts::InstructionExecution;

    CHECK(victim.energy == base - EnergyCosts::AttackAmount);
    // The attacker pays for ATTACK and HALT, and receives AttackGainPercent of the stolen energy.
    CHECK(thief.energy == base - EnergyCosts::InstructionExecution
        + EnergyCosts::AttackAmount * EnergyCosts::AttackGainPercent / 100);
    CHECK(simulation.statistics().energy_stolen == EnergyCosts::AttackAmount);
    CHECK(simulation.statistics().kills == 0);
}

void test_steal_happens_once_per_tick_and_only_in_the_same_cell() {
    Simulation simulation({}, Environment{ 0, 100, 0, 0 });
    simulation.add_organism(idle);
    simulation.add_organism(encode_program({
        {Opcode::Attack, 0, 0, 0}, {Opcode::Attack, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} }));
    simulation.tick();
    CHECK(simulation.statistics().energy_stolen == EnergyCosts::AttackAmount);

    Simulation apart({}, make_world(2, 1));
    apart.add_organism(idle, { 1, 0 });
    apart.add_organism(encode_program({ {Opcode::Attack, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} }), { 0, 0 });
    apart.tick();
    CHECK(apart.statistics().energy_stolen == 0);
}

void test_attack_can_kill_and_leech_cannot() {
    Simulation attack({}, Environment{ 0, 100, 0, 0 });
    attack.add_organism(idle);
    attack.add_organism(attacker_program(Opcode::Attack));
    for (int i = 0; i < 5; ++i) {
        attack.tick();
    }
    CHECK(attack.organisms().size() == 1);
    CHECK(attack.statistics().kills == 1);
    // The kill is also counted as a death at zero energy, attributed to predation.
    CHECK(attack.statistics().deaths_by_no_energy == 1);
    CHECK(attack.statistics().deaths_by_predation == 1);
    CHECK(attack.statistics().deaths_by_reproduction == 0);

    // A leech moves LeechAmount per tick and returns all of it to the leecher.
    Simulation leech({}, Environment{ 0, 100, 0, 0 });
    leech.add_organism(idle);
    leech.add_organism(attacker_program(Opcode::Leech));
    leech.tick();
    CHECK(leech.statistics().energy_stolen == EnergyCosts::LeechAmount);

    // The host later dies of maintenance, but the leech never takes its last energy.
    for (int i = 0; i < 20; ++i) {
        leech.tick();
    }
    CHECK(leech.organisms().size() == 1);
    CHECK(leech.statistics().kills == 0);
}

void test_move_modes() {
    // Random moves are reproducible for a seed and differ between seeds.
    const auto random_walk = [](std::uint64_t seed) {
        SimulationConfig config;
        config.random_seed = seed;
        Simulation simulation(config, make_world(5, 5));
        simulation.add_organism(encode_program({
            {Opcode::Move, static_cast<std::uint8_t>(MoveMode::Random), 0, 0}, {Opcode::Jmp, 0, 0, 0} }), { 2, 2 });
        simulation.tick();
        return simulation.organisms().front().position;
    };
    CHECK(random_walk(1) == random_walk(1));
    bool varies = false;
    for (std::uint64_t seed = 2; seed < 12; ++seed) {
        varies = varies || !(random_walk(seed) == random_walk(1));
    }
    CHECK(varies);

    const auto move_program = [](MoveMode mode) {
        return encode_program({ {Opcode::Move, static_cast<std::uint8_t>(mode), 0, 0}, {Opcode::Halt, 0, 0, 0} });
    };

    // TowardLight goes to the richest neighbor, and stays when its own cell is the richest.
    auto world = make_world(3, 1);
    world.cell(ResourceType::Light, { 0, 0 }) = Environment{ 5, 1000, 0, 10 };
    world.cell(ResourceType::Light, { 2, 0 }) = Environment{ 50, 1000, 0, 10 };

    Simulation toward_light({}, world);
    toward_light.add_organism(move_program(MoveMode::TowardLight), { 1, 0 });
    toward_light.add_organism(move_program(MoveMode::TowardLight), { 2, 0 });
    toward_light.tick();
    CHECK(toward_light.organisms()[0].position == Position(2, 0));
    CHECK(toward_light.organisms()[1].position == Position(2, 0));
    // The one that stayed paid only for its instructions, the one that moved also for the step.
    CHECK(toward_light.organisms()[0].energy + EnergyCosts::Migration == toward_light.organisms()[1].energy);

    World chemical_world(3, 1, Environment{ 0, 100, 0, 10 }, Environment{ 0, 100, 0, 10 });
    chemical_world.cell(ResourceType::Chemical, { 0, 0 }) = Environment{ 30, 100, 0, 10 };
    Simulation toward_chemical({}, chemical_world);
    toward_chemical.add_organism(move_program(MoveMode::TowardChemical), { 1, 0 });
    toward_chemical.tick();
    CHECK(toward_chemical.organisms().front().position == Position(0, 0));

    // TowardCrowd goes to the neighbor with more organisms.
    Simulation toward_crowd({}, make_world(3, 1));
    toward_crowd.add_organism(move_program(MoveMode::TowardCrowd), { 0, 0 });
    toward_crowd.add_organism(idle, { 1, 0 });
    toward_crowd.tick();
    CHECK(toward_crowd.organisms()[0].position == Position(1, 0));

    // With no organisms around, the step is random: it never stays put on an open map.
    Simulation searching({}, make_world(3, 3));
    searching.add_organism(move_program(MoveMode::TowardCrowd), { 1, 1 });
    searching.tick();
    CHECK(!(searching.organisms().front().position == Position(1, 1)));
}

void test_crowd_sense_counts_other_organisms_around() {
    Simulation simulation({}, make_world(3, 1));
    simulation.add_organism(encode_program({
        {Opcode::Sense, 0, SenseCrowd, 0},
        {Opcode::Sense, 1, SenseCrowd, 2},
        {Opcode::Sense, 2, SenseCrowd, 4},
        {Opcode::Halt, 0, 0, 0},
    }), { 1, 0 });
    simulation.add_organism(idle, { 1, 0 });
    simulation.add_organism(idle, { 2, 0 });
    simulation.add_organism(idle, { 2, 0 });

    simulation.tick();

    // The organism itself is not counted. East of it two organisms share a cell, to the west the cell is empty.
    const auto& registers = simulation.organisms().front().state.registers;
    CHECK(registers[0] == 1);
    CHECK(registers[1] == 2);
    CHECK(registers[2] == 0);
}

void test_energy_drops() {
    const auto layout = [](std::uint64_t seed, std::uint32_t per_tick) {
        SimulationConfig config;
        config.random_seed = seed;
        config.drops[static_cast<std::size_t>(ResourceType::Light)] = { per_tick, 50 };
        Simulation simulation(config, make_world(4, 4));
        simulation.tick();

        std::vector<std::uint64_t> energies;
        for (const auto& cell : simulation.world().cells(ResourceType::Light)) {
            energies.push_back(cell.available_energy());
        }
        return energies;
    };

    const auto drops = layout(1, 3);
    CHECK(std::accumulate(drops.begin(), drops.end(), std::uint64_t{ 0 }) == 150);
    CHECK(drops == layout(1, 3));
    CHECK(drops != layout(2, 3));
    CHECK(layout(1, 0) == std::vector<std::uint64_t>(16, 0));

    // Drops use their own random stream: the mutations of a birth are the same with and without them.
    const auto child_genome = [](std::uint32_t per_tick) {
        SimulationConfig config;
        config.mutation = { .probability_ppm = 1'000'000, .mode = MutationMode::ValidOperands };
        config.drops[0] = { per_tick, 50 };
        Simulation simulation(config, make_world(2, 2));
        simulation.add_organism(encode_program({ {Opcode::Replicate, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} }));
        simulation.tick();
        return simulation.organisms()[1].genome.instructions;
    };
    CHECK(child_genome(0) == child_genome(5));
}

void test_new_strategies() {
    // The hunter has no light in its cell, so it first walks to the prey (MOVE TowardCrowd) and attacks it
    // on the third tick, when it has finished the instructions that did not fit into the first one.
    Simulation hunt({}, make_world(3, 1));
    hunt.add_organism(make_hunter(), { 0, 0 });
    hunt.add_organism(make_farmer(), { 1, 0 });
    hunt.tick();
    CHECK(hunt.organisms()[0].position == Position(1, 0));
    hunt.tick();
    hunt.tick();
    CHECK(hunt.statistics().energy_stolen == EnergyCosts::AttackAmount);

    // The parasite drains its host while it eats.
    Simulation parasite({}, Environment{ 100, 1000, 0, 10 });
    parasite.add_organism(make_parasite());
    parasite.add_organism(make_farmer());
    parasite.tick();
    CHECK(parasite.statistics().energy_stolen == EnergyCosts::LeechAmount);

    // A wanderer in a cell without light steps to a random neighbor and eats there.
    Simulation wander({}, make_world(3, 3));
    wander.add_organism(make_wanderer(), { 1, 1 });
    wander.tick();
    CHECK(!(wander.organisms().front().position == Position(1, 1)));

    auto world = make_world(3, 1);
    world.cell(ResourceType::Light, { 2, 0 }) = Environment{ 200, 1000, 0, 10 };
    Simulation forage({}, world);
    forage.add_organism(make_forager(), { 1, 0 });
    forage.tick();
    CHECK(forage.organisms().front().position == Position(2, 0));
    CHECK(forage.statistics().energy_harvested[0] > 0);
}

// ---- Lineage ----

void test_format_instruction() {
    CHECK(format_instruction({ Opcode::Load, 1, 130, 0 }) == "LOAD R1, 130");
    CHECK(format_instruction({ Opcode::Load, 0, 0xFF, 0xFF }) == "LOAD R0, -1");
    CHECK(format_instruction({ Opcode::Add, 0, 1, 2 }) == "ADD R0, R1, R2");
    CHECK(format_instruction({ Opcode::Jlt, 0, 1, 6 }) == "JLT R0, R1, 6");
    CHECK(format_instruction({ Opcode::Sense, 0, SenseChemical, 0 }) == "SENSE R0, ChemicalEnergy");
    CHECK(format_instruction({ Opcode::Sense, 0, SenseLight, 1 }) == "SENSE R0, LightEnergy, North");
    CHECK(format_instruction({ Opcode::Sense, 0, SenseLight, 4 }) == "SENSE R0, LightEnergy, West");
    CHECK(format_instruction({ Opcode::Move, 1, 0, 0 }) == "MOVE East");
    CHECK(format_instruction({ Opcode::Move, 4, 0, 0 }) == "MOVE Random");
    CHECK(format_instruction({ Opcode::Move, 7, 0, 0 }) == "MOVE TowardCrowd");
    CHECK(format_instruction({ Opcode::Attack, 0, 0, 0 }) == "ATTACK");
    CHECK(format_instruction({ Opcode::Leech, 0, 0, 0 }) == "LEECH");
    CHECK(format_instruction({ Opcode::Sense, 1, SenseCrowd, 0 }) == "SENSE R1, Crowd");
    CHECK(format_instruction({ Opcode::Move, 10, 0, 0 }) == "MOVE ?10");
    CHECK(format_instruction({ Opcode::Harvest, 2, 0, 0 }) == "HARVEST R2, Light");
    CHECK(format_instruction({ Opcode::Harvest, 2, 1, 0 }) == "HARVEST R2, Chemical");
    CHECK(format_instruction({ Opcode::Replicate, 0, 0, 0 }) == "REPLICATE");
    CHECK(format_instruction({ Opcode::Sleep, 3, 0, 0 }) == "SLEEP 3");

    // Invalid bytes are shown, not rejected.
    CHECK(format_instruction({ Opcode::Harvest, 0, 9, 0 }) == "HARVEST R0, ?9");
    CHECK(format_instruction({ static_cast<Opcode>(0xFF), 0, 0, 0 }) == "UNKNOWN 255");
}

void test_diff_genomes() {
    const auto parent = encode_program({ {Opcode::Nop, 0, 0, 0}, {Opcode::Harvest, 2, 0, 0}, {Opcode::Halt, 0, 0, 0} });
    const auto child = encode_program({ {Opcode::Nop, 0, 0, 0}, {Opcode::Harvest, 2, 1, 0}, {Opcode::Halt, 0, 0, 0} });

    CHECK(diff_genomes(parent, parent).empty());

    const auto changes = diff_genomes(parent, child);
    CHECK(changes.size() == 1);
    CHECK(changes[0].index == 1);
    CHECK(changes[0].kind == GenomeChange::Kind::Changed);
    CHECK((changes[0].before == Instruction{ Opcode::Harvest, 2, 0, 0 }));
    CHECK((changes[0].after == Instruction{ Opcode::Harvest, 2, 1, 0 }));
}

void test_diff_genomes_of_different_length() {
    const auto parent = encode_program({ {Opcode::Nop, 0, 0, 0}, {Opcode::Harvest, 2, 0, 0}, {Opcode::Halt, 0, 0, 0} });
    const auto longer = encode_program({
        {Opcode::Nop, 0, 0, 0}, {Opcode::Sleep, 1, 0, 0}, {Opcode::Harvest, 2, 0, 0}, {Opcode::Halt, 0, 0, 0} });

    // One inserted instruction is one change, not a change of everything after it.
    const auto inserted = diff_genomes(parent, longer);
    CHECK(inserted.size() == 1);
    CHECK(inserted[0].kind == GenomeChange::Kind::Inserted && inserted[0].index == 1);
    CHECK((inserted[0].after == Instruction{ Opcode::Sleep, 1, 0, 0 }));

    const auto deleted = diff_genomes(longer, parent);
    CHECK(deleted.size() == 1);
    CHECK(deleted[0].kind == GenomeChange::Kind::Deleted && deleted[0].index == 1);
    CHECK((deleted[0].before == Instruction{ Opcode::Sleep, 1, 0, 0 }));

    // An insertion together with a change of another instruction.
    const auto both = encode_program({
        {Opcode::Nop, 0, 0, 0}, {Opcode::Sleep, 1, 0, 0}, {Opcode::Harvest, 2, 1, 0}, {Opcode::Halt, 0, 0, 0} });
    const auto mixed = diff_genomes(parent, both);
    CHECK(mixed.size() == 2);
    CHECK(mixed[0].kind == GenomeChange::Kind::Inserted);
    CHECK(mixed[1].kind == GenomeChange::Kind::Changed && mixed[1].index == 2);
}

const Genome replicator = encode_program({ {Opcode::Replicate, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} });

void test_lineage_records_births_and_mutations() {
    SimulationConfig config;
    config.mutation = { .probability_ppm = 1'000'000, .mode = MutationMode::ValidOperands };
    Simulation simulation(config, Environment{ 0, 100, 0, 0 });
    LineageTracker lineage;
    simulation.add_observer(lineage);

    simulation.add_organism(replicator);
    simulation.tick();

    CHECK(lineage.records().size() == 2);
    const auto& root = lineage.records()[0];
    CHECK(root.organism_id == 1 && root.parent_id == 0 && root.generation == 0);
    CHECK(root.birth_tick == 0 && root.changes.empty());

    const auto& child = lineage.records()[1];
    CHECK(child.organism_id == 2 && child.parent_id == 1 && child.generation == 1);
    CHECK(child.birth_tick == 1);
    CHECK(!child.changes.empty());
    CHECK(simulation.organisms()[1].parent_id == 1);

    const auto chain = lineage.ancestry(2);
    CHECK(chain.size() == 2 && chain[0]->organism_id == 1 && chain[1]->organism_id == 2);
    CHECK(lineage.find(99) == nullptr);
    CHECK(lineage.ancestry(99).empty());
}

void test_lineage_without_mutations_and_deaths() {
    Simulation simulation({ .maximum_age = 2 }, Environment{ 0, 100, 0, 0 });
    LineageTracker lineage;
    simulation.add_observer(lineage);

    simulation.add_organism(replicator);
    simulation.tick();
    CHECK(lineage.records()[1].changes.empty());
    CHECK(!lineage.records()[0].death_tick);

    // The parent dies of old age on tick 2; the child is still alive.
    simulation.tick();
    CHECK(lineage.records()[0].death_tick == 2);
    CHECK(!lineage.records()[1].death_tick);
}

void test_lineage_retain_ancestry_of() {
    // 1 -> 2 -> 4 (alive), 1 -> 3 (dead end), 5 is an unrelated dead founder, 6 is alive.
    std::vector<LineageRecord> records{
        { .organism_id = 1, .parent_id = 0 }, { .organism_id = 2, .parent_id = 1, .generation = 1 },
        { .organism_id = 3, .parent_id = 1, .generation = 1 }, { .organism_id = 4, .parent_id = 2, .generation = 2 },
        { .organism_id = 5, .parent_id = 0 }, { .organism_id = 6, .parent_id = 0 } };
    LineageTracker lineage(std::move(records));

    lineage.retain_ancestry_of({ 4, 6 });

    CHECK(lineage.records().size() == 4);
    CHECK(lineage.find(3) == nullptr && lineage.find(5) == nullptr);
    const auto chain = lineage.ancestry(4);
    CHECK(chain.size() == 3 && chain[0]->organism_id == 1 && chain[2]->organism_id == 4);
    CHECK(lineage.find(6) != nullptr);

    lineage.retain_ancestry_of({});
    CHECK(lineage.records().empty());
}

void test_lineage_retain_ancestry_of_respects_depth_limit() {
    // 1 -> 2 -> 4, three generations deep, 4 alive.
    std::vector<LineageRecord> records{
        { .organism_id = 1, .parent_id = 0 }, { .organism_id = 2, .parent_id = 1, .generation = 1 },
        { .organism_id = 4, .parent_id = 2, .generation = 2 } };
    LineageTracker lineage(std::move(records));

    // Keeping only the two nearest generations (4 itself and its parent) drops the oldest
    // ancestor even though it is still part of 4's family tree.
    lineage.retain_ancestry_of({ 4 }, 2);

    CHECK(lineage.records().size() == 2);
    CHECK(lineage.find(1) == nullptr);
    CHECK(lineage.find(2) != nullptr && lineage.find(4) != nullptr);

    // The default (no second argument) keeps the full chain.
    LineageTracker unlimited(std::vector<LineageRecord>{
        { .organism_id = 1, .parent_id = 0 }, { .organism_id = 2, .parent_id = 1, .generation = 1 },
        { .organism_id = 4, .parent_id = 2, .generation = 2 } });
    unlimited.retain_ancestry_of({ 4 });
    CHECK(unlimited.records().size() == 3);
}

void test_lineage_color_retain_only() {
    std::vector<LineageRecord> records{
        { .organism_id = 1, .parent_id = 0 }, { .organism_id = 2, .parent_id = 1, .generation = 1 },
        { .organism_id = 3, .parent_id = 1, .generation = 1 } };
    LineageColorTracker colors(records);
    const auto kept = colors.color_of(2);

    colors.retain_only({ 2 });

    const auto after = colors.color_of(2);
    CHECK(after.r == kept.r && after.g == kept.g && after.b == kept.b);
    const auto forgotten = colors.color_of(3);
    CHECK(forgotten.r == 0 && forgotten.g == 0 && forgotten.b == 0);    // black = unknown organism
}

void test_lineage_csv() {
    LineageRecord record{ .organism_id = 2, .parent_id = 1, .generation = 1, .birth_tick = 5 };
    record.changes.push_back({ 1, { Opcode::Nop, 0, 0, 0 }, { Opcode::Halt, 0, 0, 0 } });

    std::ostringstream alive;
    write_lineage_csv_row(alive, record);
    CHECK(alive.str() == "2,1,1,5,,1\n");

    record.death_tick = 9;
    std::ostringstream dead;
    write_lineage_csv_row(dead, record);
    CHECK(dead.str() == "2,1,1,5,9,1\n");
}

void test_inspector_describes_organism_and_lineage() {
    LineageTracker lineage;
    lineage.on_organism_born({ .id = 1, .parent_id = 0, .generation = 0, .tick = 0, .changes = {} });
    lineage.on_organism_born({ .id = 2, .parent_id = 1, .generation = 1, .tick = 5,
                               .changes = { { 1, { Opcode::Harvest, 2, 0, 0 }, { Opcode::Harvest, 2, 1, 0 } } } });

    auto organism = make_organism(encode_program({
        {Opcode::Load, 1, 130, 0},
        {Opcode::Harvest, 2, 1, 0},
        {Opcode::Halt, 0, 0, 0},
    }));
    lineage.on_organism_born({ .id = 3, .parent_id = 2, .generation = 2, .tick = 8,
                               .changes = { { 3, { Opcode::Sleep, 0, 0, 0 }, { Opcode::Sleep, 0, 7, 0 } } } });
    organism.id = 3;
    organism.parent_id = 2;
    organism.generation = 2;
    organism.state.instruction_pointer = 1;

    const auto text = inspect_organism(organism, lineage);
    CHECK(text.find("ORGANISM #3") != std::string::npos);
    CHECK(text.find("Parent: #2") != std::string::npos);
    CHECK(text.find(" 00 LOAD R1, 130") != std::string::npos);
    CHECK(text.find(">01 HARVEST R2, Chemical") != std::string::npos);
    CHECK(text.find("Gen 1: 01 HARVEST R2, Light -> HARVEST R2, Chemical") != std::string::npos);
    CHECK(text.find("Gen 2: 03 SLEEP 0 -> SLEEP 0 (unused operand)") != std::string::npos);

    const auto root_text = inspect_organism(make_organism(replicator), lineage, 1);
    CHECK(root_text.find("Parent: none") != std::string::npos);
    CHECK(root_text.find("... 1 more") != std::string::npos);
    CHECK(root_text.find("none in this lineage") != std::string::npos);
}

void test_strategy_index() {
    CHECK(strategy_index(make_farmer()) == 0);
    CHECK(strategy_index(make_chemical_farmer()) == 4);
    CHECK(strategy_index(make_climber()) == 5);
    CHECK(strategy_index(make_hunter()) == 8);
    CHECK(strategy_index(make_parasite()) == 9);

    auto mutant = make_farmer();
    mutant.instructions[1] ^= 1;
    CHECK(strategy_index(mutant) == StrategyCount);
}

// ---- Valid operand mutations ----

void test_valid_operands_mutation_keeps_opcodes_valid() {
    RandomGenerator random(3);
    const auto parent = make_test_genome();
    const auto parent_copy = parent;
    const GenomeMutator mutator({ .probability_ppm = 1'000'000, .mode = MutationMode::ValidOperands });

    bool opcodes_valid = true;
    bool same_length = true;
    for (int i = 0; i < 100; ++i) {
        const auto child = mutator.mutate(parent, random);
        same_length = same_length && child.instructions.size() == parent.instructions.size();
        for (std::size_t n = 0; n < child.instruction_count(); ++n) {
            opcodes_valid = opcodes_valid
                && static_cast<std::uint8_t>(decode_instruction(child, n).opcode)
                    <= static_cast<std::uint8_t>(Opcode::Leech);
        }
    }

    CHECK(opcodes_valid);
    CHECK(same_length);
    CHECK(parent.instructions == parent_copy.instructions);
}

void test_valid_operands_mutation_keeps_resource_direction_and_look_valid() {
    RandomGenerator random(5);
    const Genome parent{ std::vector<std::uint8_t>(Genome::InstructionSize * Genome::MaxInstructions) };
    const GenomeMutator mutator({ .probability_ppm = 1'000'000, .mode = MutationMode::ValidOperands });

    int harvests = 0;
    int moves = 0;
    int senses = 0;
    bool valid = true;
    for (int i = 0; i < 20; ++i) {
        const auto child = mutator.mutate(parent, random);
        for (std::size_t n = 0; n < child.instruction_count(); ++n) {
            const auto instruction = decode_instruction(child, n);
            if (instruction.opcode == Opcode::Harvest) {
                ++harvests;
                valid = valid && instruction.b < ResourceCount;
            } else if (instruction.opcode == Opcode::Move) {
                ++moves;
                valid = valid && instruction.a < MoveModeCount;
            } else if (instruction.opcode == Opcode::Sense) {
                ++senses;
                valid = valid && instruction.c < SenseLookCount;
            }
        }
    }

    CHECK(harvests > 0 && moves > 0 && senses > 0);
    CHECK(valid);
}

// Runs mutants of a working program and counts how many of them break the VM.
int count_broken_mutants(MutationMode mode) {
    RandomGenerator random(11);
    const auto parent = make_test_genome();
    const GenomeMutator mutator({ .probability_ppm = 100'000, .mode = mode });

    int broken = 0;
    for (int i = 0; i < 300; ++i) {
        auto organism = make_organism(mutator.mutate(parent, random));
        organism.energy = EnergyCosts::MaximumEnergy;
        run_steps(organism, 20);
        broken += organism.state.status == VMStatus::Error;
    }
    return broken;
}

void test_valid_operands_mutants_break_less_often() {
    CHECK(count_broken_mutants(MutationMode::ValidOperands)
        < count_broken_mutants(MutationMode::ByteReplacement));
}

// ---- Structural mutations ----

void test_insert_and_delete_instruction_keep_jumps_working() {
    const auto original = encode_program({
        {Opcode::Jmp, 2, 0, 0}, {Opcode::Nop, 0, 0, 0}, {Opcode::Jlt, 0, 1, 1}, {Opcode::Halt, 0, 0, 0} });
    auto genome = original;

    // Both jumps still lead to the same instructions as before.
    insert_instruction(genome, 1, { Opcode::Sleep, 0, 0, 0 });
    CHECK(genome.instruction_count() == 5);
    CHECK((decode_instruction(genome, 0) == Instruction{ Opcode::Jmp, 3, 0, 0 }));
    CHECK((decode_instruction(genome, 1) == Instruction{ Opcode::Sleep, 0, 0, 0 }));
    CHECK((decode_instruction(genome, 3) == Instruction{ Opcode::Jlt, 0, 1, 2 }));

    // Deleting it again gives back the original program.
    delete_instruction(genome, 1);
    CHECK(genome.instructions == original.instructions);

    // The inserted instruction keeps its own target.
    insert_instruction(genome, 0, { Opcode::Jmp, 0, 0, 0 });
    CHECK((decode_instruction(genome, 0) == Instruction{ Opcode::Jmp, 0, 0, 0 }));
    CHECK((decode_instruction(genome, 1) == Instruction{ Opcode::Jmp, 3, 0, 0 }));

    // Appending moves no targets.
    auto appended = original;
    insert_instruction(appended, 4, { Opcode::Nop, 0, 0, 0 });
    CHECK((decode_instruction(appended, 0) == Instruction{ Opcode::Jmp, 2, 0, 0 }));
}

void test_delete_instruction_that_is_a_jump_target() {
    // A jump to the deleted instruction now leads to the one that followed it.
    auto genome = encode_program({ {Opcode::Jmp, 1, 0, 0}, {Opcode::Nop, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} });
    delete_instruction(genome, 1);
    CHECK((decode_instruction(genome, 0) == Instruction{ Opcode::Jmp, 1, 0, 0 }));
    CHECK((decode_instruction(genome, 1) == Instruction{ Opcode::Halt, 0, 0, 0 }));

    // If it was the last instruction, the jump leads to the new last one.
    auto last = encode_program({ {Opcode::Jmp, 2, 0, 0}, {Opcode::Nop, 0, 0, 0}, {Opcode::Halt, 0, 0, 0} });
    delete_instruction(last, 2);
    CHECK((decode_instruction(last, 0) == Instruction{ Opcode::Jmp, 1, 0, 0 }));
}

void test_structural_edits_reject_impossible_requests() {
    const auto throws = [](auto edit) {
        try {
            edit();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    auto single = encode_program({ {Opcode::Nop, 0, 0, 0} });
    CHECK(throws([&] { delete_instruction(single, 0); }));
    CHECK(throws([&] { insert_instruction(single, 2, { Opcode::Nop, 0, 0, 0 }); }));
    CHECK(throws([&] { delete_instruction(single, 1); }));

    Genome full{ std::vector<std::uint8_t>(Genome::InstructionSize * Genome::MaxInstructions) };
    CHECK(throws([&] { insert_instruction(full, 0, { Opcode::Nop, 0, 0, 0 }); }));
}

void test_structural_mutations_change_the_length() {
    const auto parent = make_test_genome();
    const auto length = parent.instruction_count();
    RandomGenerator random(1);

    const GenomeMutator insertion({ .probability_ppm = 0, .mode = MutationMode::ValidOperands, .insertion_ppm = 1'000'000 });
    const GenomeMutator deletion({ .probability_ppm = 0, .mode = MutationMode::ValidOperands, .deletion_ppm = 1'000'000 });
    const GenomeMutator both({ .probability_ppm = 0, .mode = MutationMode::ValidOperands,
                               .insertion_ppm = 1'000'000, .deletion_ppm = 1'000'000 });

    CHECK(insertion.mutate(parent, random).instruction_count() == length + 1);
    CHECK(deletion.mutate(parent, random).instruction_count() == length - 1);
    CHECK(both.mutate(parent, random).instruction_count() == length);

    // Neither the parent nor the validity of the child suffers, however often it happens.
    bool valid = true;
    for (int i = 0; i < 100; ++i) {
        valid = valid && insertion.mutate(parent, random).is_valid() && deletion.mutate(parent, random).is_valid();
    }
    CHECK(valid);
    CHECK(parent.instruction_count() == length);

    // Repeated insertions stop at the maximum length, repeated deletions at one instruction.
    auto growing = parent;
    auto shrinking = parent;
    for (int i = 0; i < 200; ++i) {
        growing = insertion.mutate(growing, random);
        shrinking = deletion.mutate(shrinking, random);
    }
    CHECK(growing.instruction_count() == Genome::MaxInstructions);
    CHECK(shrinking.instruction_count() == 1);

    bool rejected = false;
    try {
        GenomeMutator({ .insertion_ppm = 1'000'001 });
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

void test_structural_mutations_are_off_by_default() {
    // Without structural mutations a birth uses exactly the random numbers of the point mutations:
    // one draw for every opcode and operand, that is 4 per instruction. Experiments from before
    // structural mutations existed therefore give the same results.
    const auto parent = make_test_genome();
    RandomGenerator used_by_mutator(7);
    RandomGenerator counted(7);

    const GenomeMutator mutator({ .probability_ppm = 0, .mode = MutationMode::ValidOperands });
    CHECK(mutator.mutate(parent, used_by_mutator).instructions == parent.instructions);

    for (std::size_t i = 0; i < parent.instruction_count() * 4; ++i) {
        counted.next_below(MutationConfig::MaxProbabilityPpm);
    }
    CHECK(used_by_mutator.state() == counted.state());
}

void test_inspector_shows_insertions_and_deletions() {
    LineageTracker lineage;
    lineage.on_organism_born({ .id = 1, .parent_id = 0, .generation = 0, .tick = 0, .changes = {} });
    lineage.on_organism_born({ .id = 2, .parent_id = 1, .generation = 1, .tick = 5, .changes = {
        { 1, {}, { Opcode::Sleep, 1, 0, 0 }, GenomeChange::Kind::Inserted },
        { 2, { Opcode::Halt, 0, 0, 0 }, {}, GenomeChange::Kind::Deleted } } });

    auto organism = make_organism(encode_program({ {Opcode::Nop, 0, 0, 0} }));
    organism.id = 2;
    organism.parent_id = 1;
    organism.generation = 1;

    const auto text = inspect_organism(organism, lineage);
    CHECK(text.find("Gen 1: +01 SLEEP 1") != std::string::npos);
    CHECK(text.find("Gen 1: -02 HALT") != std::string::npos);
}

// ---- Snapshots and replays ----

// The text of a snapshot: two snapshots are the same state exactly when their texts are the same.
std::string snapshot_text(const Snapshot& snapshot) {
    std::ostringstream text;
    write_snapshot(text, snapshot);
    return text.str();
}

Snapshot read_text(const std::string& text) {
    std::istringstream in(text);
    return read_snapshot(in);
}

Snapshot advance(Snapshot snapshot, int ticks) {
    Simulation simulation(std::move(snapshot.simulation));
    LineageTracker lineage(std::move(snapshot.lineage));
    simulation.add_observer(lineage);

    for (int i = 0; i < ticks; ++i) {
        simulation.tick();
    }
    return make_snapshot(simulation, lineage);
}

bool rejects_snapshot(const std::string& text) {
    try {
        read_text(text);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void test_random_generator_state_continues_the_sequence() {
    RandomGenerator first(5);
    first.next();
    first.next();

    RandomGenerator second(first.state());
    CHECK(first.next() == second.next());
    CHECK(first.next_below(100) == second.next_below(100));
}

void test_snapshot_round_trip_and_continuation() {
    // A world with everything that is saved: different cells, a schedule, drops, mutations of all kinds,
    // moves, attacks, births and deaths.
    const auto start = make_demo_snapshot();
    const auto saved = advance(start, 200);
    const auto text = snapshot_text(saved);

    // Reading and writing again gives the same text.
    const auto loaded = read_text(text);
    CHECK(snapshot_text(loaded) == text);

    // Loading a snapshot and running on is the same as running without stopping.
    CHECK(snapshot_text(advance(loaded, 100)) == snapshot_text(advance(start, 300)));
    CHECK(snapshot_text(advance(saved, 100)) == snapshot_text(advance(start, 300)));

    // The death-cause counters survive the trip, with their subset relation intact.
    auto counters = saved;
    counters.simulation.statistics.deaths_by_no_energy = 9;
    counters.simulation.statistics.deaths_by_predation = 4;
    counters.simulation.statistics.deaths_by_reproduction = 3;
    const auto counters_back = read_text(snapshot_text(counters));
    CHECK(counters_back.simulation.statistics.deaths_by_predation == 4);
    CHECK(counters_back.simulation.statistics.deaths_by_reproduction == 3);

    // The demo state is rich enough to make that meaningful.
    CHECK(!loaded.simulation.organisms.empty());
    CHECK(loaded.lineage.size() > 24);
    CHECK(loaded.simulation.current_tick == 200);
}

void test_snapshot_keeps_schedules_and_pending_requests() {
    auto world = make_world(3, 2, 10, 1);
    world.cell(ResourceType::Chemical, { 2, 1 }) = Environment{ 7, 50, 3, 2 };

    Simulation simulation({}, world);
    simulation.set_schedule(ResourceType::Light, EnvironmentScheduler({ { 0, 5, 1 }, { 40, 2, 9 } }));
    simulation.add_organism(replicator, { 2, 1 });
    simulation.tick();
    CHECK(simulation.request_replication(1));

    LineageTracker lineage;
    const auto text = snapshot_text(make_snapshot(simulation, lineage));
    const auto loaded = read_text(text);

    CHECK(loaded.simulation.replication_requests.size() == 1);
    CHECK(loaded.simulation.schedulers[0].phases().size() == 2);
    CHECK(loaded.simulation.schedulers[0].phases()[1].start_tick == 40);
    CHECK(loaded.simulation.world.cell(ResourceType::Chemical, { 2, 1 }).maximum_energy() == 50);
    CHECK(snapshot_text(loaded) == text);
}

void test_damaged_snapshots_are_rejected() {
    const auto text = snapshot_text(advance(make_demo_snapshot(), 5));

    CHECK(rejects_snapshot(""));
    CHECK(rejects_snapshot("not a snapshot"));
    CHECK(rejects_snapshot("digital-ecosystem-snapshot 2\n"));
    CHECK(rejects_snapshot(text.substr(0, text.size() / 2)));        // cut off
    CHECK(rejects_snapshot(text.substr(0, text.size() - 4)));        // the "end" is missing

    const auto replace = [&](const std::string& from, const std::string& to) {
        auto copy = text;
        const auto at = copy.find(from);
        copy.replace(at, from.size(), to);
        return copy;
    };

    CHECK(rejects_snapshot(replace("world 36 22", "world 0 20")));        // an empty world
    CHECK(rejects_snapshot(replace("config 100", "config -100")));        // a negative number
    CHECK(rejects_snapshot(replace("config 100", "config 0")));           // an impossible configuration
    CHECK(rejects_snapshot(replace("mutation 5000 1", "mutation 5000 7"))); // an unknown mutation mode

    // An odd number of hex digits in the genome of the first organism: "id parent genome ...".
    const auto first_organism = text.find('\n', text.find("\norganisms ") + 1) + 1;
    const auto genome_start = text.find(' ', text.find(' ', first_organism) + 1) + 1;
    auto damaged = text;
    damaged.insert(genome_start, "0");
    CHECK(rejects_snapshot(damaged));
}

void test_simulation_rejects_inconsistent_state() {
    const auto good = advance(make_demo_snapshot(), 10).simulation;

    const auto rejects = [](SimulationState state) {
        try {
            Simulation simulation(std::move(state));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    CHECK(!rejects(good));

    auto duplicated = good;
    duplicated.organisms.push_back(duplicated.organisms.front());
    CHECK(rejects(duplicated));

    auto outside = good;
    outside.organisms.front().position = { 1000, 1000 };
    CHECK(rejects(outside));

    auto unknown_id = good;
    unknown_id.next_organism_id = 1;
    CHECK(rejects(unknown_id));

    auto broken_genome = good;
    broken_genome.organisms.front().genome.instructions.pop_back();
    CHECK(rejects(broken_genome));
}

// ---- Water and organic matter ----

// One-cell world with the given light, organic and water pools (the water pool holds up to 1000).
World make_wet_world(
    std::uint16_t width, std::uint16_t height, std::uint64_t light, std::uint64_t organic, std::uint64_t water,
    std::uint32_t water_regeneration = 0)
{
    return World(
        width, height,
        Environment{ light, 1000, 0, 10 },
        Environment{ 0, 1000, 0, 10 },
        Environment{ organic, 1000, 0, 20 },
        Environment{ water, 1000, water_regeneration, 20 });
}

SimulationConfig water_config() {
    SimulationConfig config;
    config.water.enabled = true;
    return config;
}

// The same simulation, but with every organism at the given hydration.
Simulation with_hydration(const Simulation& simulation, std::uint32_t hydration) {
    auto state = simulation.state();
    for (auto& organism : state.organisms) {
        organism.hydration = hydration;
    }
    return Simulation(std::move(state));
}

const Genome idler = encode_program({ {Opcode::Halt, 0, 0, 0} });

void test_water_is_off_by_default() {
    Simulation simulation({}, make_wet_world(1, 1, 0, 0, 0));
    simulation.add_organism(idler, { 0, 0 });

    for (int i = 0; i < 20; ++i) {
        simulation.tick();
    }
    CHECK(simulation.organisms().size() == 1);
    CHECK(simulation.organisms().front().hydration == EnergyCosts::MaximumHydration);
    CHECK(simulation.statistics().deaths_by_thirst == 0);
}

void test_organism_without_water_dies_of_thirst() {
    Simulation base(water_config(), make_wet_world(1, 1, 0, 0, 0));
    base.add_organism(idler, { 0, 0 });
    auto simulation = with_hydration(base, 2 * EnergyCosts::ThirstPerTick + 1);

    simulation.tick();
    simulation.tick();
    CHECK(simulation.organisms().size() == 1);
    CHECK(simulation.organisms().front().hydration == 1);

    simulation.tick();
    CHECK(simulation.organisms().empty());
    CHECK(simulation.statistics().deaths_by_thirst == 1);
    CHECK(simulation.statistics().deaths_by_no_energy == 0);
    CHECK(simulation.statistics().deaths_by_age == 0);
}

void test_passive_drinking_takes_water_from_the_cell() {
    Simulation base(water_config(), make_wet_world(1, 1, 0, 0, 100));
    base.add_organism(idler, { 0, 0 });
    auto simulation = with_hydration(base, 100);

    for (int i = 0; i < 10; ++i) {
        simulation.tick();
    }
    CHECK(simulation.organisms().front().hydration
        == 100 + 10 * (EnergyCosts::PassiveDrink - EnergyCosts::ThirstPerTick));
    CHECK(simulation.world().cell(ResourceType::Water, { 0, 0 }).available_energy()
        == 100 - 10 * EnergyCosts::PassiveDrink);
    CHECK(simulation.statistics().energy_harvested[static_cast<std::size_t>(ResourceType::Water)]
        == 10 * EnergyCosts::PassiveDrink);
}

void test_harvest_water_drinks_actively() {
    const auto drinker = encode_program({
        {Opcode::Load, 0, 50, 0},
        {Opcode::Harvest, 0, static_cast<std::uint8_t>(ResourceType::Water), 0},
        {Opcode::Halt, 0, 0, 0},
    });
    Simulation base(water_config(), make_wet_world(1, 1, 0, 0, 500));
    base.add_organism(drinker, { 0, 0 });
    auto simulation = with_hydration(base, 20);

    simulation.tick();
    // Passive drink and thirst first, then HARVEST up to the harvest rate of the water cell (20).
    CHECK(simulation.organisms().front().hydration
        == 20 + EnergyCosts::PassiveDrink - EnergyCosts::ThirstPerTick + 20);
    CHECK(simulation.world().cell(ResourceType::Water, { 0, 0 }).available_energy()
        == 500 - EnergyCosts::PassiveDrink - 20);
}

void test_dehydration_lowers_energy_gain() {
    const auto farmer = encode_program({
        {Opcode::Load, 0, 10, 0},
        {Opcode::Harvest, 0, static_cast<std::uint8_t>(ResourceType::Light), 0},
        {Opcode::Halt, 0, 0, 0},
    });
    const auto energy_after_one_tick = [&](const SimulationConfig& config, std::uint32_t hydration) {
        Simulation base(config, make_wet_world(1, 1, 100, 0, 0));
        base.add_organism(farmer, { 0, 0 });
        auto simulation = with_hydration(base, hydration);
        simulation.tick();
        return simulation.organisms().front().energy;
    };

    const auto hydrated = energy_after_one_tick(water_config(), EnergyCosts::MaximumHydration);
    const auto thirsty = energy_after_one_tick(water_config(), 30);
    const auto ignoring_water = energy_after_one_tick({}, 30);

    CHECK(thirsty < hydrated);
    CHECK(hydrated - thirsty >= 3);
    CHECK(ignoring_water == hydrated);
}

void test_reproduction_needs_hydration_and_newborns_start_hydrated() {
    const auto offspring_count = [&](std::uint32_t hydration) {
        Simulation base(water_config(), make_wet_world(1, 1, 0, 0, 0));
        base.add_organism(replicator, { 0, 0 });
        auto simulation = with_hydration(base, hydration);
        simulation.tick();
        return simulation.organisms().size();
    };
    CHECK(offspring_count(EnergyCosts::ReproductionMinHydration - 10) == 1);

    Simulation base(water_config(), make_wet_world(1, 1, 0, 0, 0));
    base.add_organism(replicator, { 0, 0 });
    auto simulation = with_hydration(base, 120);
    simulation.tick();
    CHECK(simulation.organisms().size() == 2);
    CHECK(simulation.organisms().back().hydration == EnergyCosts::OffspringHydration);
}

void test_water_senses_and_moves() {
    auto organism = make_organism(encode_program({
        {Opcode::Sense, 0, static_cast<std::uint8_t>(SenseTarget::Hydration), 0},
        {Opcode::Sense, 1, static_cast<std::uint8_t>(SenseTarget::WaterLevel), 0},
        {Opcode::Sense, 2, static_cast<std::uint8_t>(SenseTarget::OrganicEnergy), 0},
    }));
    organism.hydration = 77;
    VMContext context;
    context.energy[static_cast<std::size_t>(ResourceType::Water)][0] = 5;
    context.energy[static_cast<std::size_t>(ResourceType::Organic)][0] = 9;
    for (int i = 0; i < 3; ++i) {
        VirtualMachine{}.step(organism, context);
    }
    CHECK(organism.state.registers[0] == 77);
    CHECK(organism.state.registers[1] == 5);
    CHECK(organism.state.registers[2] == 9);

    // The cell to the east is the only wet one, the cell to the north-west has organic matter.
    auto world = make_wet_world(3, 1, 0, 0, 0);
    world.cell(ResourceType::Water, { 2, 0 }) = Environment{ 50, 1000, 0, 20 };
    world.cell(ResourceType::Organic, { 0, 0 }) = Environment{ 50, 1000, 0, 20 };
    Simulation simulation({}, world);
    simulation.add_organism(encode_program({ {Opcode::Move, static_cast<std::uint8_t>(MoveMode::TowardWater), 0, 0} }), { 1, 0 });
    simulation.add_organism(encode_program({ {Opcode::Move, static_cast<std::uint8_t>(MoveMode::TowardOrganic), 0, 0} }), { 1, 0 });
    simulation.tick();
    CHECK(simulation.organisms()[0].position == Position(2, 0));
    CHECK(simulation.organisms()[1].position == Position(0, 0));
}

void test_seasons_freeze_and_thaw_the_water() {
    const SeasonCycle seasons(100, 20);
    const auto spring = seasons.state_at(0);
    const auto winter = seasons.state_at(300);

    CHECK(spring.water_multiplier > 1.0 && spring.water_access == 1.0);
    CHECK(winter.water_multiplier < 1.0 && winter.water_access < 1.0);
    CHECK(seasons.multiplier(ResourceType::Water, 0) == Seasons[0].water_multiplier);
    CHECK(seasons.multiplier(ResourceType::Organic, 0) == 1.0);

    // Summer holds before it blends into autumn, winter blends into the snowmelt of spring.
    const auto melting = seasons.state_at(390);
    CHECK(melting.water_multiplier > winter.water_multiplier);
    CHECK(melting.water_access > winter.water_access);
}

void test_season_scales_water_regeneration() {
    SimulationConfig config;
    config.season.enabled = true;
    config.season.season_ticks = 100;
    config.season.transition_ticks = 20;

    auto world = make_wet_world(1, 1, 0, 0, 0, 10);
    Simulation simulation(config, world);
    simulation.tick();
    const auto expected = static_cast<std::uint64_t>(std::lround(10 * Seasons[0].water_multiplier));
    CHECK(simulation.world().cell(ResourceType::Water, { 0, 0 }).available_energy() == expected);
}

void test_dead_organism_leaves_organic_matter() {
    SimulationConfig config;
    config.organic.enabled = true;
    config.maximum_age = 1;

    Simulation simulation(config, make_wet_world(1, 1, 0, 0, 0));
    simulation.add_organism(idler, { 0, 0 });
    simulation.tick();

    CHECK(simulation.organisms().empty());
    CHECK(simulation.statistics().deaths_by_age == 1);
    const auto organic = simulation.world().cell(ResourceType::Organic, { 0, 0 }).available_energy();
    CHECK(organic > EnergyCosts::CorpseEnergy);
    CHECK(organic == simulation.statistics().organic_deposited);
    // Without the organic mechanic the energy goes to the light pool as it always did.
    CHECK(simulation.world().cell(ResourceType::Light, { 0, 0 }).available_energy() == 0);

    config.organic.enabled = false;
    Simulation plain(config, make_wet_world(1, 1, 0, 0, 0));
    plain.add_organism(idler, { 0, 0 });
    plain.tick();
    CHECK(plain.world().cell(ResourceType::Organic, { 0, 0 }).available_energy() == 0);
    CHECK(plain.world().cell(ResourceType::Light, { 0, 0 }).available_energy() > 0);
}

void test_organic_matter_decays_into_chemical_energy() {
    SimulationConfig config;
    config.organic.enabled = true;

    Simulation simulation(config, make_wet_world(1, 1, 0, 100, 0));
    simulation.tick();

    const auto rotten = 100 * EnergyCosts::OrganicDecayPercent / 100;
    CHECK(simulation.world().cell(ResourceType::Organic, { 0, 0 }).available_energy() == 100 - rotten);
    CHECK(simulation.world().cell(ResourceType::Chemical, { 0, 0 }).available_energy()
        == rotten * EnergyCosts::OrganicToChemicalPercent / 100);

    // A tiny leftover still rots, at least 1 per tick, until nothing is left.
    Simulation small(config, make_wet_world(1, 1, 0, 3, 0));
    for (int i = 0; i < 3; ++i) {
        small.tick();
    }
    CHECK(small.world().cell(ResourceType::Organic, { 0, 0 }).available_energy() == 0);
}

void test_organisms_scavenge_organic_matter() {
    const auto scavenger = encode_program({
        {Opcode::Load, 0, 30, 0},
        {Opcode::Harvest, 0, static_cast<std::uint8_t>(ResourceType::Organic), 0},
        {Opcode::Halt, 0, 0, 0},
    });
    SimulationConfig config;
    config.organic.enabled = true;

    Simulation simulation(config, make_wet_world(1, 1, 0, 100, 0));
    simulation.add_organism(scavenger, { 0, 0 });
    simulation.tick();

    // The harvest rate of the organic pool (20) limits what can be taken; decay happened first.
    const auto rotten = 100 * EnergyCosts::OrganicDecayPercent / 100;
    CHECK(simulation.world().cell(ResourceType::Organic, { 0, 0 }).available_energy() == 100 - rotten - 20);
    CHECK(simulation.statistics().energy_harvested[static_cast<std::size_t>(ResourceType::Organic)] == 20);
    CHECK(simulation.organisms().front().energy
        == EnergyCosts::InitialEnergy - EnergyCosts::Maintenance - 3 * EnergyCosts::InstructionExecution + 20);
}

void test_demo_world_has_dry_desert_and_wet_forest() {
    const auto start = make_demo_snapshot();
    CHECK(start.simulation.config.water.enabled && start.simulation.config.organic.enabled);

    const auto& light = start.simulation.world.cells(ResourceType::Light);
    const auto& water = start.simulation.world.cells(ResourceType::Water);
    std::uint64_t desert_capacity = 0, other_capacity = 0, desert_cells = 0, other_cells = 0;
    for (std::size_t i = 0; i < light.size(); ++i) {
        if (light[i].maximum_energy() == 0) {
            desert_capacity += water[i].maximum_energy();
            ++desert_cells;
        } else {
            other_capacity += water[i].maximum_energy();
            ++other_cells;
        }
    }
    CHECK(desert_cells > 0 && other_cells > 0);
    CHECK(desert_capacity / desert_cells <= 20);
    CHECK(other_capacity / other_cells >= 100);
}

void test_snapshot_keeps_hydration_and_the_new_pools() {
    auto saved = advance(make_demo_snapshot(), 50);
    saved.simulation.organisms.front().hydration = 37;
    saved.simulation.statistics.deaths_by_thirst = 5;

    const auto loaded = read_text(snapshot_text(saved));
    CHECK(loaded.simulation.organisms.front().hydration == 37);
    CHECK(loaded.simulation.statistics.deaths_by_thirst == 5);
    CHECK(loaded.simulation.config.water.enabled && loaded.simulation.config.organic.enabled);
    CHECK(loaded.simulation.world.total_energy(ResourceType::Water)
        == saved.simulation.world.total_energy(ResourceType::Water));
    CHECK(loaded.simulation.world.total_energy(ResourceType::Organic)
        == saved.simulation.world.total_energy(ResourceType::Organic));
}

void test_demo_scenario_uses_both_resources() {
    // The demo world has real springs of both resources, and a chemical farmer among its founders,
    // so a long enough run should harvest energy of both kinds (not just light). With the larger,
    // biome-clustered map the two kinds of springs sit farther apart than in the old uniform-random
    // world, so finding and exploiting a chemical spring can take over a thousand ticks -- this is
    // slower, deliberately: a sparser, clustered chemical supply is part of making every season but
    // winter more competitive (see season_cycle.hpp). 2000 ticks leaves comfortable margin over the
    // ~1250 it actually takes with the fixed demo seed.
    const auto start = make_demo_snapshot();
    CHECK(start.simulation.world.total_energy(ResourceType::Chemical) > 0);

    const auto after = advance(start, 2000);
    const auto& harvested = after.simulation.statistics.energy_harvested;
    CHECK(harvested[static_cast<std::size_t>(ResourceType::Light)] > 0);
    CHECK(harvested[static_cast<std::size_t>(ResourceType::Chemical)] > 0);
}

void test_replay_reproduces_the_experiment() {
    const auto replay = record_replay(make_demo_snapshot(), 150);
    CHECK(replay.ticks == 150);

    const auto result = play_replay(replay);
    CHECK(result.matches);
    CHECK(result.final_hash == replay.final_hash);
    CHECK(result.final.simulation.current_tick == 150);

    // The same after a trip through a file.
    std::ostringstream file;
    write_replay(file, replay);
    std::istringstream in(file.str());
    const auto read_back = read_replay(in);
    CHECK(read_back.ticks == 150 && read_back.final_hash == replay.final_hash);
    CHECK(play_replay(read_back).matches);

    // A different fingerprint is a mismatch, which is how a changed program shows up.
    auto tampered = replay;
    tampered.final_hash += 1;
    CHECK(!play_replay(tampered).matches);

    bool rejected = false;
    try {
        std::istringstream garbage("hello");
        read_replay(garbage);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    CHECK(rejected);
}

} // namespace

int main() {
    // A crash or uncaught exception during a test would otherwise abort() with no output at all
    // (std::cout's buffer is never flushed), making the failure impossible to diagnose. Catching
    // here guarantees at least one line naming the problem.
    try {
        test_arithmetic_and_halt();
        test_load_uses_16_bit_constant();
        test_jumps();
        test_sense();
        test_harvest_selects_resource();
        test_actions();
        test_errors();
        test_overflow_and_negative_harvest();
        test_last_energy_prevents_action();

        test_invalid_input_is_rejected();
        test_budget_limits_infinite_loop();
        test_harvest_is_limited_per_tick();
        test_harvest_limit_is_per_pool();
        test_environment_tracks_base_regeneration_rate();
        test_season_cycle_holds_then_blends_smoothly();
        test_simulation_scales_regeneration_with_season();
        test_assign_biomes_covers_every_cell_and_is_deterministic();
        test_barren_cells_hold_no_energy();
        test_demo_world_has_empty_wasteland();
        test_scheduler_applies_phase_rates();
        test_simulation_follows_schedule();
        test_world_geometry();
        test_world_cells();
        test_move_and_sense_with_direction();
        test_move_changes_cell_and_costs_energy();
        test_cells_have_separate_energy();
        test_offspring_and_returned_energy_stay_in_the_cell();
        test_organism_must_be_added_inside_the_world();
        test_schedule_applies_to_every_cell();
        test_climber_steps_towards_more_light();
        test_attack_and_leech_actions_and_crowd_sense();
        test_attack_steals_from_richest_in_cell();
        test_steal_happens_once_per_tick_and_only_in_the_same_cell();
        test_attack_can_kill_and_leech_cannot();
        test_move_modes();
        test_crowd_sense_counts_other_organisms_around();
        test_energy_drops();
        test_new_strategies();
        test_replication();
        test_replication_exhaustion_is_counted_as_its_own_death_cause();
        test_replication_respects_population_limit();
        test_sleep_skips_ticks();
        test_halted_organism_still_ages_and_pays_maintenance();
        test_death_at_maximum_age_returns_energy();
        test_same_start_gives_same_result();

        test_random_generator();
        test_mutation_probability_zero_copies_genome();
        test_mutation_probability_max_changes_every_byte();
        test_mutation_rate_is_close_to_probability();
        test_mutation_is_reproducible();
        test_invalid_mutation_probability_is_rejected();
        test_offspring_gets_mutated_genome();
        test_seed_controls_mutations();
        test_random_genomes_are_safe_for_vm();

        test_statistics_count_births_and_mutations();
        test_statistics_track_peaks_even_after_decline();
        test_statistics_count_deaths_and_errors();
        test_snapshot();
        test_shannon_diversity();
        test_lifespan_and_offspring_count_dead_organisms_only();
        test_csv_row_matches_header();
        test_format_instruction();
        test_diff_genomes();
        test_diff_genomes_of_different_length();
        test_lineage_records_births_and_mutations();
        test_lineage_without_mutations_and_deaths();
        test_lineage_retain_ancestry_of();
        test_lineage_retain_ancestry_of_respects_depth_limit();
        test_lineage_color_retain_only();
        test_lineage_csv();
        test_inspector_describes_organism_and_lineage();
        test_strategy_index();

        test_insert_and_delete_instruction_keep_jumps_working();
        test_delete_instruction_that_is_a_jump_target();
        test_structural_edits_reject_impossible_requests();
        test_structural_mutations_change_the_length();
        test_structural_mutations_are_off_by_default();
        test_inspector_shows_insertions_and_deletions();

        test_random_generator_state_continues_the_sequence();
        test_snapshot_round_trip_and_continuation();
        test_snapshot_keeps_schedules_and_pending_requests();
        test_damaged_snapshots_are_rejected();
        test_simulation_rejects_inconsistent_state();
        test_water_is_off_by_default();
        test_organism_without_water_dies_of_thirst();
        test_passive_drinking_takes_water_from_the_cell();
        test_harvest_water_drinks_actively();
        test_dehydration_lowers_energy_gain();
        test_reproduction_needs_hydration_and_newborns_start_hydrated();
        test_water_senses_and_moves();
        test_seasons_freeze_and_thaw_the_water();
        test_season_scales_water_regeneration();
        test_dead_organism_leaves_organic_matter();
        test_organic_matter_decays_into_chemical_energy();
        test_organisms_scavenge_organic_matter();
        test_demo_world_has_dry_desert_and_wet_forest();
        test_snapshot_keeps_hydration_and_the_new_pools();
        test_demo_scenario_uses_both_resources();
        test_replay_reproduces_the_experiment();
        test_valid_operands_mutation_keeps_opcodes_valid();
        test_valid_operands_mutation_keeps_resource_direction_and_look_valid();
        test_valid_operands_mutants_break_less_often();

        if (failures == 0) {
            std::cout << "All tests passed\n";
        }
        return failures == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cout << "UNCAUGHT EXCEPTION: " << error.what() << std::endl;
        return 2;
    } catch (...) {
        std::cout << "UNCAUGHT UNKNOWN EXCEPTION" << std::endl;
        return 2;
    }
}
