#include "genetics/genome_mutator.hpp"
#include "core/position.hpp"
#include "core/resource.hpp"
#include "genetics/genome_edit.hpp"
#include "vm/instruction.hpp"
#include "vm/vm_state.hpp"

#include <stdexcept>

namespace {

constexpr std::uint32_t OpcodeCount = static_cast<std::uint32_t>(Opcode::Leech) + 1;
constexpr std::uint32_t RegisterCount = VMState::RegisterCount;
constexpr std::uint32_t SenseTargetCount = static_cast<std::uint32_t>(SenseTarget::WaterLevel) + 1;
constexpr std::uint32_t AnyByte = 256;

// How many values the operand accepts: 0..range-1. The operand index is 0 for a, 1 for b, 2 for c.
std::uint32_t operand_range(Opcode opcode, int operand, std::uint32_t instruction_count) {
    switch (opcode) {
    case Opcode::Load:
        return operand == 0 ? RegisterCount : AnyByte;   // a = register, b/c = constant
    case Opcode::Add:
    case Opcode::Sub:
        return RegisterCount;                            // a, b, c = registers
    case Opcode::Jmp:
        return operand == 0 ? instruction_count : AnyByte;
    case Opcode::Jz:
        if (operand == 0) return RegisterCount;
        return operand == 1 ? instruction_count : AnyByte;
    case Opcode::Jlt:
        return operand == 2 ? instruction_count : RegisterCount;
    case Opcode::Sense:
        if (operand == 0) return RegisterCount;
        return operand == 1 ? SenseTargetCount : SenseLookCount;
    case Opcode::Harvest:
        if (operand == 0) return RegisterCount;          // a = register
        return operand == 1 ? ResourceCount : AnyByte;   // b = resource
    case Opcode::Move:
        return operand == 0 ? MoveModeCount : AnyByte;   // a = move mode
    default:                                             // NOP, REPLICATE, SLEEP (any count), HALT, ATTACK, LEECH
        return AnyByte;
    }
}

std::uint8_t other_opcode(std::uint8_t current, RandomGenerator& random) {
    if (current >= OpcodeCount) {
        return static_cast<std::uint8_t>(random.next_below(OpcodeCount));
    }

    const auto value = random.next_below(OpcodeCount - 1);
    return static_cast<std::uint8_t>(value >= current ? value + 1 : value);
}

// A random valid instruction for a genome of `instruction_count` instructions.
// Draws the opcode first and then the operands, in the order a, b, c.
Instruction random_instruction(std::uint32_t instruction_count, RandomGenerator& random) {
    Instruction instruction;
    instruction.opcode = static_cast<Opcode>(random.next_below(OpcodeCount));
    instruction.a = static_cast<std::uint8_t>(random.next_below(operand_range(instruction.opcode, 0, instruction_count)));
    instruction.b = static_cast<std::uint8_t>(random.next_below(operand_range(instruction.opcode, 1, instruction_count)));
    instruction.c = static_cast<std::uint8_t>(random.next_below(operand_range(instruction.opcode, 2, instruction_count)));
    return instruction;
}

} // namespace

GenomeMutator::GenomeMutator(MutationConfig config)
    : config_(config)
{
    if (config_.probability_ppm > MutationConfig::MaxProbabilityPpm
        || config_.insertion_ppm > MutationConfig::MaxProbabilityPpm
        || config_.deletion_ppm > MutationConfig::MaxProbabilityPpm) {
        throw std::invalid_argument(
            "Mutation probability cannot exceed 1000000 ppm"
        );
    }
}

Genome GenomeMutator::mutate(const Genome& parent, RandomGenerator& random) const {
    Genome child = config_.mode == MutationMode::ValidOperands
        ? mutate_instructions(parent, random)
        : mutate_bytes(parent, random);

    mutate_structure(child, random);
    return child;
}

void GenomeMutator::mutate_structure(Genome& genome, RandomGenerator& random) const {
    if (config_.insertion_ppm > 0
        && random.next_below(MutationConfig::MaxProbabilityPpm) < config_.insertion_ppm
        && genome.instruction_count() < Genome::MaxInstructions) {
        const auto count = static_cast<std::uint32_t>(genome.instruction_count());
        const auto index = random.next_below(count + 1);
        insert_instruction(genome, index, random_instruction(count + 1, random));
    }

    if (config_.deletion_ppm > 0
        && random.next_below(MutationConfig::MaxProbabilityPpm) < config_.deletion_ppm
        && genome.instruction_count() > 1) {
        delete_instruction(genome, random.next_below(static_cast<std::uint32_t>(genome.instruction_count())));
    }
}

// One draw per byte, so the sequence of random numbers does not depend on earlier results.
bool GenomeMutator::should_mutate(RandomGenerator& random) const {
    return random.next_below(MutationConfig::MaxProbabilityPpm) < config_.probability_ppm;
}

Genome GenomeMutator::mutate_bytes(const Genome& parent, RandomGenerator& random) const {
    Genome child = parent;

    for (auto& byte : child.instructions) {
        if (!should_mutate(random)) {
            continue;
        }

        // Pick one of the other 255 values: skip the current value.
        const auto replacement = static_cast<std::uint8_t>(random.next_below(255));
        byte = static_cast<std::uint8_t>(replacement >= byte ? replacement + 1 : replacement);
    }

    return child;
}

Genome GenomeMutator::mutate_instructions(const Genome& parent, RandomGenerator& random) const {
    Genome child = parent;
    const auto instruction_count = static_cast<std::uint32_t>(child.instruction_count());

    for (std::size_t i = 0; i < instruction_count; ++i) {
        std::uint8_t* bytes = &child.instructions[i * Genome::InstructionSize];

        const bool opcode_changed = should_mutate(random);
        if (opcode_changed) {
            bytes[0] = other_opcode(bytes[0], random);
        }

        const auto opcode = static_cast<Opcode>(bytes[0]);

        for (int operand = 0; operand < 3; ++operand) {
            std::uint8_t& value = bytes[1 + operand];
            const auto range = operand_range(opcode, operand, instruction_count);

            if (should_mutate(random)) {
                value = static_cast<std::uint8_t>(random.next_below(range));
            } else if (opcode_changed) {
                // The operands were meant for the old opcode: bring them into the new range.
                value = static_cast<std::uint8_t>(value % range);
            }
        }
    }

    return child;
}
