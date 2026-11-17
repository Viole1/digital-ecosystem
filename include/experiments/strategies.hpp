#pragma once

#include "genetics/genome.hpp"

#include <cstddef>

// Harvests light every tick and replicates at 130 energy.
Genome make_farmer();

// Replicates only with a nearly full energy reserve (190 of 200).
Genome make_conservative();

// Replicates as soon as the parent can pay for it (60 energy).
Genome make_aggressive();

// Like the farmer, but skips one tick after every working tick.
Genome make_sleeper();

// The farmer, but harvests chemical energy instead of light.
Genome make_chemical_farmer();

// Harvests light like the farmer. When its own cell has less than 10 light left, it looks at the east and
// west neighbors and steps to the richer one. Needs a world with more than one cell.
Genome make_climber();

// Like the climber, but moves with a single instruction: MOVE Random walks to a random neighbor,
// MOVE TowardLight steps to the neighbor with the most light. Both ask for 20 light per tick and move only
// when their cell has less than that left.
Genome make_wanderer();
Genome make_forager();

// A predator: eats light like the forager, attacks other organisms in its cell, and when its cell is nearly
// empty walks towards cells that have more organisms (MOVE TowardCrowd), or searches at random.
Genome make_hunter();

// Eats light like the forager (moves towards light when its cell is nearly empty) and drains a little energy
// from another organism in its cell every tick.
Genome make_parasite();

// The forager with its movement instruction replaced by NOP: it stays where it is, but one mutation of that
// instruction can give it legs. The starting point for asking whether evolution discovers walking.
Genome make_sessile();

// Number of known strategies above, in the order farmer, conservative, aggressive, sleeper,
// chemical farmer, climber, wanderer, forager, hunter, parasite, sessile.
inline constexpr std::size_t StrategyCount = 11;

// Index of the known strategy with exactly this genome, or StrategyCount for any other genome (a mutant).
std::size_t strategy_index(const Genome& genome);

// Name for an index up to StrategyCount.
const char* strategy_name(std::size_t index);
