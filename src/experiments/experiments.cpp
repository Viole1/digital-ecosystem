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
struct Pools {
    Environment light;
    Environment chemical{ 0, 1, 0, 0 };
};

const Pools NormalEnvironment{ Environment{ 2000, 10000, 20, 10 } };
const Pools ScarceEnvironment{ Environment{ 500, 10000, 5, 3 } };

// The same total energy supply, but the sources are swapped.
const Pools LightWorld{ Environment{ 2000, 10000, 100, 10 }, Environment{ 2000, 10000, 20, 10 } };
const Pools ChemicalWorld{ Environment{ 2000, 10000, 20, 10 }, Environment{ 2000, 10000, 100, 10 } };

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

RunResult run(const SimulationConfig& config, const Pools& world, const std::vector<Genome>& founders) {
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
            s.average_lifespan, s.average_offspring_per_organism,
            double(s.totals.energy_stolen), double(s.totals.kills) } });

        std::vector<double> genetic_values = {
            double(s.distinct_genomes), dominant_share, s.shannon_diversity,
            double(s.max_generation), double(s.totals.vm_errors), mutated_share };
        for (const auto count : r.survivors) {
            genetic_values.push_back(static_cast<double>(count));
        }
        genetics.push_back({ label, genetic_values });
    }

    print_table({ "pop", "peak", "limit_tick", "extinct_at", "late_min", "late_max", "max_drop",
                  "light_harv", "chem_harv", "lifespan", "offspring", "stolen", "kills" }, dynamics);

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

std::vector<Labeled> run_seeds(std::uint32_t mutation_ppm, const Pools& world) {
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
                      << std::setw(14) << simulation.world().cell(ResourceType::Light, {}).available_energy() << '\n';
        }
    }
    std::cout << '\n';
}

// ---- Spatial experiments: a grid where every cell has its own energy ----

constexpr std::uint16_t GridWidth = 16;
constexpr std::uint16_t GridHeight = 8;

// Light regeneration falls from 30 per tick in the west column to 0 in the east column.
World gradient_world() {
    World world(GridWidth, GridHeight, Environment{ 0, 200, 0, 10 }, Environment{ 0, 1, 0, 0 });
    for (std::uint16_t y = 0; y < GridHeight; ++y) {
        for (std::uint16_t x = 0; x < GridWidth; ++x) {
            world.cell(ResourceType::Light, { x, y }) = Environment{ 0, 200, 2u * (GridWidth - 1 - x), 10 };
        }
    }
    return world;
}

// Light in the west half, chemical energy in the east half, 20 per tick each.
World niche_world() {
    World world(GridWidth, GridHeight, Environment{ 0, 200, 0, 10 }, Environment{ 0, 200, 0, 10 });
    for (std::uint16_t y = 0; y < GridHeight; ++y) {
        for (std::uint16_t x = 0; x < GridWidth; ++x) {
            const auto resource = x < GridWidth / 2 ? ResourceType::Light : ResourceType::Chemical;
            world.cell(resource, { x, y }) = Environment{ 0, 200, 20, 10 };
        }
    }
    return world;
}

struct Placed {
    Genome genome;
    Position position;
};

// One organism in every column of the given row, the genome chosen by the column.
template <typename Choose>
std::vector<Placed> column_founders(std::uint16_t y, Choose choose) {
    std::vector<Placed> founders;
    for (std::uint16_t x = 0; x < GridWidth; ++x) {
        founders.push_back({ choose(x), { x, y } });
    }
    return founders;
}

// Runs the world and returns the organisms that are alive at the end.
std::vector<Organism> run_grid(const SimulationConfig& config, const World& world, const std::vector<Placed>& founders) {
    Simulation simulation(config, world);
    for (const auto& founder : founders) {
        simulation.add_organism(founder.genome, founder.position);
    }
    for (int tick = 1; tick <= Ticks; ++tick) {
        simulation.tick();
    }
    return simulation.organisms();
}

bool can_move(const Genome& genome) {
    for (std::size_t i = 0; i < genome.instruction_count(); ++i) {
        if (decode_instruction(genome, i).opcode == Opcode::Move) {
            return true;
        }
    }
    return false;
}

// Counts the organisms in three vertical bands (west, middle, east). Only the organisms with
// the given strategy_index() are counted; StrategyCount means mutants, AnyStrategy means all.
constexpr std::size_t AnyStrategy = StrategyCount + 1;

Row band_row(const std::string& label, const std::vector<Organism>& organisms, std::size_t strategy = AnyStrategy) {
    Row row{ label, std::vector<double>(5) };   // population, west, middle, east, organisms that can move

    for (const auto& organism : organisms) {
        if (strategy != AnyStrategy && strategy_index(organism.genome) != strategy) {
            continue;
        }
        ++row.values[0];
        ++row.values[1 + organism.position.x * 3 / GridWidth];
        row.values[4] += can_move(organism.genome);
    }
    return row;
}

void print_bands(const std::vector<Row>& rows) {
    print_table({ "pop", "west", "middle", "east", "can_move" }, rows);
}

void experiment_7() {
    std::cout << "== 7. Light gradient: " << GridWidth << "x" << GridHeight
              << " cells, light regeneration 30 in the west to 0 in the east, no mutations ==\n";

    const auto farmers = column_founders(4, [](auto) { return make_farmer(); });
    const auto climbers = column_founders(4, [](auto) { return make_climber(); });
    const auto mixed = column_founders(4, [](std::uint16_t x) { return x % 2 == 0 ? make_farmer() : make_climber(); });

    const World world = gradient_world();
    const auto mixed_result = run_grid(make_config(0), world, mixed);
    print_bands({
        band_row("farmers", run_grid(make_config(0), world, farmers)),
        band_row("climbers", run_grid(make_config(0), world, climbers)),
        band_row("mixed: farmer", mixed_result, 0),
        band_row("mixed: climber", mixed_result, 5),
    });
}

void experiment_8() {
    std::cout << "== 8. Two niches: light in the west half, chemical energy in the east half, no mutations ==\n";

    std::vector<Placed> founders = column_founders(3, [](auto) { return make_farmer(); });
    for (auto& placed : column_founders(4, [](auto) { return make_chemical_farmer(); })) {
        founders.push_back(std::move(placed));
    }

    const auto result = run_grid(make_config(0), niche_world(), founders);
    print_bands({ band_row("farmer", result, 0), band_row("chem_farmer", result, 4) });
}

// ---- Random energy drops: scarce food that appears in random cells ----

constexpr std::uint32_t DropsPerTick = 4;
constexpr std::uint32_t DropAmount = 100;

// The map starts full, then nothing regenerates: the only new light is what drops from the sky.
World drop_world() {
    return World(GridWidth, GridHeight, Environment{ 200, 200, 0, 20 }, Environment{ 0, 1, 0, 0 });
}

SimulationConfig drop_config(std::uint32_t mutation_ppm, std::uint64_t seed) {
    auto config = make_config(mutation_ppm, seed);
    config.drops[static_cast<std::size_t>(ResourceType::Light)] = { DropsPerTick, DropAmount };
    return config;
}

// Adds `count` organisms with the genome, spread over the map in a fixed pattern.
void spread(std::vector<Placed>& founders, const Genome& genome, int count) {
    for (int i = 0; i < count; ++i) {
        const auto n = static_cast<int>(founders.size());
        founders.push_back({ genome, { static_cast<std::uint16_t>(n * 7 % GridWidth),
                                       static_cast<std::uint16_t>(n * 3 % GridHeight) } });
    }
}

// Survivors per strategy; the last strategy column counts mutants.
Row strategy_row(const std::string& label, const std::vector<Organism>& organisms) {
    Row row{ label, std::vector<double>(StrategyCount + 3) };   // population, strategies, mutants, can_move

    for (const auto& organism : organisms) {
        ++row.values[0];
        ++row.values[1 + strategy_index(organism.genome)];
        row.values[StrategyCount + 2] += can_move(organism.genome);
    }
    return row;
}

void print_strategies(const std::vector<Row>& rows) {
    std::vector<std::string> headers = { "pop" };
    for (std::size_t i = 0; i <= StrategyCount; ++i) {
        headers.push_back(strategy_name(i));
    }
    headers.push_back("can_move");
    print_table(headers, rows);
}

std::vector<Row> run_drop_seeds(const std::vector<Placed>& founders, std::uint32_t mutation_ppm) {
    std::vector<Row> rows;
    for (int seed = 1; seed <= Seeds; ++seed) {
        rows.push_back(strategy_row("seed " + std::to_string(seed),
                                    run_grid(drop_config(mutation_ppm, seed), drop_world(), founders)));
    }
    return rows;
}

void experiment_10() {
    std::cout << "== 10. Random drops: " << DropsPerTick << " drop of " << DropAmount << " light per tick on a "
              << GridWidth << "x" << GridHeight << " map; 4 each of farmer, wanderer, forager, climber ==\n";

    std::vector<Placed> founders;
    spread(founders, make_farmer(), 4);
    spread(founders, make_wanderer(), 4);
    spread(founders, make_forager(), 4);
    spread(founders, make_climber(), 4);
    print_strategies(run_drop_seeds(founders, 0));
}

void experiment_11() {
    std::cout << "== 11. Hunters and parasites in the same world: 8 foragers, 4 hunters, 4 parasites ==\n";

    std::vector<Placed> founders;
    spread(founders, make_forager(), 8);
    spread(founders, make_hunter(), 4);
    spread(founders, make_parasite(), 4);
    print_strategies(run_drop_seeds(founders, 0));

    // How the populations change over time in the first run.
    Simulation simulation(drop_config(0, 1), drop_world());
    for (const auto& founder : founders) {
        simulation.add_organism(founder.genome, founder.position);
    }

    std::cout << "timeline of seed 1\n" << std::setw(8) << "tick" << std::setw(10) << "forager" << std::setw(10)
              << "hunter" << std::setw(10) << "parasite" << std::setw(12) << "stolen" << std::setw(8) << "kills\n";
    for (int tick = 1; tick <= Ticks; ++tick) {
        simulation.tick();
        if (tick == 20 || tick == 100 || tick == 300 || tick == 1000 || tick == 3000 || tick == Ticks) {
            std::array<int, StrategyCount + 1> counts{};
            for (const auto& organism : simulation.organisms()) {
                ++counts[strategy_index(organism.genome)];
            }
            std::cout << std::setw(8) << tick << std::setw(10) << counts[7] << std::setw(10) << counts[8]
                      << std::setw(10) << counts[9] << std::setw(12) << simulation.statistics().energy_stolen
                      << std::setw(8) << simulation.statistics().kills << '\n';
        }
    }
    std::cout << '\n';
}

void experiment_12() {
    const auto sessile = column_founders(4, [](auto) { return make_sessile(); });
    const auto farmers = column_founders(4, [](auto) { return make_farmer(); });

    const auto run_seeds_in_gradient = [](const std::vector<Placed>& founders, std::uint32_t ppm) {
        std::vector<Row> rows;
        for (int seed = 1; seed <= Seeds; ++seed) {
            rows.push_back(strategy_row("seed " + std::to_string(seed),
                                        run_grid(make_config(ppm, seed), gradient_world(), founders)));
        }
        return rows;
    };

    std::cout << "== 12a. Light gradient, 16 sessile foragers (a NOP where the forager moves), no mutations ==\n";
    print_strategies(run_seeds_in_gradient(sessile, 0));

    std::cout << "== 12b. The same with 2000 ppm: does a mutation of the NOP give them legs? ==\n";
    print_strategies(run_seeds_in_gradient(sessile, 2000));

    std::cout << "== 12c. The same with 20000 ppm ==\n";
    print_strategies(run_seeds_in_gradient(sessile, 20000));

    std::cout << "== 12d. 16 farmers (no spare instruction), 20000 ppm ==\n";
    print_strategies(run_seeds_in_gradient(farmers, 20000));
}

void experiment_9() {
    std::cout << "== 9. Light gradient with mutations 5000 ppm, farmers only, " << Seeds << " seeds ==\n";

    const auto farmers = column_founders(4, [](auto) { return make_farmer(); });
    std::vector<Row> rows;
    for (int seed = 1; seed <= Seeds; ++seed) {
        rows.push_back(band_row("seed " + std::to_string(seed),
                                run_grid(make_config(5000, seed), gradient_world(), farmers)));
    }
    print_bands(rows);
}

// Survivors' genome lengths, with and without structural mutations.
void experiment_13() {
    std::vector<Placed> founders;
    spread(founders, make_forager(), 16);

    for (const std::uint32_t structural_ppm : { 0u, 20000u }) {
        std::cout << "== 13. Genome length, 16 foragers in the drop world, 5000 ppm point mutations, "
                  << structural_ppm << " ppm insertions and as many deletions per birth ==\n";

        std::vector<Row> rows;
        for (int seed = 1; seed <= Seeds; ++seed) {
            auto config = drop_config(5000, seed);
            config.mutation.insertion_ppm = structural_ppm;
            config.mutation.deletion_ppm = structural_ppm;

            Row row{ "seed " + std::to_string(seed), std::vector<double>(4) };   // pop, mean, min, max length
            row.values[2] = Genome::MaxInstructions;
            const auto organisms = run_grid(config, drop_world(), founders);

            for (const auto& organism : organisms) {
                const auto length = static_cast<double>(organism.genome.instruction_count());
                row.values[1] += length / organisms.size();
                row.values[2] = std::min(row.values[2], length);
                row.values[3] = std::max(row.values[3], length);
            }
            row.values[0] = static_cast<double>(organisms.size());
            if (organisms.empty()) {
                row.values[2] = 0;
            }
            rows.push_back(row);
        }
        print_table({ "pop", "mean_len", "min_len", "max_len" }, rows);
    }
}

} // namespace

int main() {
    experiment_1();
    experiment_2();
    experiment_3();
    experiment_4();
    experiment_5();
    experiment_6();
    experiment_7();
    experiment_8();
    experiment_9();
    experiment_10();
    experiment_11();
    experiment_12();
    experiment_13();
}
