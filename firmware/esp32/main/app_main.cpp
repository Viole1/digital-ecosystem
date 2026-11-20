// Digital Ecosystem firmware for ESP32-S3 (N16R8).
//
// Two independent halves on two independent cores:
//   - Core 1: simulation_task alone -- it never includes or calls anything from WiFi/httpd.
//   - Core 0: WiFi, the HTTP/WebSocket server and the memory guard.
// The only channels between them are `g_shared` (read-mostly, mutex-protected snapshot, see
// shared_state.hpp) and `g_control_queue` (one-way commands INTO the simulation, see
// control_queue.hpp). Pausing from the web UI, or from the memory guard, only ever enqueues a
// command; the simulation task is the one that decides when to actually apply it.
#include "control_queue.hpp"
#include "history_buffer.hpp"
#include "resource_monitor.hpp"
#include "shared_state.hpp"
#include "simulation_task.hpp"
#include "web_server.hpp"
#include "wifi_manager.hpp"

#include "sdkconfig.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr const char* Tag = "app_main";

SharedState g_shared{};
ResourceMonitor g_monitor{};
HistoryBuffer g_history{};
QueueHandle_t g_control_queue{};
TaskHandle_t g_simulation_task_handle{};

void on_wifi_connected(void*) {
    const WebServerDeps deps{ &g_shared, &g_monitor, &g_history, g_control_queue };
    web_server_start(deps);
}

void on_wifi_disconnected(void*) {
    // The simulation is completely unaffected: only the web server (and, through it, remote
    // visibility/control) goes away until WiFi reconnects.
    web_server_stop();
}

} // namespace

extern "C" void app_main() {
    ESP_LOGI(Tag, "Digital Ecosystem starting");

    shared_state_init(g_shared);
    resource_monitor_init(g_monitor);
    history_buffer_init(g_history, CONFIG_DIGITAL_ECOSYSTEM_HISTORY_CAPACITY);
    g_control_queue = create_control_queue();

    static SimulationTaskArgs sim_args{ &g_shared, g_control_queue, &g_monitor, &g_history };
    xTaskCreatePinnedToCore(
        simulation_task, "simulation", 8192, &sim_args,
        /*priority=*/5, &g_simulation_task_handle, /*core=*/1
    );

    static MemoryGuardArgs guard_args{ &g_monitor, g_control_queue, g_simulation_task_handle };
    xTaskCreatePinnedToCore(memory_guard_task, "mem_guard", 4096, &guard_args, /*priority=*/4, nullptr, /*core=*/0);

    xTaskCreatePinnedToCore(web_server_broadcast_task, "ws_broadcast", 4096, nullptr, /*priority=*/3, nullptr, /*core=*/0);

    const WifiManagerConfig wifi_config{
        .on_connected = &on_wifi_connected,
        .on_disconnected = &on_wifi_disconnected,
        .callback_ctx = nullptr,
    };
    wifi_manager_start(wifi_config);

    ESP_LOGI(Tag, "setup complete; simulation runs regardless of WiFi/web server state");
}
