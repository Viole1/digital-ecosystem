#include "simulation_task.hpp"

#include "analytics/lineage_color.hpp"
#include "analytics/lineage_tracker.hpp"
#include "experiments/scenarios.hpp"
#include "simulation/simulation.hpp"

#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <vector>

namespace {

constexpr const char* Tag = "simulation_task";

// Cap on the backlog of ticks owed to the requested rate. If ticks are slower than requested the
// simulation simply runs as fast as it can instead of building up an ever-growing debt.
constexpr float MaxTicksPerIteration = 64.0f;

// Longest the shared mutex is held for ticking in one go; see the comment at its use.
constexpr std::int64_t MaxLockHoldUs = 20'000;

// Lineage records and cached colors are otherwise kept for every organism ever born (about 17
// births/s at the default settings). Pruning them to the living population's family tree every
// this many ticks keeps memory bounded; between prunes at most a few hundred births accumulate.
constexpr std::uint64_t PruneIntervalTicks = 256;

void prune_history(const Simulation& simulation, LineageTracker& lineage, LineageColorTracker& colors) {
    std::vector<std::uint64_t> living;
    living.reserve(simulation.organisms().size());
    for (const auto& organism : simulation.organisms()) {
        living.push_back(organism.id);
    }
    lineage.retain_ancestry_of(living);
    colors.retain_only(living);
}

double energy_fraction(const World& world, ResourceType type) {
    const auto capacity = static_cast<double>(world.cells(type).size())
        * static_cast<double>(world.cell(type, {}).maximum_energy());
    return capacity > 0.0 ? static_cast<double>(world.total_energy(type)) / capacity : 0.0;
}

void publish_state(
    PublicState& state,
    const Simulation& simulation,
    const LineageColorTracker& colors,
    const LineageTracker& lineage,
    bool paused,
    bool auto_paused,
    int ticks_per_second
) {
    state.tick = simulation.current_tick();
    state.population = static_cast<std::uint32_t>(simulation.organisms().size());
    state.max_population = simulation.config().maximum_population;
    state.paused = paused;
    state.auto_paused = auto_paused;
    state.ticks_per_second = ticks_per_second;
    state.light_fraction = energy_fraction(simulation.world(), ResourceType::Light);
    state.chemical_fraction = energy_fraction(simulation.world(), ResourceType::Chemical);
    state.lineage_records = static_cast<std::uint32_t>(lineage.records().size());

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
            .color = colors.color_of(organism.id)
        };
    }
}

} // namespace

void simulation_task(void* arg) {
    auto* args = static_cast<SimulationTaskArgs*>(arg);
    SharedState& shared = *args->shared;

    auto demo = make_demo_snapshot(
        CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH,
        CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT,
        CONFIG_DIGITAL_ECOSYSTEM_MAX_POPULATION
    );
    Simulation simulation(std::move(demo.simulation));
    LineageColorTracker colors(demo.lineage);    // read before the records are moved below
    LineageTracker lineage(std::move(demo.lineage));
    simulation.add_observer(lineage);
    simulation.add_observer(colors);

    {
        SharedStateLock lock(shared);
        shared.simulation = &simulation;
        shared.lineage = &lineage;
        shared.colors = &colors;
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
    std::uint64_t last_prune_tick = simulation.current_tick();
    std::int64_t last_wake_us = esp_timer_get_time();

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
        {
            // Holds the mutex for the whole tick batch, not just the snapshot copy: anyone
            // reading `simulation`/`lineage`/`colors` directly (the organism detail endpoint)
            // must never observe them mid-tick. The batch is cut off after MaxLockHoldUs so that
            // readers (the WebSocket broadcast, REST handlers) are never starved when ticks are
            // slower than the requested rate; the remaining ticks run in the next iteration.
            SharedStateLock lock(shared);
            const std::int64_t lock_start_us = esp_timer_get_time();
            const auto out_of_time = [&] { return esp_timer_get_time() - lock_start_us >= MaxLockHoldUs; };

            try {
                while (forced_steps > 0 && !out_of_time()) {
                    simulation.tick();
                    --forced_steps;
                }
                while (tick_budget >= 1.0f && !out_of_time()) {
                    simulation.tick();
                    tick_budget -= 1.0f;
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
            }
            behind = forced_steps > 0 || tick_budget >= 1.0f;

            if (simulation.current_tick() - last_prune_tick >= PruneIntervalTicks) {
                prune_history(simulation, lineage, colors);
                last_prune_tick = simulation.current_tick();
            }

            publish_state(shared.state, simulation, colors, lineage, paused, auto_paused, ticks_per_second);
        }

        // A short sleep (instead of none) is what actually lets a waiting reader take the mutex.
        vTaskDelay(pdMS_TO_TICKS(behind ? 1 : 10));
    }
}
