#pragma once

#include "analytics/lineage_tracker.hpp"
#include "core/organism.hpp"

#include <cstddef>
#include <string>

// Multi-line description of a living organism: its numbers, the disassembled genome
// (the next instruction is marked with '>') and the mutations along its lineage,
// oldest first. Longer genomes and histories are cut; the cut is shown as "... N more/earlier".
std::string inspect_organism(
    const Organism& organism,
    const LineageTracker& lineage,
    std::size_t max_genome_lines = 20,
    std::size_t max_mutation_lines = 6
);
