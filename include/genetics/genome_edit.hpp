#pragma once

#include "genetics/genome.hpp"
#include "vm/instruction.hpp"

#include <cstddef>

// Structural edits change the length of a genome. Jump targets (the address operands of JMP, JZ and JLT)
// are updated so that a jump keeps leading to the same instruction. Only valid targets are touched;
// an address that already pointed outside of the genome stays as it is.

// Inserts the instruction before position `index` (0..count, count appends).
// Throws std::invalid_argument if the index is too large or the genome already has the maximum length.
void insert_instruction(Genome& genome, std::size_t index, const Instruction& instruction);

// Removes the instruction at `index`. A jump that led to it now leads to the instruction that followed it
// (or to the new last instruction if it was the last one).
// Throws std::invalid_argument if the index is out of range or the genome has only one instruction.
void delete_instruction(Genome& genome, std::size_t index);
