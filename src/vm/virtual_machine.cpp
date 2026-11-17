#include "vm/virtual_machine.hpp"
#include "core/energy_costs.hpp"

#include <algorithm>
#include <limits>

namespace {

// An error leaves the instruction pointer and registers untouched.
VMStepResult fail(VMState& state, VMError error) {
	state.status = VMStatus::Error;
	state.error = error;
	return {};
}

bool is_register(std::uint8_t index) {
	return index < VMState::RegisterCount;
}

bool is_address(const Genome& genome, std::uint8_t address) {
	return address < genome.instruction_count();
}

std::int32_t sense(
	SenseTarget target,
	const Organism& organism,
	const VMContext& context
) {
	constexpr std::uint64_t max_value = std::numeric_limits<std::int32_t>::max();

	switch (target) {
	case SenseTarget::OwnEnergy:
		return static_cast<std::int32_t>(organism.energy);
	case SenseTarget::Age:
		return static_cast<std::int32_t>(std::min<std::uint64_t>(organism.age, max_value));
	case SenseTarget::LightEnergy:
		return static_cast<std::int32_t>(
			std::min(context.resource_energy[static_cast<std::size_t>(ResourceType::Light)], max_value));
	case SenseTarget::ChemicalEnergy:
		return static_cast<std::int32_t>(
			std::min(context.resource_energy[static_cast<std::size_t>(ResourceType::Chemical)], max_value));
	}

	return 0;
}

bool is_sense_target(std::uint8_t selector) {
	return selector <= static_cast<std::uint8_t>(SenseTarget::ChemicalEnergy);
}

VMStepResult execute(
	const Instruction& instruction,
	Organism& organism,
	const VMContext& context
) {
	VMState& state = organism.state;
	auto& registers = state.registers;

	switch (instruction.opcode) {
	case Opcode::Nop:
		break;

	case Opcode::Load:
		if (!is_register(instruction.a)) {
			return fail(state, VMError::InvalidRegister);
		}
		registers[instruction.a] = load_constant(instruction);
		break;

	case Opcode::Add:
	case Opcode::Sub: {
		if (!is_register(instruction.a) || !is_register(instruction.b) || !is_register(instruction.c)) {
			return fail(state, VMError::InvalidRegister);
		}

		// Calculate in 64 bits so that overflow can be detected safely.
		const std::int64_t left = registers[instruction.b];
		const std::int64_t right = registers[instruction.c];
		const std::int64_t result = instruction.opcode == Opcode::Add ? left + right : left - right;

		if (result < std::numeric_limits<std::int32_t>::min()
			|| result > std::numeric_limits<std::int32_t>::max()) {
			return fail(state, VMError::ArithmeticOverflow);
		}

		registers[instruction.a] = static_cast<std::int32_t>(result);
		break;
	}

	case Opcode::Jmp:
		if (!is_address(organism.genome, instruction.a)) {
			return fail(state, VMError::InvalidAddress);
		}
		state.instruction_pointer = instruction.a;
		return {};

	case Opcode::Jz:
		if (!is_register(instruction.a)) {
			return fail(state, VMError::InvalidRegister);
		}
		if (!is_address(organism.genome, instruction.b)) {
			return fail(state, VMError::InvalidAddress);
		}
		if (registers[instruction.a] == 0) {
			state.instruction_pointer = instruction.b;
			return {};
		}
		break;

	case Opcode::Jlt:
		if (!is_register(instruction.a) || !is_register(instruction.b)) {
			return fail(state, VMError::InvalidRegister);
		}
		if (!is_address(organism.genome, instruction.c)) {
			return fail(state, VMError::InvalidAddress);
		}
		if (registers[instruction.a] < registers[instruction.b]) {
			state.instruction_pointer = instruction.c;
			return {};
		}
		break;

	case Opcode::Sense:
		if (!is_register(instruction.a)) {
			return fail(state, VMError::InvalidRegister);
		}
		if (!is_sense_target(instruction.b)) {
			return fail(state, VMError::InvalidSelector);
		}
		registers[instruction.a] = sense(static_cast<SenseTarget>(instruction.b), organism, context);
		break;

	case Opcode::Harvest: {
		if (!is_register(instruction.a)) {
			return fail(state, VMError::InvalidRegister);
		}
		if (instruction.b >= ResourceCount) {
			return fail(state, VMError::InvalidSelector);
		}
		if (registers[instruction.a] < 0) {
			return fail(state, VMError::InvalidAmount);
		}
		++state.instruction_pointer;
		return {
			VMAction::Harvest,
			static_cast<std::uint32_t>(registers[instruction.a]),
			static_cast<ResourceType>(instruction.b)
		};
	}

	case Opcode::Replicate:
		++state.instruction_pointer;
		return { VMAction::Replicate };

	case Opcode::Sleep:
		state.sleep_ticks_remaining = instruction.a;
		++state.instruction_pointer;
		return { VMAction::Sleep };

	case Opcode::Halt:
		state.status = VMStatus::Halted;
		return {};

	default:
		return fail(state, VMError::UnknownOpcode);
	}

	++state.instruction_pointer;
	return {};
}

} // namespace

VMStepResult VirtualMachine::step(Organism& organism, const VMContext& context) const {
	VMState& state = organism.state;

	// Nothing was fetched yet, so a bad instruction pointer costs no energy.
	if (state.instruction_pointer >= organism.genome.instruction_count()) {
		return fail(state, VMError::ProgramCounterOutOfRange);
	}

	const Instruction instruction = decode_instruction(organism.genome, state.instruction_pointer);

	// Even an invalid instruction costs energy once it has been fetched.
	// If the cost takes the last energy, the organism dies without acting.
	if (organism.energy <= EnergyCosts::InstructionExecution) {
		organism.energy = 0;
		return {};
	}
	organism.energy -= EnergyCosts::InstructionExecution;

	return execute(instruction, organism, context);
}
