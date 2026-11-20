#pragma once

#include "control_queue.hpp"
#include "history_buffer.hpp"
#include "resource_monitor.hpp"
#include "shared_state.hpp"

// Everything the web server needs. It only ever reads `shared`/`history` (through their mutexes)
// and writes to `control_queue`; it never reaches into the Simulation other than through those
// channels, so the simulation stays fully unaware that a web server exists. Runs on its own core
// from the simulation task, see app_main.cpp.
struct WebServerDeps {
    SharedState* shared;
    ResourceMonitor* monitor;
    HistoryBuffer* history;
    QueueHandle_t control_queue;
};

// Routes (all relative to the device's IP):
//   GET  /api/state            -- population/tick/paused/organisms (see shared_state.hpp)
//   GET  /api/metrics          -- ESP32 resource usage (see resource_monitor.hpp)
//   GET  /api/history          -- long-term memory/population trend (see history_buffer.hpp)
//   GET  /api/organism?id=NN   -- full genome disassembly + mutation history (text/plain)
//   POST /api/control          -- {"action":"pause"|"resume"|"step"|"speed","value":N}
//   GET  /ws                   -- WebSocket; the client receives the same JSON as /api/state
//                                  every CONFIG_DIGITAL_ECOSYSTEM_BROADCAST_INTERVAL_MS
//
// Returns false (and logs) if httpd_start fails -- e.g. because memory is tight right now. That
// is treated as "no web server for now", not a fatal error: the simulation must keep running
// either way. Safe to call again (after web_server_stop()) once WiFi reconnects.
bool web_server_start(const WebServerDeps& deps);
void web_server_stop();

// Own periodic task: pushes a fresh /api/state snapshot to every connected WebSocket client.
// A no-op whenever the server is stopped or nobody is connected.
void web_server_broadcast_task(void* arg);
