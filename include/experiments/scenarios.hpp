#pragma once

#include "persistence/snapshot.hpp"

#include <cstdint>

// The scenario of the viewer and of the command line tool: a random map with a few springs of light,
// light that also drops into random cells, and up to 24 organisms of four strategies (forager,
// wanderer, hunter, parasite). Mutations include insertions and deletions of instructions.
// The result is the state at tick 0, with the lineage records of the founders.
//
// width/height size the world and max_population caps the simulation's population (and, if lower
// than 24, also the number of founders, so startup never exceeds the cap).
Snapshot make_demo_snapshot(
    std::uint16_t width = 24,
    std::uint16_t height = 16,
    std::uint32_t max_population = 100
);
