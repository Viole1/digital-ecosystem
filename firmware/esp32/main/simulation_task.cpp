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

namespace {

constexpr const char* Tag = "simulation_task";

// Maximum ticks processed in one loop iteration. Bounds how long the shared mutex (and therefore
// any waiting HTTP handler) can be held in one go, even if the task was starved for a while and
// tick_budget built up a large backlog; the rest is simply caught up over following iterations.
constexpr float MaxTicksPerIteration = 64.0f;

double energy_fraction(const World& world, ResourceType type) {
    const auto capacity = static_cast<double>(world.cells(type).size())
        * static_cast<double>(world.cell(type, {}).maximum_energy());
    return capacity > 0.0 ? static_cast<double>(world.total_energy(type)) / capacity : 0.0;
}

void publish_state(
    PublicState& state,
    const Simulation& simulation,
    const LineageColorTracker& colors,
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

        {
            // Holds the mutex for the whole tick batch, not just the snapshot copy: anyone
            // reading `simulation`/`lineage`/`colors` directly (the organism detail endpoint)
            // must never observe them mid-tick, and a tick batch is always short (see
            // MaxTicksPerIteration) so this never stalls a reader for long.
            SharedStateLock lock(shared);

            try {
                while (forced_steps > 0) {
                    simulation.tick();
                    --forced_steps;
                }
                for (; tick_budget >= 1.0f; tick_budget -= 1.0f) {
                    simulation.tick();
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

            publish_state(shared.state, simulation, colors, paused, auto_paused, ticks_per_second);
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
