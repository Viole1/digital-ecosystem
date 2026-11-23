#pragma once

#include <cstdint>

namespace EnergyCosts {
	inline constexpr std::uint32_t InstructionExecution = 1;
	inline constexpr std::uint32_t Maintenance = 2;
	inline constexpr std::uint32_t Reproduction = 50;
	inline constexpr std::uint32_t Migration = 1;

	// ATTACK and LEECH take energy from another organism in the same cell. The victim loses `Amount`
	// (less if it has less); the thief receives that energy reduced to `GainPercent`, the rest is lost.
	// An attack may kill the victim, a leech never takes the victim's last energy.
	inline constexpr std::uint32_t AttackAmount = 20;
	inline constexpr std::uint32_t AttackGainPercent = 75;
	inline constexpr std::uint32_t LeechAmount = 5;
	inline constexpr std::uint32_t LeechGainPercent = 100;

	static_assert(
		AttackGainPercent <= 100 && LeechGainPercent <= 100,
		"Stealing cannot create energy"
		);

	inline constexpr std::uint32_t InitialEnergy = 100;
	inline constexpr std::uint32_t MaximumEnergy = 200;
	inline constexpr std::uint32_t OffspringEnergy = Reproduction;

	static_assert(
		InitialEnergy <= MaximumEnergy,
		"Initial energy exceeds maximum energy"
		);

	static_assert(Maintenance > 0, "Maintenance must cost energy");

	// Hydration (only used when SimulationConfig::water is enabled). Every tick an organism loses
	// ThirstPerTick and passively drinks up to PassiveDrink from the water of its cell; it dies at 0.
	// Below HydrationComfort the energy it gains from HARVEST shrinks linearly down to
	// DehydratedEfficiencyPercent. Reproduction needs ReproductionMinHydration; a newborn starts
	// with OffspringHydration (the parent's water is not spent on it).
	inline constexpr std::uint32_t MaximumHydration = 200;
	inline constexpr std::uint32_t ThirstPerTick = 2;
	inline constexpr std::uint32_t PassiveDrink = 4;
	inline constexpr std::uint32_t HydrationComfort = 100;
	inline constexpr std::uint32_t DehydratedEfficiencyPercent = 25;
	inline constexpr std::uint32_t ReproductionMinHydration = 60;
	inline constexpr std::uint32_t OffspringHydration = 100;

	// Organic matter (only used when SimulationConfig::organic is enabled). A dead organism leaves
	// the share of its remaining energy given by death_energy_return_percent plus CorpseEnergy in
	// the organic pool of its cell. Every tick a cell loses OrganicDecayPercent of its organic
	// matter (at least 1); OrganicToChemicalPercent of what decays becomes chemical energy of the
	// same cell, the rest is gone.
	inline constexpr std::uint32_t CorpseEnergy = 10;
	inline constexpr std::uint32_t OrganicDecayPercent = 2;
	inline constexpr std::uint32_t OrganicToChemicalPercent = 50;

	static_assert(MaximumHydration >= HydrationComfort && OffspringHydration <= MaximumHydration
		&& ReproductionMinHydration <= MaximumHydration && DehydratedEfficiencyPercent <= 100
		&& OrganicToChemicalPercent <= 100 && OrganicDecayPercent <= 100,
		"Inconsistent water and organic constants");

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
