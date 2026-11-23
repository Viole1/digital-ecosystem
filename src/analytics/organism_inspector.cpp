#include "analytics/organism_inspector.hpp"

#include "core/energy_costs.hpp"
#include "vm/disassembler.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace {

const char* status_name(VMStatus status) {
    switch (status) {
    case VMStatus::Ready:  return "Ready";
    case VMStatus::Halted: return "Halted";
    case VMStatus::Error:  return "Error";
    }
    return "?";
}

std::string index_label(std::size_t index) {
    std::ostringstream label;
    label << std::setw(2) << std::setfill('0') << index;
    return label.str();
}

// One line per change, oldest ancestor first: "01 A -> B", "+03 A" for an insertion, "-03 A" for a deletion.
std::string describe(const GenomeChange& change) {
    const auto label = index_label(change.index);

    switch (change.kind) {
    case GenomeChange::Kind::Inserted:
        return "+" + label + " " + format_instruction(change.after);
    case GenomeChange::Kind::Deleted:
        return "-" + label + " " + format_instruction(change.before);
    case GenomeChange::Kind::Changed:
        break;
    }

    const auto before = format_instruction(change.before);
    const auto after = format_instruction(change.after);

    // The disassembly hides operands that the instruction ignores.
    return label + " " + before + " -> " + after + (before == after ? " (unused operand)" : "");
}

std::vector<std::string> mutation_lines(const std::vector<const LineageRecord*>& ancestry) {
    std::vector<std::string> lines;
    for (const auto* record : ancestry) {
        for (const auto& change : record->changes) {
            lines.push_back("Gen " + std::to_string(record->generation) + ": " + describe(change));
        }
    }
    return lines;
}

} // namespace

std::string inspect_organism(
    const Organism& organism,
    const LineageTracker& lineage,
    std::size_t max_genome_lines,
    std::size_t max_mutation_lines
) {
    std::ostringstream text;

    text << "ORGANISM #" << organism.id << '\n'
         << "Generation: " << organism.generation << '\n'
         << "Parent: " << (organism.parent_id == 0 ? "none" : "#" + std::to_string(organism.parent_id)) << '\n'
         << "Position: (" << organism.position.x << ", " << organism.position.y << ")\n"
         << "Age: " << organism.age << '\n'
         << "Energy: " << organism.energy << " / " << EnergyCosts::MaximumEnergy << '\n'
         << "Hydration: " << organism.hydration << " / " << EnergyCosts::MaximumHydration << '\n'
         << "Offspring: " << organism.offspring << '\n'
         << "VM: " << status_name(organism.state.status) << "\n\n";

    text << "GENOME\n";
    const auto count = organism.genome.instruction_count();
    for (std::size_t i = 0; i < std::min(count, max_genome_lines); ++i) {
        text << (i == organism.state.instruction_pointer ? '>' : ' ')
             << index_label(i) << ' ' << format_instruction(decode_instruction(organism.genome, i)) << '\n';
    }
    if (count > max_genome_lines) {
        text << "... " << count - max_genome_lines << " more\n";
    }

    text << "\nMUTATIONS\n";
    const auto mutations = mutation_lines(lineage.ancestry(organism.id));
    if (mutations.empty()) {
        text << "none in this lineage\n";
    }

    const auto skipped = mutations.size() > max_mutation_lines ? mutations.size() - max_mutation_lines : 0;
    if (skipped > 0) {
        text << "... " << skipped << " earlier\n";
    }
    for (auto i = skipped; i < mutations.size(); ++i) {
        text << mutations[i] << '\n';
    }

    return text.str();
}
