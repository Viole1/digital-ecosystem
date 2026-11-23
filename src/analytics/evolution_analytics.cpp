#include "analytics/evolution_analytics.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

PopulationSnapshot take_snapshot(const Simulation& simulation) {
    PopulationSnapshot snapshot;
    snapshot.tick = simulation.current_tick();
    snapshot.population = simulation.organisms().size();
    snapshot.light_energy = simulation.world().total_energy(ResourceType::Light);
    snapshot.chemical_energy = simulation.world().total_energy(ResourceType::Chemical);
    snapshot.totals = simulation.statistics();

    // How many organisms carry each distinct genome.
    std::map<std::vector<std::uint8_t>, std::size_t> genome_counts;
    std::uint64_t total_energy = 0;

    for (const auto& organism : simulation.organisms()) {
        total_energy += organism.energy;
        snapshot.max_generation = std::max(snapshot.max_generation, organism.generation);
        ++genome_counts[organism.genome.instructions];
    }

    if (snapshot.population > 0) {
        snapshot.average_energy = static_cast<double>(total_energy) / snapshot.population;
    }

    snapshot.distinct_genomes = genome_counts.size();
    for (const auto& [genome, count] : genome_counts) {
        snapshot.dominant_genome_count = std::max(snapshot.dominant_genome_count, count);

        const double share = static_cast<double>(count) / snapshot.population;
        snapshot.shannon_diversity -= share * std::log(share);
    }

    const auto deaths = snapshot.totals.deaths_by_no_energy + snapshot.totals.deaths_by_age + snapshot.totals.deaths_by_thirst;
    if (deaths > 0) {
        snapshot.average_lifespan = static_cast<double>(snapshot.totals.dead_lifespan_sum) / deaths;
        snapshot.average_offspring_per_organism =
            static_cast<double>(snapshot.totals.dead_offspring_sum) / deaths;
    }

    return snapshot;
}

void write_csv_header(std::ostream& out) {
    out << "tick,population,light_energy,chemical_energy,average_energy,max_generation,"
           "distinct_genomes,dominant_genome_count,shannon_diversity,"
           "average_lifespan,average_offspring_per_organism,"
           "births,mutated_births,deaths_by_no_energy,deaths_by_age,vm_errors,"
           "light_harvested,chemical_harvested\n";
}

void write_csv_row(std::ostream& out, const PopulationSnapshot& snapshot) {
    out << snapshot.tick << ','
        << snapshot.population << ','
        << snapshot.light_energy << ','
        << snapshot.chemical_energy << ','
        << snapshot.average_energy << ','
        << snapshot.max_generation << ','
        << snapshot.distinct_genomes << ','
        << snapshot.dominant_genome_count << ','
        << snapshot.shannon_diversity << ','
        << snapshot.average_lifespan << ','
        << snapshot.average_offspring_per_organism << ','
        << snapshot.totals.births << ','
        << snapshot.totals.mutated_births << ','
        << snapshot.totals.deaths_by_no_energy << ','
        << snapshot.totals.deaths_by_age << ','
        << snapshot.totals.vm_errors << ','
        << snapshot.totals.energy_harvested[0] << ','
        << snapshot.totals.energy_harvested[1] << '\n';
}
