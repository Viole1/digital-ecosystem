#pragma once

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
	Halt = 0x0B
};

// Values accepted by SENSE as operand b.
enum class SenseTarget : std::uint8_t {
	OwnEnergy = 0,
	Age = 1,
	LightEnergy = 2,
	ChemicalEnergy = 3
};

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
