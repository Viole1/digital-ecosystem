#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct Genome {
	// Every instruction is encoded as 4 bytes: opcode, a, b, c.
	static constexpr std::size_t InstructionSize = 4;
	static constexpr std::size_t MaxInstructions = 64;

	// The name means "bytes", not "number of instructions".
	std::vector<std::uint8_t> instructions;

	[[nodiscard]]
	std::size_t instruction_count() const noexcept {
		return instructions.size() / InstructionSize;
	}

	[[nodiscard]]
	bool is_valid() const noexcept {
		return !instructions.empty()
			&& instructions.size() % InstructionSize == 0
			&& instruction_count() <= MaxInstructions;
	}
};