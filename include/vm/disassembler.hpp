#pragma once

#include "vm/instruction.hpp"

#include <string>

// Human-readable form of one instruction, e.g. "HARVEST R2, Chemical".
// Never fails: invalid opcodes and operands are shown as they are.
std::string format_instruction(const Instruction& instruction);
