#pragma once

#include "genetics/genome.hpp"
#include "vm/instruction.hpp"

#include <cstddef>
#include <vector>

// One difference between a parent genome and its child.
struct GenomeChange {
    enum class Kind {
        Changed,    // the instruction at `index` differs: `before` became `after`
        Inserted,   // the child has an extra instruction `after` at `index`
        Deleted     // the child lacks the parent's instruction `before`, which was at `index` in the child's numbering
    };

    std::size_t index{};      // instruction index, not byte offset, in the child genome
    Instruction before;       // not used for an insertion
    Instruction after;        // not used for a deletion
    Kind kind{ Kind::Changed };
};

// Lists the differences between two genomes of any length, in the order of the child.
// The genomes are aligned by the fewest edits, so one inserted instruction is reported as one insertion
// and not as a change of everything after it. Jump targets that were updated by an insertion or deletion
// are reported as changes of their instructions.
std::vector<GenomeChange> diff_genomes(const Genome& before, const Genome& after);
