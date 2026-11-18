#pragma once

#include "persistence/snapshot.hpp"

#include <cstdint>
#include <iosfwd>

// An experiment that can be run again: the state it started from, how many ticks it ran, and a fingerprint
// of the state it ended in. The simulation is deterministic, so running the start state for the same number
// of ticks must give the same fingerprint on any machine. If it does not, the program has changed.
struct Replay {
    Snapshot initial;
    std::uint64_t ticks{};
    std::uint64_t final_hash{};   // FNV-1a hash of the final state written as a snapshot
};

// Runs the initial state for `ticks` ticks to learn the fingerprint of the final state.
Replay record_replay(const Snapshot& initial, std::uint64_t ticks);

struct ReplayResult {
    Snapshot final;               // the state after the last tick
    std::uint64_t final_hash{};
    bool matches{};               // the hash is the one that was recorded
};

// Runs the replay from its initial state.
ReplayResult play_replay(const Replay& replay);

// Text format: a short header followed by the initial snapshot.
void write_replay(std::ostream& out, const Replay& replay);

// Throws std::runtime_error for anything that is not a valid replay (see read_snapshot).
Replay read_replay(std::istream& in);
