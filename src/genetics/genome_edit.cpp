#include "genetics/genome_edit.hpp"

#include <iterator>
#include <stdexcept>

namespace {

// The byte (1 = a, 2 = b, 3 = c) of the instruction that holds a jump target, or 0 if it has none.
std::size_t address_byte(Opcode opcode) {
    switch (opcode) {
    case Opcode::Jmp: return 1;
    case Opcode::Jz:  return 2;
    case Opcode::Jlt: return 3;
    default:          return 0;
    }
}

// Applies `remap` to every jump target that points inside of a genome that had `old_count` instructions.
template <typename Remap>
void remap_jump_targets(Genome& genome, std::size_t old_count, Remap remap) {
    for (std::size_t i = 0; i < genome.instruction_count(); ++i) {
        auto* bytes = &genome.instructions[i * Genome::InstructionSize];
        const auto offset = address_byte(static_cast<Opcode>(bytes[0]));

        if (offset != 0 && bytes[offset] < old_count) {
            bytes[offset] = static_cast<std::uint8_t>(remap(bytes[offset]));
        }
    }
}

} // namespace

void insert_instruction(Genome& genome, std::size_t index, const Instruction& instruction) {
    const auto count = genome.instruction_count();
    if (index > count || count >= Genome::MaxInstructions) {
        throw std::invalid_argument("Cannot insert an instruction here");
    }

    // The jump targets are updated first, while the new instruction does not exist yet:
    // its own target already uses the new numbering and must stay as it is.
    remap_jump_targets(genome, count, [&](std::size_t target) {
        return target >= index ? target + 1 : target;
    });

    const auto position = genome.instructions.begin() + static_cast<std::ptrdiff_t>(index * Genome::InstructionSize);
    const std::uint8_t bytes[Genome::InstructionSize] = {
        static_cast<std::uint8_t>(instruction.opcode), instruction.a, instruction.b, instruction.c
    };
    genome.instructions.insert(position, std::begin(bytes), std::end(bytes));
}

void delete_instruction(Genome& genome, std::size_t index) {
    const auto old_count = genome.instruction_count();
    if (index >= old_count || old_count == 1) {
        throw std::invalid_argument("Cannot delete this instruction");
    }

    const auto position = genome.instructions.begin() + static_cast<std::ptrdiff_t>(index * Genome::InstructionSize);
    genome.instructions.erase(position, position + Genome::InstructionSize);

    const auto last = old_count - 2;   // the index of the new last instruction
    remap_jump_targets(genome, old_count, [&](std::size_t target) {
        if (target > index) {
            return target - 1;
        }
        // A target at the deleted instruction now means the next one, which moved into its place.
        return target > last ? last : target;
    });
}
