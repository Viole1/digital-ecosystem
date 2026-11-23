#pragma once

#include "core/position.hpp"
#include "genetics/genome.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>

enum class Opcode : std::uint8_t {
	Nop = 0x00,
	Load = 0x01,
	Add = 0x02,
	Sub = 0x03,
	Jmp = 0x04,
	Jz = 0x05,
	Jlt = 0x06,
	Sense = 0x07,
	Harvest = 0x08,
	Replicate = 0x09,
	Sleep = 0x0A,
	Halt = 0x0B,
	Move = 0x0C,
	Attack = 0x0D,
	Leech = 0x0E
};

// Values accepted by SENSE as operand b.
enum class SenseTarget : std::uint8_t {
	OwnEnergy = 0,
	Age = 1,
	LightEnergy = 2,
	ChemicalEnergy = 3,
	Crowd = 4,          // number of other organisms in the cell
	Hydration = 5,      // the organism's own hydration
	OrganicEnergy = 6,  // organic matter in the looked-at cell
	WaterLevel = 7      // water in the looked-at cell
};

// SENSE operand c for the energy and crowd targets: where to look.
// 0 is the organism's own cell, 1..4 is the neighbor in Direction (c - 1). Cells beyond the edge read as 0.
inline constexpr std::size_t SenseLookCount = 1 + DirectionCount;

// Values accepted by MOVE as operand a. 0..3 are the compass directions (see Direction),
// the rest let the organism move without knowing the map:
//   Random          a random neighbor;
//   TowardLight     the neighbor with strictly more light than the own cell, none if there is no such one
//   TowardChemical  the same for chemical energy;
//   TowardCrowd     the neighbor with the most other organisms, a random neighbor if all neighbors are empty;
//   TowardOrganic   the neighbor with strictly more organic matter than the own cell;
//   TowardWater     the neighbor with strictly more water than the own cell.
enum class MoveMode : std::uint8_t {
	North = 0,
	East = 1,
	South = 2,
	West = 3,
	Random = 4,
	TowardLight = 5,
	TowardChemical = 6,
	TowardCrowd = 7,
	TowardOrganic = 8,
	TowardWater = 9
};

inline constexpr std::size_t MoveModeCount = 10;

struct Instruction {
	Opcode opcode{};
	std::uint8_t a{};
	std::uint8_t b{};
	std::uint8_t c{};

	bool operator==(const Instruction&) const = default;
};

// Reads the instruction with the given index. The index must be valid.
Instruction decode_instruction(const Genome& genome, std::size_t index);

Genome encode_program(std::initializer_list<Instruction> program);

// LOAD stores a signed 16-bit constant: b is the low byte, c is the high byte.
std::int32_t load_constant(const Instruction& instruction);
