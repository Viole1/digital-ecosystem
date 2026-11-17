#pragma once

#include "core/organism.hpp"
#include "core/resource.hpp"
#include "vm/instruction.hpp"

#include <array>
#include <cstdint>

// What the VM is allowed to know about the world: its own cell and the four neighbors.
// The index look is the SENSE operand c: 0 = own cell, 1..4 = neighbor in Direction (c - 1).
struct VMContext {
	using LookValues = std::array<std::uint64_t, SenseLookCount>;

	std::array<LookValues, ResourceCount> energy{};   // energy[resource][look]
	LookValues crowd{};                               // other organisms in the cell
};

// Requests the VM passes back to the simulation.
enum class VMAction {
	None,
	Harvest,
	Replicate,
	Sleep,
	Move,
	Attack,
	Leech
};

struct VMStepResult {
	VMAction action{ VMAction::None };
	std::uint32_t harvest_amount{};
	ResourceType harvest_resource{ ResourceType::Light };
	MoveMode move{ MoveMode::North };    // for Move
};

// Executes genome bytecode. The VM never touches the environment:
// it only changes its own organism and reports requests to the caller.
class VirtualMachine {
public:
	// Executes at most one instruction of a Ready organism.
	VMStepResult step(Organism& organism, const VMContext& context) const;
};
