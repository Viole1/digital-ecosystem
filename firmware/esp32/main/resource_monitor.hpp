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
    bool heap_guard_engaged{false};    // true while the guard is forcing an auto-pause
    // NaN if the sensor could not be read (e.g. install failed); see resource_monitor.cpp.
    float chip_temperature_c{0.0f};
};

struct ResourceMonitor {
    SemaphoreHandle_t mutex{};
    ResourceMetrics metrics{};
};

void resource_monitor_init(ResourceMonitor& monitor);
ResourceMetrics resource_monitor_copy(ResourceMonitor& monitor);

struct MemoryGuardArgs {
    ResourceMonitor* monitor;
    QueueHandle_t control_queue;
    // May be nullptr for a short window at startup (set once the simulation task has subscribed
    // to the watchdog); the guard simply reports zero stack headroom until then.
    TaskHandle_t simulation_task_handle;
};

// Periodic task (see app_main.cpp for placement): samples heap/task/WiFi state, auto-pauses the
// simulation via the control queue when internal heap gets critically low (with hysteresis so it
// does not flap), and auto-resumes once it recovers. Never touches the Simulation object itself --
// only ever sends ControlCommand::AutoPause/AutoResume, exactly like a manual pause would.
void memory_guard_task(void* arg);
