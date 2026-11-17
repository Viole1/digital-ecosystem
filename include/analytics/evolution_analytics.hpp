#pragma once

#include "simulation/simulation.hpp"
#include "simulation/statistics.hpp"

#include <cstddef>
#include <cstdint>
#include <ostream>

// The state of the population at one moment, plus the counters accumulated so far.
struct PopulationSnapshot {
    std::uint64_t tick{};
    std::size_t population{};
    std::uint64_t light_energy{};       // summed over all cells
    std::uint64_t chemical_energy{};
    double average_energy{};
    std::uint32_t max_generation{};
    std::size_t distinct_genomes{};
    // How many organisms share the most common genome. Equal to the population when one genome took over.
    std::size_t dominant_genome_count{};
    // Shannon index H = -sum(p_i * ln p_i) over genome shares. 0 for a single genome, ln(k) for k equal shares.
    double shannon_diversity{};
    // Averages over organisms that have already died; living organisms are not included.
    double average_lifespan{};
    double average_offspring_per_organism{};
    SimulationStatistics totals{};
};

PopulationSnapshot take_snapshot(const Simulation& simulation);

void write_csv_header(std::ostream& out);
void write_csv_row(std::ostream& out, const PopulationSnapshot& snapshot);
