#include "wifi_manager.hpp"

#include "sdkconfig.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace {

constexpr const char* Tag = "wifi_manager";

// Capped exponential backoff: 1s, 2s, 4s, ... up to 30s, then stays at 30s. Avoids hammering an
// access point that is genuinely down while still reconnecting promptly for a brief blip.
constexpr std::int64_t MinBackoffUs = 1'000'000;
constexpr std::int64_t MaxBackoffUs = 30'000'000;

std::atomic<bool> g_connected{false};
WifiManagerConfig g_config{};
esp_timer_handle_t g_reconnect_timer{};
int g_retry_count{0};

void schedule_reconnect() {
    const int shift = std::min(g_retry_count, 5);    // 1 << 5 == 32, already past the 30s cap
    const std::int64_t backoff = std::min(MinBackoffUs << shift, MaxBackoffUs);
    ++g_retry_count;
    ESP_LOGW(Tag, "WiFi disconnected, retrying in %lld ms", static_cast<long long>(backoff / 1000));
    esp_timer_stop(g_reconnect_timer);    // harmless if it was not running
    esp_timer_start_once(g_reconnect_timer, backoff);
}

void reconnect_timer_callback(void*) {
    esp_wifi_connect();
}

void event_handler(void* /*arg*/, esp_event_base_t base, std::int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const bool was_connected = g_connected.exchange(false);
        if (was_connected && g_config.on_disconnected) {
            g_config.on_disconnected(g_config.callback_ctx);
        }
        schedule_reconnect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        ESP_LOGI(Tag, "got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        g_retry_count = 0;
        g_connected.store(true);
        if (g_config.on_connected) {
            g_config.on_connected(g_config.callback_ctx);
        }
    }
}

} // namespace

void wifi_manager_start(const WifiManagerConfig& config) {
    g_config = config;

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(Tag, "NVS partition needs erasing (code %d), retrying once", ret);
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    const wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_config));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, nullptr));

    const esp_timer_create_args_t timer_args = {
        .callback = &reconnect_timer_callback,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "wifi_reconnect",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &g_reconnect_timer));

    wifi_config_t wifi_config{};
    std::snprintf(reinterpret_cast<char*>(wifi_config.sta.ssid), sizeof(wifi_config.sta.ssid),
                  "%s", CONFIG_DIGITAL_ECOSYSTEM_WIFI_SSID);
    std::snprintf(reinterpret_cast<char*>(wifi_config.sta.password), sizeof(wifi_config.sta.password),
                  "%s", CONFIG_DIGITAL_ECOSYSTEM_WIFI_PASSWORD);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    // Modem sleep (the default) holds frames until the next beacon, which stretched a WebSocket
    // broadcast to ~1 s per client; the board is USB/mains powered, so favour latency.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    ESP_LOGI(Tag, "connecting to SSID \"%s\"", CONFIG_DIGITAL_ECOSYSTEM_WIFI_SSID);
}

bool wifi_manager_is_connected() {
    return g_connected.load();
}
