#pragma once

#include "genetics/genome.hpp"
#include "vm/instruction.hpp"

#include <cstddef>
#include <vector>

// One instruction that differs between a parent genome and its child.
struct GenomeChange {
    std::size_t index{};      // instruction index, not byte offset
    Instruction before;
    Instruction after;
};

// Lists the instructions that differ. Both genomes must have the same length
// (mutations never change it); otherwise std::invalid_argument is thrown.
std::vector<GenomeChange> diff_genomes(const Genome& before, const Genome& after);
