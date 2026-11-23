#include "simulation_task.hpp"

#include "analytics/lineage_color.hpp"
#include "analytics/lineage_tracker.hpp"
#include "core/season_cycle.hpp"
#include "experiments/scenarios.hpp"
#include "persistence/snapshot.hpp"
#include "simulation/simulation.hpp"
#include "snapshot_store.hpp"

#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <sstream>
#include <vector>

namespace {

constexpr const char* Tag = "simulation_task";

// Cap on the backlog of ticks owed to the requested rate. If ticks are slower than requested the
// simulation simply runs as fast as it can instead of building up an ever-growing debt.
constexpr float MaxTicksPerIteration = 64.0f;

// Longest the shared mutex is held for ticking in one go; see the comment at its use.
constexpr std::int64_t MaxLockHoldUs = 20'000;

// Lineage records and cached colors are otherwise kept for every organism ever born (about 17
// births/s at the default settings). Pruning them to the living population's family tree -- and,
// beyond that, to CONFIG_DIGITAL_ECOSYSTEM_LINEAGE_MAX_DEPTH generations -- every this many ticks
// keeps memory bounded; between prunes at most a few hundred births accumulate.
constexpr std::uint64_t PruneIntervalTicks = 256;

void prune_history(const Simulation& simulation, LineageTracker& lineage, LineageColorTracker& colors) {
    std::vector<std::uint64_t> living;
    living.reserve(simulation.organisms().size());
    for (const auto& organism : simulation.organisms()) {
        living.push_back(organism.id);
    }
    lineage.retain_ancestry_of(living, CONFIG_DIGITAL_ECOSYSTEM_LINEAGE_MAX_DEPTH);
    colors.retain_only(living);
}

double energy_fraction(const World& world, ResourceType type) {
    // Summed per cell: barren cells (capacity 0, see scenarios.cpp's Wasteland) make the capacity
    // differ between cells, so one cell's maximum can't stand in for all of them.
    double capacity = 0.0;
    for (const auto& cell : world.cells(type)) {
        capacity += static_cast<double>(cell.maximum_energy());
    }
    return capacity > 0.0 ? static_cast<double>(world.total_energy(type)) / capacity : 0.0;
}

// Scales every cell's available_energy() down to a 0..255 byte, each against its *own*
// maximum_energy() (a barren cell, with a maximum of 0, is always 0). world.cells(type) is
// already row-major in the same order PublicState::light_energy/chemical_energy expect.
void fill_energy_grid(const World& world, ResourceType type, std::array<std::uint8_t, WorldCellCount>& out) {
    std::size_t i = 0;
    for (const auto& cell : world.cells(type)) {
        const auto maximum = cell.maximum_energy();
        out[i] = maximum > 0
            ? static_cast<std::uint8_t>(std::min<std::uint64_t>(255, cell.available_energy() * 255 / maximum))
            : 0;
        ++i;
    }
}

// The biome layout (see experiments/scenarios.hpp) is a pure function of world size and
// DemoWorldSeed, so it is identical on every boot and every reseed -- computed once, before the
// main loop starts, rather than every publish_state() call.
std::array<std::uint8_t, WorldCellCount> compute_biome_grid() {
    RandomGenerator random(DemoWorldSeed);
    const auto biomes = assign_biomes(
        CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH, CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT, random);
    std::array<std::uint8_t, WorldCellCount> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<std::uint8_t>(biomes[i]);
    }
    return out;
}

// Cheap proxy for "how different are the genomes in the population": hashing each genome's raw
// bytes and counting distinct hashes is O(n log n), unlike actually diffing every pair of genomes
// (O(n^2), far too slow to afford every published iteration on an ESP32).
std::uint64_t fnv1a_hash(const std::vector<std::uint8_t>& bytes) {
    std::uint64_t hash = 14695981039346656037ull;
    for (auto byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

// Metrics that need a multi-second timing window to mean anything (see RateWindowUs in
// simulation_task() below); publish_state() just copies the latest completed window's values in.
struct RateMetrics {
    double achieved_ticks_per_second{};
    double average_tick_time_us{};
    double simulation_load_percent{};
    double births_per_minute{};
    double deaths_per_minute{};
};

// average_generation/average_energy/genetic_diversity_percent, computed over the *whole*
// population (not just the MaxSnapshotOrganisms kept for the world view). Deliberately computed
// on its own throttle (see EvolutionIntervalUs in simulation_task() below) rather than inside
// publish_state() itself: publish_state runs on every loop iteration -- up to ~1000 times/second
// while the simulation is catching up -- and re-sorting genome hashes that often measurably ate
// into the achieved tick rate for no benefit, since these are slow-moving averages anyway.
struct EvolutionMetrics {
    double average_generation{};
    double average_energy{};
    double genetic_diversity_percent{};
    std::uint32_t unique_genome_count{};
};

EvolutionMetrics compute_evolution_metrics(const Simulation& simulation) {
    EvolutionMetrics metrics{};
    const auto& organisms = simulation.organisms();
    if (organisms.empty()) {
        return metrics;
    }

    std::uint64_t generation_sum = 0;
    std::uint64_t energy_sum = 0;
    std::vector<std::uint64_t> genome_hashes;
    genome_hashes.reserve(organisms.size());
    for (const auto& organism : organisms) {
        generation_sum += organism.generation;
        energy_sum += organism.energy;
        genome_hashes.push_back(fnv1a_hash(organism.genome.instructions));
    }
    const auto count = static_cast<double>(organisms.size());
    metrics.average_generation = static_cast<double>(generation_sum) / count;
    metrics.average_energy = static_cast<double>(energy_sum) / count;

    std::sort(genome_hashes.begin(), genome_hashes.end());
    const auto unique_end = std::unique(genome_hashes.begin(), genome_hashes.end());
    const auto unique_count = static_cast<double>(std::distance(genome_hashes.begin(), unique_end));
    metrics.genetic_diversity_percent = 100.0 * unique_count / count;
    metrics.unique_genome_count = static_cast<std::uint32_t>(unique_count);
    return metrics;
}

void publish_state(
    PublicState& state,
    const Simulation& simulation,
    const LineageColorTracker& colors,
    const LineageTracker& lineage,
    bool paused,
    bool auto_paused,
    int ticks_per_second,
    const RateMetrics& rates,
    const EvolutionMetrics& evolution,
    std::uint32_t epoch,
    bool has_last_epoch,
    const EpochSummary& last_epoch,
    std::uint64_t epoch_elapsed_ms
) {
    state.tick = simulation.current_tick();
    state.population = static_cast<std::uint32_t>(simulation.organisms().size());
    state.max_population = simulation.config().maximum_population;
    state.paused = paused;
    state.auto_paused = auto_paused;
    state.ticks_per_second = ticks_per_second;
    state.light_fraction = energy_fraction(simulation.world(), ResourceType::Light);
    state.chemical_fraction = energy_fraction(simulation.world(), ResourceType::Chemical);
    fill_energy_grid(simulation.world(), ResourceType::Light, state.light_energy);
    fill_energy_grid(simulation.world(), ResourceType::Chemical, state.chemical_energy);
    state.water_fraction = energy_fraction(simulation.world(), ResourceType::Water);
    state.organic_fraction = energy_fraction(simulation.world(), ResourceType::Organic);
    fill_energy_grid(simulation.world(), ResourceType::Water, state.water_level);
    fill_energy_grid(simulation.world(), ResourceType::Organic, state.organic_level);
    state.lineage_records = static_cast<std::uint32_t>(lineage.records().size());
    state.epoch = epoch;
    state.has_last_epoch = has_last_epoch;
    state.last_epoch = last_epoch;
    state.epoch_elapsed_ms = epoch_elapsed_ms;

    const auto& season = simulation.config().season;
    state.season_enabled = season.enabled;
    if (season.enabled) {
        const auto season_state = SeasonCycle(season.season_ticks, season.transition_ticks)
            .state_at(simulation.current_tick());
        state.season_index = static_cast<std::uint8_t>(season_state.index);
        state.season_progress = season_state.progress;
    }

    state.achieved_ticks_per_second = rates.achieved_ticks_per_second;
    state.average_tick_time_us = rates.average_tick_time_us;
    state.simulation_load_percent = rates.simulation_load_percent;
    state.births_per_minute = rates.births_per_minute;
    state.deaths_per_minute = rates.deaths_per_minute;
    state.statistics = simulation.statistics();

    state.average_generation = evolution.average_generation;
    state.average_energy = evolution.average_energy;
    state.genetic_diversity_percent = evolution.genetic_diversity_percent;
    state.unique_genome_count = evolution.unique_genome_count;

    const auto& organisms = simulation.organisms();
    state.organism_count = std::min(organisms.size(), MaxSnapshotOrganisms);
    for (std::size_t i = 0; i < state.organism_count; ++i) {
        const auto& organism = organisms[i];
        state.organisms[i] = OrganismView{
            .id = organism.id,
            .parent_id = organism.parent_id,
            .x = organism.position.x,
            .y = organism.position.y,
            .energy = organism.energy,
            .age = organism.age,
            .generation = organism.generation,
            .hydration = organism.hydration,
            .color = colors.color_of(organism.id)
        };
    }
}


Snapshot make_demo() {
    return make_demo_snapshot(
        CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH,
        CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT,
        CONFIG_DIGITAL_ECOSYSTEM_MAX_POPULATION
    );
}

// Resuming from flash is what makes a reboot (power loss, crash, manual reset, OTA) recoverable
// instead of always starting the world over -- see docs/esp32-autonomy.md, section 5. Falls back
// to a fresh demo scenario, exactly as on a first-ever boot, if persistence is disabled, no slot
// holds a valid save, or the saved text turns out to be unreadable (defensive: a corrupted save
// must never be fatal).
//
// noinline: this try/catch must stay in its own stack frame. When the compiler inlined this whole
// function into the much larger simulation_task(), the try/catch landing pad stopped being found
// at all -- the thrown exception propagated straight past it into std::terminate()/abort(), a boot
// crash-loop discovered the hard way by booting with an older-format snapshot already on flash.
__attribute__((noinline)) Snapshot load_initial_snapshot(const SnapshotStore& store) {
#if CONFIG_DIGITAL_ECOSYSTEM_PERSIST_SNAPSHOTS
    if (const auto& text = store.load()) {
        try {
            std::istringstream in(*text);
            auto snapshot = read_snapshot(in);

            // The world's own width/height travel inside the snapshot (see write_snapshot()),
            // independent of Kconfig -- so a save made before CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH/
            // HEIGHT were last changed can still parse perfectly, just at the *old* size. Nothing
            // downstream of here re-checks that against the Kconfig size: PublicState's grids
            // (light_energy, chemical_energy, biome) are sized for the *current* world, and
            // build_state_json() reports the current world's width/height alongside them, so a
            // restored world of a different size would silently desync the two -- the frontend
            // would index the grids with the wrong row length instead of a clean error. Simplest
            // safe choice: treat a size mismatch the same as any other incompatible save.
            if (snapshot.simulation.world.width() != CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH
                || snapshot.simulation.world.height() != CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT) {
                ESP_LOGW(Tag, "saved snapshot is %ux%u but the firmware now expects %dx%d; "
                              "starting a fresh world",
                         static_cast<unsigned>(snapshot.simulation.world.width()),
                         static_cast<unsigned>(snapshot.simulation.world.height()),
                         CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH, CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT);
                return make_demo();
            }

            // Season timing (season_ticks/transition_ticks) is also saved inside the snapshot, not
            // read from Kconfig -- so, just like the world size above, a save made before these were
            // last retuned (see docs/tuning-presets.md's "Seasons and biomes") would otherwise keep
            // running with stale timing forever, silently out of sync with the values the firmware
            // was just rebuilt with. Compared against SeasonConfig{}'s compiled-in defaults, the
            // same reference scenarios.cpp builds a fresh world from.
            if (const SeasonConfig defaults{};
                snapshot.simulation.config.season.season_ticks != defaults.season_ticks
                || snapshot.simulation.config.season.transition_ticks != defaults.transition_ticks) {
                ESP_LOGW(Tag, "saved snapshot used season_ticks=%llu/transition_ticks=%llu but the "
                              "firmware now defaults to %llu/%llu; starting a fresh world",
                         static_cast<unsigned long long>(snapshot.simulation.config.season.season_ticks),
                         static_cast<unsigned long long>(snapshot.simulation.config.season.transition_ticks),
                         static_cast<unsigned long long>(defaults.season_ticks),
                         static_cast<unsigned long long>(defaults.transition_ticks));
                return make_demo();
            }

            ESP_LOGI(Tag, "resuming saved simulation at tick %llu",
                     static_cast<unsigned long long>(snapshot.simulation.current_tick));
            return snapshot;
        } catch (const std::exception& error) {
            ESP_LOGW(Tag, "saved snapshot was unreadable (%s); starting a fresh world", error.what());
        } catch (...) {
            // Belt-and-braces: catching the base std::exception above should already cover every
            // failure read_snapshot() can throw, but a corrupted save must never be allowed to
            // crash the device (that would defeat the whole point of persistence -- see
            // docs/esp32-autonomy.md), so fall back the same way for literally anything else too.
            ESP_LOGW(Tag, "saved snapshot was unreadable (unknown error); starting a fresh world");
        }
    }
#else
    (void)store;
#endif
    return make_demo();
}

} // namespace

void simulation_task(void* arg) {
    auto* args = static_cast<SimulationTaskArgs*>(arg);
    SharedState& shared = *args->shared;

    // Best-effort regardless of CONFIG_DIGITAL_ECOSYSTEM_PERSIST_SNAPSHOTS: constructing it just
    // finds the partition (or logs and does nothing); the Kconfig option only gates whether it is
    // ever asked to load() or save() below.
    SnapshotStore store;
    auto demo = load_initial_snapshot(store);

    // Owned via unique_ptr (rather than stack locals) so a whole new simulation/lineage/colors can
    // replace the current ones wholesale on reseed, without the task function itself growing a
    // second copy of its setup code -- see the extinction handling below.
    auto simulation = std::make_unique<Simulation>(std::move(demo.simulation));
    auto colors = std::make_unique<LineageColorTracker>(demo.lineage);    // read before the move below
    auto lineage = std::make_unique<LineageTracker>(std::move(demo.lineage));
    simulation->add_observer(*lineage);
    simulation->add_observer(*colors);

    {
        SharedStateLock lock(shared);
        shared.simulation = simulation.get();
        shared.lineage = lineage.get();
        shared.colors = colors.get();
        shared.state.biome = compute_biome_grid();
        shared.ready = true;
    }

    // Best-effort: if the task watchdog subsystem is disabled in menuconfig this just fails and
    // is logged, the simulation runs exactly the same either way.
    if (esp_task_wdt_add(nullptr) != ESP_OK) {
        ESP_LOGW(Tag, "could not subscribe to the task watchdog (disabled in menuconfig?)");
    }

    bool paused = false;
    bool auto_paused = false;
    int ticks_per_second = CONFIG_DIGITAL_ECOSYSTEM_TICK_RATE_HZ;
    int forced_steps = 0;
    float tick_budget = 0.0f;
    std::uint64_t last_prune_tick = simulation->current_tick();
    std::uint64_t last_save_tick = simulation->current_tick();
    std::int64_t last_wake_us = esp_timer_get_time();

    // achieved_ticks_per_second/average_tick_time_us/simulation_load_percent and the
    // births/deaths-per-minute rates are all resampled over this rolling window rather than every
    // iteration (iterations can be sub-millisecond, far too noisy to show directly) and held
    // steady in the published state in between; see their use below and RateMetrics above.
    constexpr std::int64_t RateWindowUs = 15'000'000;
    std::int64_t rate_window_start_us = esp_timer_get_time();
    std::uint64_t rate_window_ticks = 0;
    std::int64_t rate_window_tick_time_us = 0;
    std::uint64_t rate_window_births_start = simulation->statistics().births;
    std::uint64_t rate_window_deaths_start = simulation->statistics().deaths_by_no_energy +
        simulation->statistics().deaths_by_age + simulation->statistics().deaths_by_thirst;
    RateMetrics rate_metrics{};

    // History samples are appended on a wall-clock cadence, independent of tick progress, so the
    // on-device trend keeps a steady cadence even while the simulation speeds up, slows down, or
    // is paused for a while.
    std::int64_t last_history_sample_us = rate_window_start_us;
    constexpr std::int64_t HistoryIntervalUs =
        static_cast<std::int64_t>(CONFIG_DIGITAL_ECOSYSTEM_HISTORY_INTERVAL_S) * 1'000'000;

    // average_generation/average_energy/genetic_diversity_percent change slowly and are too
    // expensive to recompute on every loop iteration (that loop can run up to ~1000 times/second
    // while catching up); once a second is already far more often than the numbers can visibly
    // change.
    constexpr std::int64_t EvolutionIntervalUs = 1'000'000;
    std::int64_t last_evolution_sample_us = rate_window_start_us;
    EvolutionMetrics evolution_metrics = compute_evolution_metrics(*simulation);

    // Baselines for the per-second deltas folded into shared.state.season_stats (see
    // SeasonStatistics in shared_state.hpp): births/deaths/harvested-energy as of the last sample,
    // so each new sample adds only what changed since then. Reset to zero together with the other
    // reseed-sensitive baselines below, matching a fresh Simulation's counters.
    std::uint64_t season_births_start = simulation->statistics().births;
    std::uint64_t season_deaths_start = simulation->statistics().deaths_by_no_energy +
        simulation->statistics().deaths_by_age + simulation->statistics().deaths_by_thirst;
    std::uint64_t season_light_start =
        simulation->statistics().energy_harvested[static_cast<std::size_t>(ResourceType::Light)];
    std::uint64_t season_chemical_start =
        simulation->statistics().energy_harvested[static_cast<std::size_t>(ResourceType::Chemical)];

    // Epoch = one run of the simulation from a fresh/restored world to extinction. Incremented
    // every time the population hits zero and the world is reseeded (see below); last_epoch then
    // describes the epoch that just ended, for an end-of-run summary on the frontend.
    std::uint32_t epoch = 0;
    bool has_last_epoch = false;
    EpochSummary last_epoch{};

    // When the epoch in progress began -- reset alongside the other reseed-sensitive baselines
    // below, so epoch_elapsed_ms (see shared_state.hpp) starts over at zero for a fresh world
    // instead of carrying over the time the previous, now-extinct, epoch had already lived.
    std::int64_t epoch_start_us = esp_timer_get_time();

    ESP_LOGI(Tag, "simulation started: %dx%d world, population cap %d, %d ticks/s",
             CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH, CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT,
             CONFIG_DIGITAL_ECOSYSTEM_MAX_POPULATION, ticks_per_second);

    while (true) {
        esp_task_wdt_reset();

        // Drain every command queued so far; never blocks, so a quiet queue costs nothing.
        ControlMessage message;
        while (xQueueReceive(args->control_queue, &message, 0) == pdTRUE) {
            switch (message.command) {
                case ControlCommand::Pause:       paused = true; break;
                case ControlCommand::Resume:      paused = false; break;
                case ControlCommand::AutoPause:   auto_paused = true; break;
                case ControlCommand::AutoResume:  auto_paused = false; break;
                case ControlCommand::SetSpeed:
                    ticks_per_second = std::clamp(static_cast<int>(message.value), 1, 1000);
                    break;
                case ControlCommand::Step:
                    forced_steps += std::max(static_cast<int>(message.value), 0);
                    break;
            }
        }

        const std::int64_t now_us = esp_timer_get_time();
        const float elapsed_seconds = static_cast<float>(now_us - last_wake_us) / 1'000'000.0f;
        last_wake_us = now_us;

        const bool running = !(paused || auto_paused);
        if (running) {
            tick_budget = std::min(tick_budget + elapsed_seconds * static_cast<float>(ticks_per_second),
                                    MaxTicksPerIteration);
        } else {
            tick_budget = 0.0f;    // don't let a long pause turn into a burst of ticks on resume
        }

        bool behind = false;
        // Built under the lock below (a cheap, plain-data copy) but only serialized and written to
        // flash after it is released, since that is the slow part (see its use further down).
        std::optional<Snapshot> pending_save;

        {
            // Holds the mutex for the whole tick batch, not just the snapshot copy: anyone
            // reading `simulation`/`lineage`/`colors` directly (the organism detail endpoint)
            // must never observe them mid-tick. The batch is cut off after MaxLockHoldUs so that
            // readers (the WebSocket broadcast, REST handlers) are never starved when ticks are
            // slower than the requested rate; the remaining ticks run in the next iteration.
            SharedStateLock lock(shared);
            const std::int64_t lock_start_us = esp_timer_get_time();
            const auto out_of_time = [&] { return esp_timer_get_time() - lock_start_us >= MaxLockHoldUs; };

            std::uint64_t ticks_executed = 0;
            try {
                while (forced_steps > 0 && !out_of_time() && !simulation->organisms().empty()) {
                    simulation->tick();
                    --forced_steps;
                    ++ticks_executed;
                }
                while (tick_budget >= 1.0f && !out_of_time() && !simulation->organisms().empty()) {
                    simulation->tick();
                    tick_budget -= 1.0f;
                    ++ticks_executed;
                }
            } catch (const std::exception& error) {
                // A tick should never throw in normal operation; if one does (e.g. an invariant
                // violated by a corrupted-in-memory state), auto-pause instead of crashing the
                // whole device, so the condition is visible (via /api/state) and recoverable by a
                // manual Resume/reset rather than an unexplained reboot loop.
                ESP_LOGE(Tag, "tick() threw: %s -- auto-pausing", error.what());
                auto_paused = true;
                forced_steps = 0;
                tick_budget = 0.0f;
            } catch (...) {
                // See the catch-all note in load_initial_snapshot(): never let an exception of an
                // unexpected type escape and crash the device.
                ESP_LOGE(Tag, "tick() threw an unrecognised error -- auto-pausing");
                auto_paused = true;
                forced_steps = 0;
                tick_budget = 0.0f;
            }
            rate_window_ticks += ticks_executed;
            rate_window_tick_time_us += esp_timer_get_time() - lock_start_us;
            behind = forced_steps > 0 || tick_budget >= 1.0f;

            if (simulation->current_tick() - last_prune_tick >= PruneIntervalTicks) {
                prune_history(*simulation, *lineage, *colors);
                last_prune_tick = simulation->current_tick();
            }

            if (simulation->organisms().empty()) {
                // Self-healing: left alone, an empty world would just tick forever doing nothing
                // (see docs/esp32-autonomy.md, section 3.4). Record a summary of the epoch that
                // just ended, then reseed a fresh demo scenario so the simulation keeps going
                // unattended, which is the whole point of a 24/7 board.
                const auto& dying_season = simulation->config().season;
                std::size_t dying_index = 0;
                if (dying_season.enabled) {
                    dying_index = SeasonCycle(dying_season.season_ticks, dying_season.transition_ticks)
                        .state_at(simulation->current_tick()).index;
                }

                // The tick loops above stop the moment the population hits zero, so `ticks` and
                // the season recorded here describe the actual moment of extinction rather than
                // however many empty ticks the rest of that batch would otherwise have run.
                last_epoch = EpochSummary{
                    .ticks = simulation->current_tick(),
                    .duration_ms = static_cast<std::uint64_t>(
                        std::max<std::int64_t>(0, esp_timer_get_time() - epoch_start_us) / 1000),
                    .season_enabled = dying_season.enabled,
                    .season_index = static_cast<std::uint8_t>(dying_index),
                    .statistics = simulation->statistics()
                };
                has_last_epoch = true;
                ++epoch;

                // Which season was active when this epoch died (see SeasonStatistics::extinctions
                // in shared_state.hpp) -- recorded against the *old* simulation/tick, before it is
                // replaced below, since that is the moment the population actually hit zero.
                if (dying_season.enabled) {
                    ++shared.state.season_stats[dying_index].extinctions;
                }

                auto fresh = make_demo();
                simulation = std::make_unique<Simulation>(std::move(fresh.simulation));
                colors = std::make_unique<LineageColorTracker>(fresh.lineage);
                lineage = std::make_unique<LineageTracker>(std::move(fresh.lineage));
                simulation->add_observer(*lineage);
                simulation->add_observer(*colors);

                shared.simulation = simulation.get();
                shared.lineage = lineage.get();
                shared.colors = colors.get();

                last_prune_tick = simulation->current_tick();
                last_save_tick = simulation->current_tick();

                // The new epoch hasn't ticked yet, so neither the old window's numbers nor a
                // partial delta across the epoch boundary would mean anything; show zero until
                // the first full window of the new epoch completes.
                rate_window_start_us = esp_timer_get_time();
                rate_window_ticks = 0;
                rate_window_tick_time_us = 0;
                rate_window_births_start = 0;
                rate_window_deaths_start = 0;
                rate_metrics = RateMetrics{};
                last_evolution_sample_us = rate_window_start_us;
                evolution_metrics = EvolutionMetrics{};
                season_births_start = 0;
                season_deaths_start = 0;
                season_light_start = 0;
                season_chemical_start = 0;
                // season_stats itself is deliberately NOT reset here -- it accumulates across
                // every epoch for the device's whole uptime, see SeasonStatistics.
                epoch_start_us = esp_timer_get_time();

                ESP_LOGI(Tag, "epoch %u ended at tick %llu (%llu births, peak population %llu); reseeded",
                         static_cast<unsigned>(epoch),
                         static_cast<unsigned long long>(last_epoch.ticks),
                         static_cast<unsigned long long>(last_epoch.statistics.births),
                         static_cast<unsigned long long>(last_epoch.statistics.peak_population));
#if CONFIG_DIGITAL_ECOSYSTEM_PERSIST_SNAPSHOTS
            } else if (simulation->current_tick() - last_save_tick >= CONFIG_DIGITAL_ECOSYSTEM_SNAPSHOT_INTERVAL_TICKS) {
                pending_save = make_snapshot(*simulation, *lineage);
                last_save_tick = simulation->current_tick();
#endif
            }

            const std::int64_t rate_now_us = esp_timer_get_time();
            if (rate_now_us - rate_window_start_us >= RateWindowUs) {
                const double window_seconds =
                    static_cast<double>(rate_now_us - rate_window_start_us) / 1'000'000.0;
                rate_metrics.achieved_ticks_per_second =
                    static_cast<double>(rate_window_ticks) / window_seconds;
                rate_metrics.average_tick_time_us = rate_window_ticks > 0
                    ? static_cast<double>(rate_window_tick_time_us) / static_cast<double>(rate_window_ticks)
                    : 0.0;
                rate_metrics.simulation_load_percent = std::min(
                    100.0, (static_cast<double>(rate_window_tick_time_us) / 1'000'000.0) / window_seconds * 100.0);

                const auto& live_stats = simulation->statistics();
                const std::uint64_t births_now = live_stats.births;
                const std::uint64_t deaths_now =
                                    live_stats.deaths_by_no_energy + live_stats.deaths_by_age + live_stats.deaths_by_thirst;
                rate_metrics.births_per_minute =
                    static_cast<double>(births_now - rate_window_births_start) / window_seconds * 60.0;
                rate_metrics.deaths_per_minute =
                    static_cast<double>(deaths_now - rate_window_deaths_start) / window_seconds * 60.0;

                rate_window_start_us = rate_now_us;
                rate_window_ticks = 0;
                rate_window_tick_time_us = 0;
                rate_window_births_start = births_now;
                rate_window_deaths_start = deaths_now;
            }

            if (rate_now_us - last_evolution_sample_us >= EvolutionIntervalUs) {
                evolution_metrics = compute_evolution_metrics(*simulation);
                last_evolution_sample_us = rate_now_us;

                // Folds this sample into whichever season is active right now (see
                // SeasonStatistics in shared_state.hpp). Written straight into shared.state
                // rather than a local accumulator since it must survive reseeds, and
                // publish_state() below never touches season_stats.
                const auto& season = simulation->config().season;
                if (season.enabled) {
                    const auto season_index = SeasonCycle(season.season_ticks, season.transition_ticks)
                        .state_at(simulation->current_tick()).index;
                    auto& bucket = shared.state.season_stats[season_index];

                    const auto& live_stats_now = simulation->statistics();
                    const auto deaths_total = live_stats_now.deaths_by_no_energy +
                        live_stats_now.deaths_by_age + live_stats_now.deaths_by_thirst;
                    const auto light_total =
                        live_stats_now.energy_harvested[static_cast<std::size_t>(ResourceType::Light)];
                    const auto chemical_total =
                        live_stats_now.energy_harvested[static_cast<std::size_t>(ResourceType::Chemical)];

                    ++bucket.samples;
                    bucket.population_sum += simulation->organisms().size();
                    bucket.energy_sum += evolution_metrics.average_energy;
                    bucket.diversity_sum += evolution_metrics.genetic_diversity_percent;
                    bucket.births += live_stats_now.births - season_births_start;
                    bucket.deaths += deaths_total - season_deaths_start;
                    bucket.light_harvested += light_total - season_light_start;
                    bucket.chemical_harvested += chemical_total - season_chemical_start;

                    season_births_start = live_stats_now.births;
                    season_deaths_start = deaths_total;
                    season_light_start = light_total;
                    season_chemical_start = chemical_total;
                }
            }

            const auto epoch_elapsed_ms =
                static_cast<std::uint64_t>(std::max<std::int64_t>(0, now_us - epoch_start_us) / 1000);
            publish_state(shared.state, *simulation, *colors, *lineage, paused, auto_paused, ticks_per_second,
                          rate_metrics, evolution_metrics, epoch, has_last_epoch, last_epoch, epoch_elapsed_ms);
        }

#if CONFIG_DIGITAL_ECOSYSTEM_PERSIST_SNAPSHOTS
        // Serializing to text and erasing/writing flash can take tens of milliseconds; doing it
        // here, after the lock above is released, keeps that off the simulation's and the web
        // server's critical path. Best-effort: a failed save is logged by the store and simply
        // tried again at the next interval.
        if (pending_save) {
            std::ostringstream out;
            write_snapshot(out, *pending_save);
            store.save(out.str());
        }
#endif

        // Appended on its own wall-clock cadence (see HistoryIntervalUs above), independent of
        // whether this iteration ticked at all; reads `simulation`/`lineage` directly rather than
        // through `shared` since this task is their only writer (see SimulationTaskArgs).
        if (args->history != nullptr && args->monitor != nullptr) {
            const std::int64_t history_now_us = esp_timer_get_time();
            if (history_now_us - last_history_sample_us >= HistoryIntervalUs) {
                const auto metrics = resource_monitor_copy(*args->monitor);
                HistorySample sample{};
                sample.uptime_s = static_cast<std::uint32_t>(metrics.uptime_us / 1'000'000);
                sample.free_heap_internal = static_cast<std::uint32_t>(metrics.free_heap_internal);
                sample.min_free_heap_internal = static_cast<std::uint32_t>(metrics.min_free_heap_internal);
                sample.largest_free_block_internal = static_cast<std::uint32_t>(metrics.largest_free_block_internal);
                sample.free_heap_psram = static_cast<std::uint32_t>(metrics.free_heap_psram);
                sample.population = static_cast<std::uint32_t>(simulation->organisms().size());
                sample.lineage_records = static_cast<std::uint32_t>(lineage->records().size());
                sample.chip_temperature_c = metrics.chip_temperature_c;
                history_buffer_push(*args->history, sample);
                last_history_sample_us = history_now_us;
            }
        }

        // A short sleep (instead of none) is what actually lets a waiting reader take the mutex.
        vTaskDelay(pdMS_TO_TICKS(behind ? 1 : 10));
    }
}
