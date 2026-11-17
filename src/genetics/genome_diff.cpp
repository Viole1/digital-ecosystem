#include "genetics/genome_diff.hpp"

#include <stdexcept>

std::vector<GenomeChange> diff_genomes(const Genome& before, const Genome& after) {
    if (before.instructions.size() != after.instructions.size()) {
        throw std::invalid_argument("Genomes must have the same length");
    }

    std::vector<GenomeChange> changes;
    for (std::size_t i = 0; i < before.instruction_count(); ++i) {
        const auto old_instruction = decode_instruction(before, i);
        const auto new_instruction = decode_instruction(after, i);

        if (old_instruction != new_instruction) {
            changes.push_back({ i, old_instruction, new_instruction });
        }
    }
    return changes;
}
