#pragma once

#include "persistence/snapshot.hpp"

#include <cstdint>

// The scenario of the viewer and of the command line tool: a random map with a few springs of light and
// of chemical energy (both also drop into random cells over time), and up to 24 organisms of six
// strategies (forager, wanderer, chemical farmer, hunter, parasite). Mutations include insertions and
// deletions of instructions. The result is the state at tick 0, with the lineage records of the founders.
//
// width/height size the world and max_population caps the simulation's population (and, if lower
// than 24, also the number of founders, so startup never exceeds the cap). The defaults (32x20) give a
// population of a few hundred organisms room to spread across two independent resources without most
// cells being empty or crowded -- comfortable enough for a simulation meant to run unattended for a
// long time (see docs/esp32-autonomy.md).
Snapshot make_demo_snapshot(
    std::uint16_t width = 32,
    std::uint16_t height = 20,
    std::uint32_t max_population = 100
);
