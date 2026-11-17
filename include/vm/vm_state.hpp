#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

enum class VMStatus {
	Ready,
	Halted,
	Error
};

enum class VMError {
	None,
	ProgramCounterOutOfRange,
	UnknownOpcode,
	InvalidRegister,
	InvalidSelector,
	InvalidAddress,
	InvalidAmount,
	ArithmeticOverflow
};

struct VMState {
	static constexpr std::size_t RegisterCount = 4;

	// Index of the instruction, not of the byte.
	std::uint32_t instruction_pointer{};

	std::array<std::int32_t, RegisterCount> registers{};

	std::uint32_t sleep_ticks_remaining{};

	VMStatus status{ VMStatus::Ready };
	VMError error{ VMError::None };
};