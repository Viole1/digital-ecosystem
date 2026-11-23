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
    std::uint32_t hydration{};
    OrganismColor color{};
};

// Totals for one epoch (the time between two reseeds, see simulation_task.cpp): how long it ran
// and the simulation's own cumulative counters at the moment the population hit zero. Reuses
// SimulationStatistics instead of duplicating its fields, so both stay in sync automatically.
struct EpochSummary {
    std::uint64_t ticks{};    // current_tick() when the last organism died
    std::uint64_t duration_ms{};   // wall-clock length of the epoch, paused time included
    bool season_enabled{false};
    std::uint8_t season_index{};   // season active when the population hit zero (0=spring..3=winter)
    SimulationStatistics statistics{};
};

// Running totals for one named season (see core/season_cycle.hpp), accumulated across the whole
// device uptime -- deliberately *not* reset on reseed/extinction, unlike the per-epoch counters
// above, since comparing how a season behaves across many epochs (does spring keep getting easier
// or harder to survive as parameters are tuned?) is the entire point of keeping this. Sampled once
// a second, alongside EvolutionMetrics (see EvolutionIntervalUs in simulation_task.cpp): each
// sample adds to population_sum/energy_sum/diversity_sum (so dividing by `samples` gives a mean)
// and adds the delta since the previous sample to births/deaths/light_harvested/chemical_harvested
// (so summing them is just a running total -- e.g. births_per_minute = births * 60 / samples).
struct SeasonStatistics {
    std::uint64_t samples{};              // number of 1-second samples taken while this season was active
    std::uint64_t population_sum{};       // sum of population at each sample
    double energy_sum{};                  // sum of average_energy at each sample
    double diversity_sum{};               // sum of genetic_diversity_percent at each sample
    std::uint64_t births{};               // births that happened while this season was active
    std::uint64_t deaths{};               // deaths (any cause) that happened while this season was active
    std::uint64_t light_harvested{};      // light energy harvested while this season was active
    std::uint64_t chemical_harvested{};   // chemical energy harvested while this season was active

    // How many epochs ended (the population hit zero and the world reseeded, see
    // EpochSummary) while this season was the one active. Unlike the fields above, this is not a
    // rate or a mean over samples -- it is a plain count, and the only field here immune to the
    // "which season actually kills the population" ambiguity that the others share: births/deaths
    // per minute averaged over many epochs can look high for a season merely because that season
    // happens to also contain the population-rebuilding boom right after a reseed, not because the
    // season itself is harsh. Which season's extinctions count keeps climbing fastest is a much
    // more direct answer to "does this season cause die-offs".
    std::uint32_t extinctions{};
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

    // Which of the four named seasons (see core/season_cycle.hpp) is active right now, how far
    // through it the world is (0..1, including its blend into the next season), and whether
    // seasons are enabled for this scenario at all -- a fresh scenario always has them on, but an
    // older snapshot saved before this feature existed would resume with them off.
    bool season_enabled{false};
    std::uint8_t season_index{};      // 0=spring, 1=summer, 2=autumn, 3=winter
    double season_progress{};

    // Per-cell energy, row-major (index = y * world_width + x, matching World::index()), scaled
    // from each cell's own 0..maximum_energy() range down to a single byte (0 = empty, 255 = at
    // that cell's own maximum). Lets the frontend draw where energy currently sits -- and, since
    // spring cells regenerate back up between harvests while plain cells don't, where the world's
    // permanent light/chemical springs are -- without also having to send each cell's raw capacity.
    std::array<std::uint8_t, WorldCellCount> light_energy{};
    std::array<std::uint8_t, WorldCellCount> chemical_energy{};

    // Water and organic matter, scaled exactly like the energy grids above (0 = dry / nothing left,
    // 255 = at the cell's own capacity), and the share of the world's total capacity that is filled.
    std::array<std::uint8_t, WorldCellCount> water_level{};
    std::array<std::uint8_t, WorldCellCount> organic_level{};
    double water_fraction{};
    double organic_fraction{};
    // Which biome (see experiments/scenarios.hpp) each cell belongs to, row-major like the energy
    // grids above. The layout is a pure function of world size and DemoWorldSeed, so it is exactly
    // the same on every boot and every reseed -- computed once in simulation_task() before the
    // main loop starts, and never touched by publish_state() afterwards, instead of being
    // recomputed (or threaded through the snapshot format) on every publish.
    std::array<std::uint8_t, WorldCellCount> biome{};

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
    std::uint32_t unique_genome_count{};     // the same ratio's numerator, plain count rather than
                                              // a percentage -- a population shrinking from 100 to
                                              // 20 can show a *rising* diversity percentage purely
                                              // from losing organisms, even with the same (or fewer)
                                              // distinct genomes surviving, so the percentage alone
                                              // can mislead during a population crash.

    // Per-season running totals (see SeasonStatistics above), indexed the same way as
    // season_index: 0=spring, 1=summer, 2=autumn, 3=winter. Meaningless (all zero) while
    // season_enabled is false.
    std::array<SeasonStatistics, 4> season_stats{};

    // Counts reseeds since boot (0 until the first extinction). last_epoch is only meaningful once
    // has_last_epoch is true; it then describes the epoch that just ended, for an end-of-run
    // summary on the frontend -- the live counters above already belong to the new epoch.
    std::uint32_t epoch{};
    bool has_last_epoch{false};
    EpochSummary last_epoch{};

    // Wall-clock time since the epoch in progress began (the last reseed, or boot/restore if none
    // yet) -- deliberately distinct from ResourceMetrics::uptime_ms (see web_server.cpp), which
    // never resets and keeps counting across reseeds. Comparing the two on the frontend answers
    // "has the board been up a long time because one world survived, or because it keeps dying and
    // restarting?", which uptime alone cannot.
    std::uint64_t epoch_elapsed_ms{};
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
