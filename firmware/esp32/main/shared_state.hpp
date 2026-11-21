#pragma once

#include "analytics/lineage_color.hpp"
#include "simulation/statistics.hpp"

#include "sdkconfig.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <array>
#include <cstddef>
#include <cstdint>

// How many organisms a PublicState can hold. This bounds the snapshot to a fixed, allocation-free
// size regardless of Kconfig's population cap (which can go up to 2000): if more organisms are
// alive than this, the extras are simply left out of the web view -- the simulation itself does
// not know or care about this limit.
inline constexpr std::size_t MaxSnapshotOrganisms = 256;

// World size is fixed at build time (Kconfig, not runtime-configurable), so unlike the organism
// list above this needs no separate cap -- it's exactly the number of cells there are.
inline constexpr std::size_t WorldCellCount =
    static_cast<std::size_t>(CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH) * CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT;

// A plain-data view of one organism for the web server: enough to draw it and to tell its lineage
// apart, without the genome bytes or VM state (see web_organism_detail() for the full picture).
struct OrganismView {
    std::uint64_t id{};
    std::uint64_t parent_id{};
    std::uint16_t x{};
    std::uint16_t y{};
    std::uint32_t energy{};
    std::uint32_t age{};
    std::uint32_t generation{};
    OrganismColor color{};
};

// Totals for one epoch (the time between two reseeds, see simulation_task.cpp): how long it ran
// and the simulation's own cumulative counters at the moment the population hit zero. Reuses
// SimulationStatistics instead of duplicating its fields, so both stay in sync automatically.
struct EpochSummary {
    std::uint64_t ticks{};    // current_tick() when the last organism died
    SimulationStatistics statistics{};
};

// What the simulation looks like right now, as plain data with no heap allocations of its own.
// The simulation task is the only writer; it is republished every loop iteration under the shared
// mutex. Readers (HTTP/WebSocket handlers) take the mutex only long enough to copy this struct by
// value, so the simulation is never blocked for longer than a `memcpy`.
struct PublicState {
    std::uint64_t tick{};
    std::uint32_t population{};
    std::uint32_t max_population{};
    bool paused{false};
    bool auto_paused{false};          // true while the memory guard is holding the pause
    int ticks_per_second{};            // the *target* rate; see achieved_ticks_per_second for reality
    double light_fraction{};          // 0..1, light energy left in the world
    double chemical_fraction{};       // 0..1, chemical energy left in the world
    std::uint32_t lineage_records{};  // records kept by LineageTracker (the family tree of the living)
    std::size_t organism_count{};     // <= MaxSnapshotOrganisms, see above
    std::array<OrganismView, MaxSnapshotOrganisms> organisms{};

    // Per-cell energy, row-major (index = y * world_width + x, matching World::index()), scaled
    // from each cell's own 0..maximum_energy() range down to a single byte (0 = empty, 255 = at
    // that cell's own maximum). Lets the frontend draw where energy currently sits -- and, since
    // spring cells regenerate back up between harvests while plain cells don't, where the world's
    // permanent light/chemical springs are -- without also having to send each cell's raw capacity.
    std::array<std::uint8_t, WorldCellCount> light_energy{};
    std::array<std::uint8_t, WorldCellCount> chemical_energy{};

    // How the simulation is actually keeping up with ticks_per_second, resampled every ~15s (see
    // RateWindowUs in simulation_task.cpp) and held steady between resamples. simulation_load is
    // the fraction of that window spent inside Simulation::tick() itself -- deliberately *not* the
    // whole core's CPU load, which would also include FreeRTOS bookkeeping this task does between
    // ticks; close to 100% means the simulation is the bottleneck and achieved_ticks_per_second
    // falls behind ticks_per_second, comfortably below it means there is CPU headroom to spare.
    double achieved_ticks_per_second{};
    double average_tick_time_us{};
    double simulation_load_percent{};
    double births_per_minute{};
    double deaths_per_minute{};

    // Live cumulative counters for the epoch in progress (mirrors last_epoch.statistics' shape,
    // but keeps growing instead of being frozen at extinction) -- lets the frontend show things
    // like mutation rate or average lifespan without waiting for the population to die out.
    SimulationStatistics statistics{};
    double average_generation{};             // mean generation across organisms alive right now
    double average_energy{};                 // mean energy across organisms alive right now
    double genetic_diversity_percent{};      // 0..100: distinct genomes among the living / population

    // Counts reseeds since boot (0 until the first extinction). last_epoch is only meaningful once
    // has_last_epoch is true; it then describes the epoch that just ended, for an end-of-run
    // summary on the frontend -- the live counters above already belong to the new epoch.
    std::uint32_t epoch{};
    bool has_last_epoch{false};
    EpochSummary last_epoch{};
};

class Simulation;
class LineageTracker;
class LineageColorTracker;

// Owned by app_main and handed by pointer to every task. The mutex protects both `state` (the
// bulk, frequently-read snapshot) and the live `simulation`/`lineage`/`colors` objects (read only
// for the rare per-organism detail lookup, see web_server.cpp): the simulation task holds the
// mutex for an entire loop iteration (queue drain + ticks + snapshot publish), so nothing ever
// observes the live objects mid-mutation.
struct SharedState {
    SemaphoreHandle_t mutex{};
    PublicState state{};
    bool ready{false};    // true once the simulation task has published its first snapshot

    // Set once by the simulation task before its first iteration; valid for the lifetime of the
    // firmware. Only ever dereferenced while `mutex` is held.
    Simulation* simulation{};
    LineageTracker* lineage{};
    LineageColorTracker* colors{};
};

void shared_state_init(SharedState& shared);

// RAII lock for SharedState::mutex. Blocks (there is no timeout) because every critical section
// that uses it is short and bounded -- a handful of vector copies or a single inspect_organism()
// call -- so a timeout would only trade a rare, bounded wait for a much harder bug to diagnose.
class SharedStateLock {
public:
    explicit SharedStateLock(SharedState& shared) : mutex_(shared.mutex) {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~SharedStateLock() { xSemaphoreGive(mutex_); }

    SharedStateLock(const SharedStateLock&) = delete;
    SharedStateLock& operator=(const SharedStateLock&) = delete;

private:
    SemaphoreHandle_t mutex_;
};

// Copies the bulk snapshot out under the mutex into caller-provided storage. Deliberately an
// out-parameter rather than a return value: PublicState is a few KB (MaxSnapshotOrganisms *
// sizeof(OrganismView)), too large to construct as a temporary on some of this firmware's small
// task stacks (6-8 KB) -- callers must own `out` on the heap (PSRAM, given its size) or in static
// storage, never as a plain local/return value. Safe to call from any task/core.
void shared_state_copy(SharedState& shared, PublicState& out);

// True once the simulation task has published its first snapshot (the simulation/lineage/colors
// pointers become valid at the same moment). Safe to call from any task/core.
bool shared_state_is_ready(SharedState& shared);
