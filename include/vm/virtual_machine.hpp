#pragma once

#include "core/organism.hpp"
#include "core/resource.hpp"
#include "vm/instruction.hpp"

#include <array>
#include <cstdint>

// What the VM is allowed to know about the world.
struct VMContext {
	std::array<std::uint64_t, ResourceCount> resource_energy{};
};

// Requests the VM passes back to the simulation.
enum class VMAction {
	None,
	Harvest,
	Replicate,
	Sleep
};

struct VMStepResult {
	VMAction action{ VMAction::None };
	std::uint32_t harvest_amount{};
	ResourceType harvest_resource{ ResourceType::Light };
};

// Executes genome bytecode. The VM never touches the environment:
// it only changes its own organism and reports requests to the caller.
class VirtualMachine {
public:
	// Executes at most one instruction of a Ready organism.
	VMStepResult step(Organism& organism, const VMContext& context) const;
};
