#pragma once

// Starts a WiFi station using the SSID/password from Kconfig and keeps it connected forever,
// with a capped exponential backoff between retries -- an unattended device cannot "give up" on
// the network the way a one-shot example can. Connect/disconnect only ever affect the web server
// (started/stopped via the callbacks below); the simulation keeps running regardless of WiFi
// state, so the two are decoupled exactly like the pause queue decouples the web server from the
// simulation.
using WifiConnectedCallback = void (*)(void* ctx);
using WifiDisconnectedCallback = void (*)(void* ctx);

struct WifiManagerConfig {
    WifiConnectedCallback on_connected{nullptr};
    WifiDisconnectedCallback on_disconnected{nullptr};
    void* callback_ctx{nullptr};
};

// Initializes NVS (erasing and retrying once if the partition is corrupt or from an older NVS
// format -- a common first-boot/edge case on a freshly flashed device), netif and the default
// event loop, then starts the station. Returns once the first connection attempt has been issued;
// does not block waiting for an IP.
void wifi_manager_start(const WifiManagerConfig& config);

bool wifi_manager_is_connected();
