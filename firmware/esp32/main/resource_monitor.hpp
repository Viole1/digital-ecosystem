#pragma once

#include "control_queue.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <cstddef>
#include <cstdint>

// ESP32 resource usage, refreshed once a second by memory_guard_task. Plain data, same
// copy-under-mutex pattern as PublicState: cheap and bounded to read from any task.
struct ResourceMetrics {
    std::int64_t uptime_us{};
    std::size_t free_heap_internal{};
    std::size_t min_free_heap_internal{};    // lowest ever seen, i.e. the worst case so far
    std::size_t largest_free_block_internal{};
    std::size_t free_heap_psram{};
    std::size_t min_free_heap_psram{};
    std::uint32_t task_count{};
    // uxTaskGetStackHighWaterMark()'s native unit on the ESP-IDF FreeRTOS port, effectively bytes.
    std::uint32_t simulation_task_stack_headroom{};
    bool wifi_connected{false};
    int wifi_rssi{0};
    bool heap_guard_engaged{false};    // true while the guard is forcing an auto-pause for heap
    bool temp_guard_engaged{false};    // true while the guard is forcing an auto-pause for heat
    // NaN if the sensor could not be read (e.g. install failed); see resource_monitor.cpp.
    float chip_temperature_c{0.0f};

    // WebSocket broadcast health (see web_server_broadcast_task), refreshed once per broadcast
    // cycle instead of once a second like the fields above. ws_last_send_duration_us is wall-clock
    // time spent inside the send loop for one cycle (every connected client, sequentially) -- not
    // JSON building, which doesn't depend on the broadcast interval. The two counters are
    // cumulative since boot so the frontend/a developer can derive a drop rate (dropped / attempted)
    // over any window instead of only ever seeing the latest instant.
    std::uint32_t ws_frames_attempted{};
    std::uint32_t ws_frames_dropped{};    // httpd_ws_send_frame_async() returned anything but ESP_OK
    std::uint32_t ws_last_send_duration_us{};
};

struct ResourceMonitor {
    SemaphoreHandle_t mutex{};
    ResourceMetrics metrics{};
};

void resource_monitor_init(ResourceMonitor& monitor);
ResourceMetrics resource_monitor_copy(ResourceMonitor& monitor);

// Called once per broadcast cycle by web_server_broadcast_task, after it has sent (or tried to
// send) a frame to every currently connected client. Kept here rather than done inline in
// web_server.cpp so the monitor's mutex stays private to this module, same as every other writer.
void resource_monitor_record_broadcast(
    ResourceMonitor& monitor, std::uint32_t send_duration_us, std::uint32_t attempted, std::uint32_t dropped);

struct MemoryGuardArgs {
    ResourceMonitor* monitor;
    QueueHandle_t control_queue;
    // May be nullptr for a short window at startup (set once the simulation task has subscribed
    // to the watchdog); the guard simply reports zero stack headroom until then.
    TaskHandle_t simulation_task_handle;
};

// Periodic task (see app_main.cpp for placement): samples heap/task/WiFi/temperature state,
// auto-pauses the simulation via the control queue when internal heap gets critically low or the
// chip gets critically hot (with hysteresis so neither flaps), and auto-resumes once both
// recover. Never touches the Simulation object itself -- only ever sends
// ControlCommand::AutoPause/AutoResume, exactly like a manual pause would.
void memory_guard_task(void* arg);
