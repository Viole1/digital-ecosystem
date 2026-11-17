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
#include <numeric>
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
    expect_error(encode_program({ {Opcode::Sense, 0, 5, 0} }), VMError::InvalidSelector, cost);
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
        {Opcode::Move, 8, 0, 0},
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
    CHECK(format_instruction({ Opcode::Move, 9, 0, 0 }) == "MOVE ?9");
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
    test_valid_operands_mutation_keeps_resource_direction_and_look_valid();
    test_valid_operands_mutants_break_less_often();

    if (failures == 0) {
        std::cout << "All tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
