#include "analytics/evolution_analytics.hpp"
#include "analytics/lineage_tracker.hpp"
#include "analytics/organism_inspector.hpp"
#include "core/energy_costs.hpp"
#include "experiments/strategies.hpp"
#include "genetics/genome_diff.hpp"
#include "genetics/genome_mutator.hpp"
#include "simulation/simulation.hpp"
#include "vm/disassembler.hpp"
#include "vm/virtual_machine.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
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
    return VirtualMachine{}.step(organism, VMContext{ { light_energy, chemical_energy } });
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
    expect_error(encode_program({ {Opcode::Sense, 0, 4, 0} }), VMError::InvalidSelector, cost);
    expect_error(encode_program({ {Opcode::Harvest, 0, 2, 0} }), VMError::InvalidSelector, cost);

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
    CHECK(simulation.environment().available_energy() == 1000 + 10 - 5);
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

    CHECK(simulation.environment(ResourceType::Light).available_energy() == 995);
    CHECK(simulation.environment(ResourceType::Chemical).available_energy() == 997);
    CHECK(simulation.statistics().energy_harvested[0] == 5);
    CHECK(simulation.statistics().energy_harvested[1] == 3);

    // Maintenance 2 and 4 instructions cost 6 energy, harvesting gives 8.
    CHECK(simulation.organisms().front().energy == EnergyCosts::InitialEnergy - 6 + 8);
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
    CHECK(simulation.environment().available_energy() == 20);

    simulation.tick();
    CHECK(simulation.environment().available_energy() == 70);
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
    CHECK(simulation.environment().available_energy() == 47);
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
    CHECK(first.environment().available_energy() == second.environment().available_energy());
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

// ---- Lineage ----

void test_format_instruction() {
    CHECK(format_instruction({ Opcode::Load, 1, 130, 0 }) == "LOAD R1, 130");
    CHECK(format_instruction({ Opcode::Load, 0, 0xFF, 0xFF }) == "LOAD R0, -1");
    CHECK(format_instruction({ Opcode::Add, 0, 1, 2 }) == "ADD R0, R1, R2");
    CHECK(format_instruction({ Opcode::Jlt, 0, 1, 6 }) == "JLT R0, R1, 6");
    CHECK(format_instruction({ Opcode::Sense, 0, SenseChemical, 0 }) == "SENSE R0, ChemicalEnergy");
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
    CHECK((changes[0].before == Instruction{ Opcode::Harvest, 2, 0, 0 }));
    CHECK((changes[0].after == Instruction{ Opcode::Harvest, 2, 1, 0 }));

    bool rejected = false;
    try {
        diff_genomes(parent, encode_program({ {Opcode::Nop, 0, 0, 0} }));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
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
                    <= static_cast<std::uint8_t>(Opcode::Halt);
        }
    }

    CHECK(opcodes_valid);
    CHECK(same_length);
    CHECK(parent.instructions == parent_copy.instructions);
}

void test_valid_operands_mutation_keeps_harvest_resource_valid() {
    RandomGenerator random(5);
    const Genome parent{ std::vector<std::uint8_t>(Genome::InstructionSize * Genome::MaxInstructions) };
    const GenomeMutator mutator({ .probability_ppm = 1'000'000, .mode = MutationMode::ValidOperands });

    int harvests = 0;
    bool resources_valid = true;
    for (int i = 0; i < 20; ++i) {
        const auto child = mutator.mutate(parent, random);
        for (std::size_t n = 0; n < child.instruction_count(); ++n) {
            const auto instruction = decode_instruction(child, n);
            if (instruction.opcode == Opcode::Harvest) {
                ++harvests;
                resources_valid = resources_valid && instruction.b < ResourceCount;
            }
        }
    }

    CHECK(harvests > 0);
    CHECK(resources_valid);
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

} // namespace

int main() {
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
    test_scheduler_applies_phase_rates();
    test_simulation_follows_schedule();
    test_replication();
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
    test_statistics_count_deaths_and_errors();
    test_snapshot();
    test_shannon_diversity();
    test_lifespan_and_offspring_count_dead_organisms_only();
    test_csv_row_matches_header();
    test_format_instruction();
    test_diff_genomes();
    test_lineage_records_births_and_mutations();
    test_lineage_without_mutations_and_deaths();
    test_lineage_csv();
    test_inspector_describes_organism_and_lineage();
    test_strategy_index();
    test_valid_operands_mutation_keeps_opcodes_valid();
    test_valid_operands_mutation_keeps_harvest_resource_valid();
    test_valid_operands_mutants_break_less_often();

    if (failures == 0) {
        std::cout << "All tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
