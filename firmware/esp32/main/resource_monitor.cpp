#include "resource_monitor.hpp"

#include "sdkconfig.h"

#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include <cmath>

namespace {

constexpr const char* Tag = "memory_guard";

class MonitorLock {
public:
    explicit MonitorLock(ResourceMonitor& monitor) : mutex_(monitor.mutex) {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~MonitorLock() { xSemaphoreGive(mutex_); }
    MonitorLock(const MonitorLock&) = delete;
    MonitorLock& operator=(const MonitorLock&) = delete;

private:
    SemaphoreHandle_t mutex_;
};

// Installed once by resource_monitor_init() and read once a second by memory_guard_task; nullptr
// if installation failed (e.g. already claimed by something else), in which case readings are
// simply skipped and the metric stays at its NaN default -- never fatal to the simulation.
temperature_sensor_handle_t g_temperature_sensor{nullptr};

} // namespace

void resource_monitor_init(ResourceMonitor& monitor) {
    monitor.mutex = xSemaphoreCreateMutex();
    monitor.metrics = ResourceMetrics{};
    monitor.metrics.chip_temperature_c = std::nanf("");

    // 10-80 degC covers normal indoor operation with margin and lands in the sensor's most
    // accurate predefined range (error < 1 degC); see docs/esp32-autonomy.md for measured values.
    const temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&config, &g_temperature_sensor) != ESP_OK) {
        ESP_LOGW(Tag, "temperature sensor install failed; chip_temperature_c will stay unavailable");
        g_temperature_sensor = nullptr;
        return;
    }
    if (temperature_sensor_enable(g_temperature_sensor) != ESP_OK) {
        ESP_LOGW(Tag, "temperature sensor enable failed; chip_temperature_c will stay unavailable");
        temperature_sensor_uninstall(g_temperature_sensor);
        g_temperature_sensor = nullptr;
    }
}

ResourceMetrics resource_monitor_copy(ResourceMonitor& monitor) {
    MonitorLock lock(monitor);
    return monitor.metrics;
}

void resource_monitor_record_broadcast(
    ResourceMonitor& monitor, std::uint32_t send_duration_us, std::uint32_t attempted, std::uint32_t dropped) {
    MonitorLock lock(monitor);
    monitor.metrics.ws_last_send_duration_us = send_duration_us;
    monitor.metrics.ws_frames_attempted += attempted;
    monitor.metrics.ws_frames_dropped += dropped;
}

void memory_guard_task(void* arg) {
    auto* args = static_cast<MemoryGuardArgs*>(arg);
    bool heap_guard_engaged = false;
    bool temp_guard_engaged = false;
    // Tracks what was last actually sent to the simulation task, so that two independent guards
    // (heap and temperature) sharing the same AutoPause/AutoResume signal never fight each other:
    // a resume is only sent once *both* guards have cleared, not as soon as either one does.
    bool guard_paused_sent = false;

    constexpr std::size_t WarningBytes = static_cast<std::size_t>(CONFIG_DIGITAL_ECOSYSTEM_HEAP_WARNING_KB) * 1024;
    constexpr std::size_t CriticalBytes = static_cast<std::size_t>(CONFIG_DIGITAL_ECOSYSTEM_HEAP_CRITICAL_KB) * 1024;
    constexpr std::size_t RecoverBytes = static_cast<std::size_t>(CONFIG_DIGITAL_ECOSYSTEM_HEAP_RECOVER_KB) * 1024;
    static_assert(RecoverBytes > CriticalBytes,
                  "the recovery threshold must be above the critical one, or the guard would flap");

    constexpr float TempWarningC = static_cast<float>(CONFIG_DIGITAL_ECOSYSTEM_TEMP_WARNING_C);
    constexpr float TempCriticalC = static_cast<float>(CONFIG_DIGITAL_ECOSYSTEM_TEMP_CRITICAL_C);
    constexpr float TempRecoverC = static_cast<float>(CONFIG_DIGITAL_ECOSYSTEM_TEMP_RECOVER_C);
    static_assert(TempRecoverC < TempCriticalC,
                  "the recovery threshold must be below the critical one, or the guard would flap");

    while (true) {
        const auto free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);

        if (!heap_guard_engaged && free_internal < CriticalBytes) {
            ESP_LOGE(Tag, "internal heap critical: %u bytes free -- auto-pausing the simulation",
                     static_cast<unsigned>(free_internal));
            heap_guard_engaged = true;
        } else if (heap_guard_engaged && free_internal > RecoverBytes) {
            ESP_LOGW(Tag, "internal heap recovered: %u bytes free", static_cast<unsigned>(free_internal));
            heap_guard_engaged = false;
        } else if (!heap_guard_engaged && free_internal < WarningBytes) {
            ESP_LOGW(Tag, "internal heap low: %u bytes free", static_cast<unsigned>(free_internal));
        }

        wifi_ap_record_t ap_info{};
        const bool wifi_ok = esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK;

        float temperature_c = std::nanf("");
        if (g_temperature_sensor != nullptr) {
            temperature_sensor_get_celsius(g_temperature_sensor, &temperature_c);
        }

        // A NaN/unreadable temperature never engages or blocks recovery of this guard -- hardware
        // that cannot measure its own temperature should degrade to "no thermal protection", not
        // "permanently paused". Only an actual reading above the threshold counts.
        if (!temp_guard_engaged && temperature_c > TempCriticalC) {
            ESP_LOGE(Tag, "chip temperature critical: %.1f degC -- auto-pausing the simulation",
                     static_cast<double>(temperature_c));
            temp_guard_engaged = true;
        } else if (temp_guard_engaged && temperature_c < TempRecoverC) {
            ESP_LOGW(Tag, "chip temperature recovered: %.1f degC", static_cast<double>(temperature_c));
            temp_guard_engaged = false;
        } else if (!temp_guard_engaged && temperature_c > TempWarningC) {
            ESP_LOGW(Tag, "chip temperature high: %.1f degC", static_cast<double>(temperature_c));
        }

        const bool should_be_paused = heap_guard_engaged || temp_guard_engaged;
        if (should_be_paused != guard_paused_sent) {
            send_control(args->control_queue,
                         ControlMessage{ should_be_paused ? ControlCommand::AutoPause : ControlCommand::AutoResume, 0 });
            guard_paused_sent = should_be_paused;
        }

        {
            MonitorLock lock(*args->monitor);
            auto& metrics = args->monitor->metrics;
            metrics.uptime_us = esp_timer_get_time();
            metrics.free_heap_internal = free_internal;
            metrics.min_free_heap_internal = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
            metrics.largest_free_block_internal = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
            metrics.free_heap_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            metrics.min_free_heap_psram = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
            metrics.task_count = uxTaskGetNumberOfTasks();
            metrics.simulation_task_stack_headroom = args->simulation_task_handle
                ? static_cast<std::uint32_t>(uxTaskGetStackHighWaterMark(args->simulation_task_handle))
                : 0;
            metrics.wifi_connected = wifi_ok;
            metrics.wifi_rssi = wifi_ok ? ap_info.rssi : 0;
            metrics.heap_guard_engaged = heap_guard_engaged;
            metrics.temp_guard_engaged = temp_guard_engaged;
            metrics.chip_temperature_c = temperature_c;
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

