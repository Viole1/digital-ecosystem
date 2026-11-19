#pragma once

#include "control_queue.hpp"
#include "shared_state.hpp"

// FreeRTOS task entry point (see app_main.cpp for how it is created and pinned to a core).
// Owns the Simulation/LineageTracker/LineageColorTracker for the lifetime of the firmware,
// applies queued ControlCommands, ticks at the configured rate, and republishes a PublicState
// snapshot into `shared` every loop iteration. Never touches WiFi or the HTTP server: it only
// knows about `shared` (for publishing) and `control_queue` (for commands), exactly the minimal
// coupling needed to add a web server later without the simulation knowing it exists.
struct SimulationTaskArgs {
    SharedState* shared;
    QueueHandle_t control_queue;
};

void simulation_task(void* arg);
