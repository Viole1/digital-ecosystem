#pragma once

#include "genetics/genome.hpp"
#include "genetics/random_generator.hpp"

#include <cstdint>

enum class MutationMode {
    // Any byte may become any other byte. Simple, but most mutants are broken programs.
    ByteReplacement,

    // Works on instructions: an opcode becomes another valid opcode and an operand
    // gets a value from the range its instruction accepts (a register number, an address, ...).
    ValidOperands
};

struct MutationConfig {
    static constexpr std::uint32_t MaxProbabilityPpm = 1'000'000;

    // Chance that a single byte is mutated, in parts per million (1000 = 0.1%).
    std::uint32_t probability_ppm{ 1000 };

    MutationMode mode{ MutationMode::ByteReplacement };

    // Structural mutations, in parts per million per birth (not per byte). An insertion puts a random
    // valid instruction at a random position, a deletion removes a random instruction. Jump targets are
    // updated so that programs keep working (see genome_edit.hpp). The length stays between 1 and
    // Genome::MaxInstructions: an insertion into a full genome and a deletion from a one-instruction genome
    // do nothing. Both are off by default, and when they are off they do not use random numbers.
    std::uint32_t insertion_ppm{ 0 };
    std::uint32_t deletion_ppm{ 0 };
};

class GenomeMutator {
public:
    // Throws std::invalid_argument if a probability is above 1 000 000 ppm.
    explicit GenomeMutator(MutationConfig config = {});

    // Returns a mutated copy. The parent is not changed. The length stays the same unless a
    // structural mutation happens (insertion_ppm, deletion_ppm).
    [[nodiscard]]
    Genome mutate(const Genome& parent, RandomGenerator& random) const;

private:
    MutationConfig config_;

    bool should_mutate(RandomGenerator& random) const;
    Genome mutate_bytes(const Genome& parent, RandomGenerator& random) const;
    Genome mutate_instructions(const Genome& parent, RandomGenerator& random) const;
    void mutate_structure(Genome& genome, RandomGenerator& random) const;
};
