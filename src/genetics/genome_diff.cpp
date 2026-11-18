#include "genetics/genome_diff.hpp"

#include <algorithm>

std::vector<GenomeChange> diff_genomes(const Genome& before, const Genome& after) {
    const auto rows = before.instruction_count();
    const auto columns = after.instruction_count();

    // cost[i][j]: the fewest edits that turn the first i instructions of `before` into the first j of `after`.
    std::vector<std::vector<std::size_t>> cost(rows + 1, std::vector<std::size_t>(columns + 1));
    for (std::size_t i = 0; i <= rows; ++i) {
        cost[i][0] = i;
    }
    for (std::size_t j = 0; j <= columns; ++j) {
        cost[0][j] = j;
    }
    for (std::size_t i = 1; i <= rows; ++i) {
        for (std::size_t j = 1; j <= columns; ++j) {
            const auto same = decode_instruction(before, i - 1) == decode_instruction(after, j - 1);
            cost[i][j] = std::min({
                cost[i - 1][j - 1] + (same ? 0 : 1),
                cost[i - 1][j] + 1,
                cost[i][j - 1] + 1
            });
        }
    }

    // Walk back from the end. A pair of instructions (equal or changed) is preferred to an insertion
    // or a deletion. The changes are collected from the back and reversed at the end.
    std::vector<GenomeChange> changes;
    std::size_t i = rows;
    std::size_t j = columns;

    while (i > 0 || j > 0) {
        if (i > 0 && j > 0) {
            const auto old_instruction = decode_instruction(before, i - 1);
            const auto new_instruction = decode_instruction(after, j - 1);
            const bool same = old_instruction == new_instruction;

            if (cost[i][j] == cost[i - 1][j - 1] + (same ? 0 : 1)) {
                if (!same) {
                    changes.push_back({ j - 1, old_instruction, new_instruction, GenomeChange::Kind::Changed });
                }
                --i;
                --j;
                continue;
            }
        }

        if (j > 0 && cost[i][j] == cost[i][j - 1] + 1) {
            changes.push_back({ j - 1, {}, decode_instruction(after, j - 1), GenomeChange::Kind::Inserted });
            --j;
        } else {
            changes.push_back({ j, decode_instruction(before, i - 1), {}, GenomeChange::Kind::Deleted });
            --i;
        }
    }

    std::reverse(changes.begin(), changes.end());
    return changes;
}
