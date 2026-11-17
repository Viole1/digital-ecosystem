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

// Number of known strategies above, in the order farmer, conservative, aggressive,
// sleeper, chemical farmer.
inline constexpr std::size_t StrategyCount = 5;

// Index of the known strategy with exactly this genome, or StrategyCount for any other genome (a mutant).
std::size_t strategy_index(const Genome& genome);

// Name for an index up to StrategyCount.
const char* strategy_name(std::size_t index);
