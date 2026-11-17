#pragma once

#include <cstdint>

namespace EnergyCosts {
	inline constexpr std::uint32_t InstructionExecution = 1;
	inline constexpr std::uint32_t Maintenance = 2;
	inline constexpr std::uint32_t Reproduction = 50;
	inline constexpr std::uint32_t Migration = 5;

	inline constexpr std::uint32_t InitialEnergy = 100;
	inline constexpr std::uint32_t MaximumEnergy = 200;
	inline constexpr std::uint32_t OffspringEnergy = Reproduction;

	static_assert(
		InitialEnergy <= MaximumEnergy,
		"Initial energy exceeds maximum energy"
		);

	static_assert(Maintenance > 0, "Maintenance must cost energy");

	static_assert(
		InstructionExecution > 0,
		"Instruction execution must cost energy"
		);

	static_assert(OffspringEnergy > 0, "Offspring must have energy");

	static_assert(
		Reproduction >= OffspringEnergy,
		"Reproduction cannot create energy"
		);

	static_assert(
		OffspringEnergy <= MaximumEnergy,
		"Offspring energy exceeds maximum energy"
		);
}