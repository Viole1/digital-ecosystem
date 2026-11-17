#include "analytics/evolution_analytics.hpp"
#include "analytics/lineage_tracker.hpp"
#include "experiments/strategies.hpp"
#include "simulation/simulation.hpp"

#include <fstream>
#include <iostream>

int main() {
    Environment environment{
        2000,
        10000,
        20,
        10
    };

    SimulationConfig config;
    config.mutation.probability_ppm = 5000;
    config.mutation.mode = MutationMode::ValidOperands;

    Simulation simulation(config, environment);

    // Every birth and death is recorded, so the family tree can be written out at the end.
    LineageTracker lineage;
    simulation.add_observer(lineage);
    simulation.add_organism(make_farmer());

    // One CSV row per tick, ready to be opened in a spreadsheet.
    std::ofstream csv("evolution.csv");
    write_csv_header(csv);

    for (int i = 0; i < 500; ++i) {
        simulation.tick();

        const auto snapshot = take_snapshot(simulation);
        write_csv_row(csv, snapshot);

        if (snapshot.tick % 50 == 0) {
            std::cout
                << "Tick: " << snapshot.tick
                << " | Population: " << snapshot.population
                << " | Max generation: " << snapshot.max_generation
                << " | Distinct genomes: " << snapshot.distinct_genomes
                << " | Mutated births: " << snapshot.totals.mutated_births
                << "/" << snapshot.totals.births
                << " | VM errors: " << snapshot.totals.vm_errors
                << '\n';
        }
    }

    std::ofstream lineage_csv("lineage.csv");
    write_lineage_csv_header(lineage_csv);
    for (const auto& record : lineage.records()) {
        write_lineage_csv_row(lineage_csv, record);
    }

    std::cout << "Statistics saved to evolution.csv, family tree saved to lineage.csv\n";
    return 0;
}
