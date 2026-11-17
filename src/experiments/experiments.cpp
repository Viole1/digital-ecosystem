// Evolution experiments, see docs/experiments.md. Prints the results to stdout.

#include "analytics/evolution_analytics.hpp"
#include "experiments/strategies.hpp"
#include "simulation/simulation.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr int Ticks = 10000;
constexpr int LateWindow = 1000;
constexpr int Seeds = 10;

// Both energy sources of a world. Without a chemical pool there is no chemical energy.
struct World {
    Environment light;
    Environment chemical{ 0, 1, 0, 0 };
};

const World NormalEnvironment{ Environment{ 2000, 10000, 20, 10 } };
const World ScarceEnvironment{ Environment{ 500, 10000, 5, 3 } };

// The same total energy supply, but the sources are swapped.
const World LightWorld{ Environment{ 2000, 10000, 100, 10 }, Environment{ 2000, 10000, 20, 10 } };
const World ChemicalWorld{ Environment{ 2000, 10000, 20, 10 }, Environment{ 2000, 10000, 100, 10 } };

struct RunResult {
    PopulationSnapshot final;
    std::size_t peak_population{};
    std::uint64_t limit_tick{};       // first tick at the population limit, 0 if never reached
    std::uint64_t extinction_tick{};  // first tick with no organisms, 0 if the population survived
    std::size_t late_min{};           // population range over the last LateWindow ticks
    std::size_t late_max{};
    std::size_t largest_drop{};       // biggest population loss within one tick
    // Final population per strategy_index(); the last slot counts mutants.
    std::vector<std::size_t> survivors = std::vector<std::size_t>(StrategyCount + 1);
};

RunResult run(const SimulationConfig& config, const World& world, const std::vector<Genome>& founders) {
    Simulation simulation(config, world.light, world.chemical);
    for (const auto& genome : founders) {
        simulation.add_organism(genome);
    }

    RunResult result;
    std::size_t previous = founders.size();
    result.late_min = previous;

    for (int tick = 1; tick <= Ticks; ++tick) {
        simulation.tick();

        const auto population = simulation.organisms().size();
        result.peak_population = std::max(result.peak_population, population);
        if (result.limit_tick == 0 && population >= config.maximum_population) {
            result.limit_tick = tick;
        }
        if (result.extinction_tick == 0 && population == 0) {
            result.extinction_tick = tick;
        }
        if (previous > population) {
            result.largest_drop = std::max(result.largest_drop, previous - population);
        }
        if (tick == Ticks - LateWindow + 1) {
            result.late_min = result.late_max = population;
        }
        if (tick > Ticks - LateWindow) {
            result.late_min = std::min(result.late_min, population);
            result.late_max = std::max(result.late_max, population);
        }
        previous = population;
    }

    result.final = take_snapshot(simulation);
    for (const auto& organism : simulation.organisms()) {
        ++result.survivors[strategy_index(organism.genome)];
    }
    return result;
}

struct Row {
    std::string label;
    std::vector<double> values;
};

void print_table(const std::vector<std::string>& headers, std::vector<Row> rows) {
    if (rows.size() > 1) {
        Row mean{ "mean", std::vector<double>(headers.size()) };
        for (const auto& row : rows) {
            for (std::size_t i = 0; i < headers.size(); ++i) {
                mean.values[i] += row.values[i] / rows.size();
            }
        }
        rows.push_back(mean);
    }

    std::cout << std::left << std::setw(14) << "run" << std::right;
    for (const auto& header : headers) {
        std::cout << std::setw(13) << header;
    }
    std::cout << '\n';

    for (const auto& row : rows) {
        std::cout << std::left << std::setw(14) << row.label << std::right;
        for (const auto value : row.values) {
            std::cout << std::setw(13) << std::fixed << std::setprecision(value == static_cast<long long>(value) ? 0 : 2) << value;
        }
        std::cout << '\n';
    }
    std::cout << '\n';
}

struct Labeled {
    std::string label;
    RunResult result;
};

void print_results(const std::vector<Labeled>& runs) {
    std::vector<Row> dynamics;
    std::vector<Row> genetics;

    for (const auto& [label, r] : runs) {
        const auto& s = r.final;
        const double dominant_share = s.population == 0 ? 0.0 : 100.0 * s.dominant_genome_count / s.population;
        const double mutated_share = s.totals.births == 0 ? 0.0 : 100.0 * s.totals.mutated_births / s.totals.births;

        dynamics.push_back({ label, {
            double(s.population), double(r.peak_population), double(r.limit_tick), double(r.extinction_tick),
            double(r.late_min), double(r.late_max), double(r.largest_drop),
            double(s.totals.energy_harvested[0]), double(s.totals.energy_harvested[1]),
            s.average_lifespan, s.average_offspring_per_organism } });

        std::vector<double> genetic_values = {
            double(s.distinct_genomes), dominant_share, s.shannon_diversity,
            double(s.max_generation), double(s.totals.vm_errors), mutated_share };
        for (const auto count : r.survivors) {
            genetic_values.push_back(static_cast<double>(count));
        }
        genetics.push_back({ label, genetic_values });
    }

    print_table({ "pop", "peak", "limit_tick", "extinct_at", "late_min", "late_max", "max_drop",
                  "light_harv", "chem_harv", "lifespan", "offspring" }, dynamics);

    std::vector<std::string> genetic_headers = { "genomes", "dominant%", "shannon", "max_gen", "vm_errors", "mutated%" };
    for (std::size_t i = 0; i <= StrategyCount; ++i) {
        genetic_headers.push_back(strategy_name(i));
    }
    print_table(genetic_headers, genetics);
}

std::vector<Genome> copies(const Genome& genome, int count) {
    return std::vector<Genome>(count, genome);
}

SimulationConfig make_config(std::uint32_t mutation_ppm, std::uint64_t seed = 1) {
    SimulationConfig config;
    config.mutation.probability_ppm = mutation_ppm;
    config.mutation.mode = MutationMode::ValidOperands;
    config.random_seed = seed;
    return config;
}

std::vector<Labeled> run_seeds(std::uint32_t mutation_ppm, const World& world) {
    std::vector<Labeled> runs;
    for (int seed = 1; seed <= Seeds; ++seed) {
        runs.push_back({ "seed " + std::to_string(seed),
                         run(make_config(mutation_ppm, seed), world, copies(make_farmer(), 10)) });
    }
    return runs;
}

std::vector<Genome> mixed_founders(int each) {
    std::vector<Genome> founders;
    for (const auto& genome : { make_farmer(), make_conservative(), make_aggressive(), make_sleeper() }) {
        founders.insert(founders.end(), each, genome);
    }
    return founders;
}

void experiment_1() {
    std::cout << "== 1. Control: 10 farmers, no mutations ==\n";
    print_results({ { "control", run(make_config(0), NormalEnvironment, copies(make_farmer(), 10)) } });
}

void experiment_2() {
    std::cout << "== 2. Mutations 5000 ppm, " << Seeds << " seeds (compare with the control above) ==\n";
    print_results(run_seeds(5000, NormalEnvironment));
}

void experiment_3() {
    std::cout << "== 3a. Scarce resources, 10 farmers, mutations 5000 ppm, " << Seeds << " seeds ==\n";
    print_results(run_seeds(5000, ScarceEnvironment));

    std::cout << "== 3b. Scarce resources, 5 of each strategy, no mutations ==\n";
    print_results({ { "scarce", run(make_config(0), ScarceEnvironment, mixed_founders(5)) } });
}

void experiment_4() {
    std::cout << "== 4. Strategy competition, no mutations ==\n";

    auto reversed = mixed_founders(5);
    std::reverse(reversed.begin(), reversed.end());

    print_results({
        { "5 each", run(make_config(0), NormalEnvironment, mixed_founders(5)) },
        { "5 each rev", run(make_config(0), NormalEnvironment, reversed) },
        { "1 each", run(make_config(0), NormalEnvironment, mixed_founders(1)) },
    });
}

// Light farmers that start in a world rich in chemical energy can only survive by mutating HARVEST.
void experiment_5() {
    std::cout << "== 5a. Adaptation: 10 light farmers, mutations 5000 ppm, " << Seeds << " seeds, light-rich world ==\n";
    print_results(run_seeds(5000, LightWorld));

    std::cout << "== 5b. Adaptation: the same, chemical-rich world ==\n";
    print_results(run_seeds(5000, ChemicalWorld));

    std::cout << "== 5c. Specialists in both worlds, no mutations ==\n";
    print_results({
        { "light/L-world", run(make_config(0), LightWorld, copies(make_farmer(), 10)) },
        { "light/C-world", run(make_config(0), ChemicalWorld, copies(make_farmer(), 10)) },
        { "chem/L-world", run(make_config(0), LightWorld, copies(make_chemical_farmer(), 10)) },
        { "chem/C-world", run(make_config(0), ChemicalWorld, copies(make_chemical_farmer(), 10)) },
    });
}

// Light regeneration changes over time: abundance, scarcity, abundance.
void experiment_6() {
    std::cout << "== 6. Changing light: regeneration 100 / 30 / 150 for 1000 ticks each, 10 farmers ==\n";

    Simulation simulation(make_config(0), Environment{ 2000, 10000, 100, 10 });
    simulation.set_schedule(ResourceType::Light, EnvironmentScheduler({
        { 0, 100, 10 }, { 1001, 30, 10 }, { 2001, 150, 10 } }));
    for (const auto& genome : copies(make_farmer(), 10)) {
        simulation.add_organism(genome);
    }

    std::cout << std::setw(8) << "tick" << std::setw(12) << "population" << std::setw(14) << "light_energy\n";
    for (int tick = 1; tick <= 3000; ++tick) {
        simulation.tick();
        if (tick % 500 == 0) {
            std::cout << std::setw(8) << tick << std::setw(12) << simulation.organisms().size()
                      << std::setw(14) << simulation.environment().available_energy() << '\n';
        }
    }
    std::cout << '\n';
}

} // namespace

int main() {
    experiment_1();
    experiment_2();
    experiment_3();
    experiment_4();
    experiment_5();
    experiment_6();
}
