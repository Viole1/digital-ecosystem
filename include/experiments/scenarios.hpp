#pragma once

#include "persistence/snapshot.hpp"

// The scenario of the viewer and of the command line tool: a random 24x16 map with a few springs of light,
// light that also drops into random cells, and 24 organisms of four strategies (forager, wanderer,
// hunter, parasite). Mutations include insertions and deletions of instructions.
// The result is the state at tick 0, with the lineage records of the founders.
Snapshot make_demo_snapshot();
