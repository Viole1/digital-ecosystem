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
};

class GenomeMutator {
public:
    // Throws std::invalid_argument if the probability is above 1 000 000 ppm.
    explicit GenomeMutator(MutationConfig config = {});

    // Returns a mutated copy. The parent is not changed and the length stays the same.
    [[nodiscard]]
    Genome mutate(const Genome& parent, RandomGenerator& random) const;

private:
    MutationConfig config_;

    bool should_mutate(RandomGenerator& random) const;
    Genome mutate_bytes(const Genome& parent, RandomGenerator& random) const;
    Genome mutate_instructions(const Genome& parent, RandomGenerator& random) const;
};
