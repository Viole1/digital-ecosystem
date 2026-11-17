#include "vm/instruction.hpp"

Instruction decode_instruction(const Genome& genome, std::size_t index) {
	const auto offset = index * Genome::InstructionSize;

	return Instruction{
		.opcode = static_cast<Opcode>(genome.instructions[offset]),
		.a = genome.instructions[offset + 1],
		.b = genome.instructions[offset + 2],
		.c = genome.instructions[offset + 3]
	};
}

std::int32_t load_constant(const Instruction& instruction) {
	const auto value = static_cast<std::uint16_t>(instruction.b | (instruction.c << 8));
	return static_cast<std::int16_t>(value);
}

Genome encode_program(std::initializer_list<Instruction> program) {
	Genome genome;
	genome.instructions.reserve(program.size() * Genome::InstructionSize);

	for (const auto& instruction : program) {
		genome.instructions.push_back(static_cast<std::uint8_t>(instruction.opcode));
		genome.instructions.push_back(instruction.a);
		genome.instructions.push_back(instruction.b);
		genome.instructions.push_back(instruction.c);
	}

	return genome;
}
