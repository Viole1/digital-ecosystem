#pragma once

#include "analytics/lineage_tracker.hpp"
#include "simulation/simulation.hpp"

#include <iosfwd>
#include <vector>

// A saved world: the state of the simulation and the family tree of its organisms.
struct Snapshot {
    SimulationState simulation;
    std::vector<LineageRecord> lineage;
};

// Copies the state of a running simulation and its lineage.
Snapshot make_snapshot(const Simulation& simulation, const LineageTracker& lineage);

// Text format: one value group per line, versioned, readable and easy to compare with a diff tool.
// Writing the same snapshot always gives the same text.
// Saved: the configuration (with the seed), every cell of the world, the schedules, the tick, the next
// organism id, the state of all random generators, the statistics, the organisms with their VM state,
// and the lineage records.
void write_snapshot(std::ostream& out, const Snapshot& snapshot);

// Throws std::runtime_error if the text is not a snapshot, has another version, is cut off,
// or describes an impossible state.
Snapshot read_snapshot(std::istream& in);

// To continue a snapshot:
//     Simulation simulation(std::move(snapshot.simulation));
//     LineageTracker lineage(std::move(snapshot.lineage));
//     simulation.add_observer(lineage);
