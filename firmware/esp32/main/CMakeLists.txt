idf_component_register(
    SRCS
        "app_main.cpp"
        "boot_guard.cpp"
        "control_queue.cpp"
        "history_buffer.cpp"
        "psram_new.cpp"
        "resource_monitor.cpp"
        "shared_state.cpp"
        "simulation_task.cpp"
        "snapshot_store.cpp"
        "web_server.cpp"
        "wifi_manager.cpp"
    INCLUDE_DIRS "."
    REQUIRES digital_ecosystem_core
    PRIV_REQUIRES
        esp_driver_tsens
        esp_event
        esp_http_server
        esp_netif
        esp_partition
        esp_psram
        esp_rom
        esp_timer
        esp_wifi
        nvs_flash
)

target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)

# httpd_uri_t has several optional bool fields (is_websocket, handle_ws_control_frames, ...); the
# designated initializers below only set what each route actually needs, which GCC's -Wextra (an
# error here) flags as -Wmissing-field-initializers even though the rest default to false/null.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
