#pragma once

#include "control_queue.hpp"
#include "history_buffer.hpp"
#include "resource_monitor.hpp"
#include "shared_state.hpp"

// FreeRTOS task entry point (see app_main.cpp for how it is created and pinned to a core).
// Owns the Simulation/LineageTracker/LineageColorTracker for the lifetime of the firmware,
// applies queued ControlCommands, ticks at the configured rate, and republishes a PublicState
// snapshot into `shared` every loop iteration. Never touches WiFi or the HTTP server: it only
// knows about `shared` (for publishing), `control_queue` (for commands), `monitor` (read-only, to
// fold heap/temperature readings into history samples) and `history` (append-only) -- exactly the
// minimal coupling needed to add a web server later without the simulation knowing it exists.
struct SimulationTaskArgs {
    SharedState* shared;
    QueueHandle_t control_queue;
    ResourceMonitor* monitor;
    HistoryBuffer* history;
};

void simulation_task(void* arg);
