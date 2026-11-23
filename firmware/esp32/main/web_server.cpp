#include "web_server.hpp"

#include "analytics/lineage_tracker.hpp"
#include "analytics/organism_inspector.hpp"
#include "core/season_cycle.hpp"
#include "simulation/simulation.hpp"

#include "sdkconfig.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "lwip/sockets.h"

namespace {

constexpr const char* Tag = "web_server";

httpd_handle_t g_server{nullptr};
WebServerDeps g_deps{};

// --- A small, fixed-schema JSON writer/reader. ---
// The control body and the state/metrics responses are entirely our own, small, flat schemas, so
// a hand-rolled scan avoids pulling a JSON library (and its managed-component download) in for
// about a dozen fields.

// energy_harvested is indexed by ResourceType (Light, Chemical, Organic, Water -- for water it is
// the hydration drunk), same order as the *_fraction fields in build_state_json. Shared by the live, still-growing
// statistics (PublicState::statistics) and the frozen statistics of an epoch that just ended
// (EpochSummary::statistics) -- both are the same SimulationStatistics shape.
std::string build_statistics_json(const SimulationStatistics& s) {
    char buf[900];
    std::snprintf(buf, sizeof(buf),
        "{\"births\":%llu,\"mutated_births\":%llu,\"deaths_by_no_energy\":%llu,"
        "\"deaths_by_age\":%llu,\"deaths_by_predation\":%llu,\"deaths_by_reproduction\":%llu,"
        "\"deaths_by_thirst\":%llu,\"organic_deposited\":%llu,"
        "\"vm_errors\":%llu,\"kills\":%llu,\"energy_stolen\":%llu,"
        "\"max_generation_reached\":%llu,\"peak_population\":%llu,\"energy_harvested\":[%llu,%llu,%llu,%llu],"
        "\"dead_lifespan_sum\":%llu,\"dead_offspring_sum\":%llu}",
        static_cast<unsigned long long>(s.births),
        static_cast<unsigned long long>(s.mutated_births),
        static_cast<unsigned long long>(s.deaths_by_no_energy),
        static_cast<unsigned long long>(s.deaths_by_age),
        static_cast<unsigned long long>(s.deaths_by_predation),
        static_cast<unsigned long long>(s.deaths_by_reproduction),
        static_cast<unsigned long long>(s.deaths_by_thirst),
        static_cast<unsigned long long>(s.organic_deposited),
        static_cast<unsigned long long>(s.vm_errors),
        static_cast<unsigned long long>(s.kills),
        static_cast<unsigned long long>(s.energy_stolen),
        static_cast<unsigned long long>(s.max_generation_reached),
        static_cast<unsigned long long>(s.peak_population),
        static_cast<unsigned long long>(s.energy_harvested[0]),
        static_cast<unsigned long long>(s.energy_harvested[1]),
        static_cast<unsigned long long>(s.energy_harvested[2]),
        static_cast<unsigned long long>(s.energy_harvested[3]),
        static_cast<unsigned long long>(s.dead_lifespan_sum),
        static_cast<unsigned long long>(s.dead_offspring_sum));
    return buf;
}

std::string build_epoch_json(const EpochSummary& epoch) {
    const auto season_name = epoch.season_enabled ? Seasons[epoch.season_index].name : "";
    return "{\"ticks\":" + std::to_string(epoch.ticks)
        + ",\"duration_ms\":" + std::to_string(epoch.duration_ms)
        + ",\"season_enabled\":" + (epoch.season_enabled ? "true" : "false")
        + ",\"season_name\":\"" + season_name + "\",\"statistics\":"
        + build_statistics_json(epoch.statistics) + "}";
}

// One entry per named season (see SeasonStatistics in shared_state.hpp), in season_index order:
// spring, summer, autumn, winter. Raw sums rather than pre-divided rates -- the frontend derives
// births/minute, average population, etc. from `samples` itself, keeping the device side a dumb
// accumulator with nothing to get wrong about units.
std::string build_season_stats_json(const std::array<SeasonStatistics, 4>& stats) {
    std::string json = "[";
    char buf[288];
    for (std::size_t i = 0; i < stats.size(); ++i) {
        const auto& s = stats[i];
        std::snprintf(buf, sizeof(buf),
            "%s{\"samples\":%llu,\"population_sum\":%llu,\"energy_sum\":%.1f,"
            "\"diversity_sum\":%.1f,\"births\":%llu,\"deaths\":%llu,"
            "\"light_harvested\":%llu,\"chemical_harvested\":%llu,\"extinctions\":%u}",
            i == 0 ? "" : ",",
            static_cast<unsigned long long>(s.samples),
            static_cast<unsigned long long>(s.population_sum),
            s.energy_sum, s.diversity_sum,
            static_cast<unsigned long long>(s.births),
            static_cast<unsigned long long>(s.deaths),
            static_cast<unsigned long long>(s.light_harvested),
            static_cast<unsigned long long>(s.chemical_harvested),
            static_cast<unsigned>(s.extinctions));
        json += buf;
    }
    json += ']';
    return json;
}

// Appends a flat JSON array of small integers (0..255 here). Built incrementally with snprintf
// rather than one giant format string: WorldCellCount depends on Kconfig's world size, so the
// array can't be sized into a fixed-format buf like the rest of build_state_json() is.
void append_byte_array_json(std::string& json, const std::array<std::uint8_t, WorldCellCount>& cells) {
    json += '[';
    char buf[4];
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i != 0) {
            json += ',';
        }
        std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(cells[i]));
        json += buf;
    }
    json += ']';
}

std::string build_state_json(const PublicState& state) {
    std::string json;
    json.reserve(768 + state.organism_count * 104 + WorldCellCount * 20 + 1100);
    char buf[640];

    std::snprintf(buf, sizeof(buf),
        "{\"tick\":%llu,\"population\":%u,\"max_population\":%u,\"paused\":%s,\"auto_paused\":%s,"
        "\"ticks_per_second\":%d,\"light_fraction\":%.4f,\"chemical_fraction\":%.4f,"
        "\"water_fraction\":%.4f,\"organic_fraction\":%.4f,"
        "\"lineage_records\":%u,\"world_width\":%d,\"world_height\":%d,"
        "\"achieved_ticks_per_second\":%.2f,\"average_tick_time_us\":%.1f,"
        "\"simulation_load_percent\":%.1f,\"births_per_minute\":%.2f,\"deaths_per_minute\":%.2f,"
        "\"average_generation\":%.2f,\"average_energy\":%.1f,\"genetic_diversity_percent\":%.1f,"
        "\"unique_genome_count\":%u",
        static_cast<unsigned long long>(state.tick), static_cast<unsigned>(state.population),
        static_cast<unsigned>(state.max_population),
        state.paused ? "true" : "false", state.auto_paused ? "true" : "false",
        state.ticks_per_second, state.light_fraction, state.chemical_fraction,
        state.water_fraction, state.organic_fraction,
        static_cast<unsigned>(state.lineage_records),
        CONFIG_DIGITAL_ECOSYSTEM_WORLD_WIDTH, CONFIG_DIGITAL_ECOSYSTEM_WORLD_HEIGHT,
        state.achieved_ticks_per_second, state.average_tick_time_us, state.simulation_load_percent,
        state.births_per_minute, state.deaths_per_minute,
        state.average_generation, state.average_energy, state.genetic_diversity_percent,
        static_cast<unsigned>(state.unique_genome_count));
    json += buf;

    const auto& season_name = state.season_enabled ? Seasons[state.season_index].name : "";
    std::snprintf(buf, sizeof(buf),
        ",\"season_enabled\":%s,\"season_index\":%u,\"season_name\":\"%s\",\"season_progress\":%.4f",
        state.season_enabled ? "true" : "false", static_cast<unsigned>(state.season_index),
        season_name, state.season_progress);
    json += buf;

    json += ",\"light_energy\":";
    append_byte_array_json(json, state.light_energy);
    json += ",\"chemical_energy\":";
    append_byte_array_json(json, state.chemical_energy);
    json += ",\"water_level\":";
    append_byte_array_json(json, state.water_level);
    json += ",\"organic_level\":";
    append_byte_array_json(json, state.organic_level);
    json += ",\"biome\":";
    append_byte_array_json(json, state.biome);
    json += ",\"statistics\":";
    json += build_statistics_json(state.statistics);
    json += ",\"season_stats\":";
    json += build_season_stats_json(state.season_stats);

    std::snprintf(buf, sizeof(buf), ",\"epoch\":%u,\"epoch_elapsed_ms\":%llu,\"last_epoch\":",
        static_cast<unsigned>(state.epoch), static_cast<unsigned long long>(state.epoch_elapsed_ms));
    json += buf;
    json += state.has_last_epoch ? build_epoch_json(state.last_epoch) : "null";
    json += ",\"organisms\":[";

    for (std::size_t i = 0; i < state.organism_count; ++i) {
        const auto& organism = state.organisms[i];
        std::snprintf(buf, sizeof(buf),
            "%s{\"id\":%llu,\"parent_id\":%llu,\"x\":%u,\"y\":%u,\"energy\":%u,\"age\":%u,"
            "\"generation\":%u,\"hydration\":%u,\"color\":\"#%02x%02x%02x\"}",
            i == 0 ? "" : ",",
            static_cast<unsigned long long>(organism.id), static_cast<unsigned long long>(organism.parent_id),
            static_cast<unsigned>(organism.x), static_cast<unsigned>(organism.y),
            static_cast<unsigned>(organism.energy), static_cast<unsigned>(organism.age),
            static_cast<unsigned>(organism.generation), static_cast<unsigned>(organism.hydration),
            organism.color.r, organism.color.g, organism.color.b);
        json += buf;
    }
    json += "]}";
    return json;
}

// JSON has no NaN literal, so an unreadable sensor (see resource_monitor.cpp) is reported as
// null rather than a string the frontend would have to special-case.
std::string format_temperature(float celsius) {
    if (std::isnan(celsius)) {
        return "null";
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.1f", celsius);
    return buf;
}

std::string build_metrics_json(const ResourceMetrics& metrics) {
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "{\"uptime_ms\":%lld,\"free_heap_internal\":%u,\"min_free_heap_internal\":%u,"
        "\"largest_free_block_internal\":%u,"
        "\"free_heap_psram\":%u,\"min_free_heap_psram\":%u,\"task_count\":%u,"
        "\"simulation_task_stack_headroom\":%u,\"wifi_connected\":%s,\"wifi_rssi\":%d,"
        "\"heap_guard_engaged\":%s,\"temp_guard_engaged\":%s,\"chip_temperature_c\":%s,"
        "\"ws_frames_attempted\":%u,\"ws_frames_dropped\":%u,\"ws_last_send_duration_us\":%u}",
        static_cast<long long>(metrics.uptime_us / 1000),
        static_cast<unsigned>(metrics.free_heap_internal), static_cast<unsigned>(metrics.min_free_heap_internal),
        static_cast<unsigned>(metrics.largest_free_block_internal),
        static_cast<unsigned>(metrics.free_heap_psram), static_cast<unsigned>(metrics.min_free_heap_psram),
        static_cast<unsigned>(metrics.task_count), static_cast<unsigned>(metrics.simulation_task_stack_headroom),
        metrics.wifi_connected ? "true" : "false", metrics.wifi_rssi,
        metrics.heap_guard_engaged ? "true" : "false",
        metrics.temp_guard_engaged ? "true" : "false",
        format_temperature(metrics.chip_temperature_c).c_str(),
        static_cast<unsigned>(metrics.ws_frames_attempted), static_cast<unsigned>(metrics.ws_frames_dropped),
        static_cast<unsigned>(metrics.ws_last_send_duration_us));
    return buf;
}

// Chronological samples from the on-device ring buffer (see history_buffer.hpp) -- the long-term
// trend survives a closed browser tab, unlike a frontend-only history. Built fresh on every
// request rather than cached, since it is only fetched occasionally, not on every broadcast.
std::string build_history_json(HistoryBuffer& history) {
    const auto samples = history_buffer_copy_all(history);
    std::string json;
    json.reserve(64 + samples.size() * 160);

    char buf[256];
    std::snprintf(buf, sizeof(buf), "{\"interval_s\":%d,\"capacity\":%u,\"samples\":[",
        CONFIG_DIGITAL_ECOSYSTEM_HISTORY_INTERVAL_S, static_cast<unsigned>(history.capacity));
    json += buf;

    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& sample = samples[i];
        std::snprintf(buf, sizeof(buf),
            "%s{\"uptime_s\":%u,\"free_heap_internal\":%u,\"min_free_heap_internal\":%u,"
            "\"largest_free_block_internal\":%u,\"free_heap_psram\":%u,\"population\":%u,"
            "\"lineage_records\":%u,\"chip_temperature_c\":%s}",
            i == 0 ? "" : ",",
            static_cast<unsigned>(sample.uptime_s), static_cast<unsigned>(sample.free_heap_internal),
            static_cast<unsigned>(sample.min_free_heap_internal),
            static_cast<unsigned>(sample.largest_free_block_internal),
            static_cast<unsigned>(sample.free_heap_psram), static_cast<unsigned>(sample.population),
            static_cast<unsigned>(sample.lineage_records),
            format_temperature(sample.chip_temperature_c).c_str());
        json += buf;
    }
    json += "]}";
    return json;
}

// Finds `"key"` followed by `:` then a quoted string value. Returns false if the key is missing or
// malformed; never reads past `body`'s end.
bool extract_json_string(const std::string& body, const char* key, std::string& out) {
    const std::string needle = std::string("\"") + key + "\"";
    auto pos = body.find(needle);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    pos = body.find('"', pos);
    if (pos == std::string::npos) return false;
    const auto end = body.find('"', pos + 1);
    if (end == std::string::npos) return false;
    out = body.substr(pos + 1, end - pos - 1);
    return true;
}

bool extract_json_int(const std::string& body, const char* key, int& out) {
    const std::string needle = std::string("\"") + key + "\"";
    auto pos = body.find(needle);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos]))) ++pos;
    char* end = nullptr;
    const long value = std::strtol(body.c_str() + pos, &end, 10);
    if (end == body.c_str() + pos) return false;
    out = static_cast<int>(value);
    return true;
}

// --- WebSocket clients ---

// A WebSocket frame goes out as a small header write followed by the payload; with Nagle enabled
// the payload waits for the client's delayed ACK of the header (~200 ms per frame per client).
esp_err_t enable_tcp_nodelay(httpd_handle_t /*server*/, int socket_fd) {
    const int enable = 1;
    setsockopt(socket_fd, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable));
    return ESP_OK;
}

// Upper bound on simultaneously open sockets (WebSocket viewers plus a few for plain REST calls).
constexpr std::size_t MaxWsClients = 4;
constexpr std::size_t MaxOpenSockets = MaxWsClients + 2;

// Since ESP-IDF 6 the URI handler is no longer invoked for the WebSocket handshake itself, so
// subscribers can't be registered there. Instead the server's own socket list is asked who has
// completed a handshake; the server also forgets closed sockets by itself.
std::size_t collect_ws_clients(httpd_handle_t server, std::array<int, MaxOpenSockets>& fds) {
    std::array<int, MaxOpenSockets> all{};
    std::size_t total = all.size();
    if (httpd_get_client_list(server, &total, all.data()) != ESP_OK) {
        return 0;
    }
    std::size_t count = 0;
    for (std::size_t i = 0; i < total; ++i) {
        if (httpd_ws_get_fd_info(server, all[i]) == HTTPD_WS_CLIENT_WEBSOCKET) {
            fds[count++] = all[i];
        }
    }
    return count;
}

// --- REST handlers ---

// The frontend is served from another origin (a dev server or a file on the PC), so every REST
// response, errors included, must carry CORS headers or the browser hides the body from the page.
void add_cors_headers(httpd_req_t* req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
}

// httpd_resp_send_err() ignores headers set beforehand, so errors are sent by hand.
esp_err_t send_error(httpd_req_t* req, const char* status, const char* message) {
    add_cors_headers(req);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, message);
}

esp_err_t cors_preflight_handler(httpd_req_t* req) {
    add_cors_headers(req);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Private-Network", "true");
    httpd_resp_set_hdr(req, "Access-Control-Max-Age", "600");
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, nullptr, 0);
}

esp_err_t state_get_handler(httpd_req_t* req) {
    auto* deps = static_cast<WebServerDeps*>(req->user_ctx);
    // Heap/PSRAM-allocated, not a stack local: PublicState is a few KB (see shared_state.hpp).
    auto state = std::make_unique<PublicState>();
    shared_state_copy(*deps->shared, *state);
    const auto json = build_state_json(*state);
    add_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json.c_str());
}

esp_err_t metrics_get_handler(httpd_req_t* req) {
    auto* deps = static_cast<WebServerDeps*>(req->user_ctx);
    const auto json = build_metrics_json(resource_monitor_copy(*deps->monitor));
    add_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json.c_str());
}

esp_err_t history_get_handler(httpd_req_t* req) {
    auto* deps = static_cast<WebServerDeps*>(req->user_ctx);
    const auto json = build_history_json(*deps->history);
    add_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json.c_str());
}

esp_err_t organism_get_handler(httpd_req_t* req) {
    auto* deps = static_cast<WebServerDeps*>(req->user_ctx);

    char query[64];
    char id_text[32];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK
        || httpd_query_key_value(query, "id", id_text, sizeof(id_text)) != ESP_OK) {
        return send_error(req, "400 Bad Request", "missing ?id=");
    }
    const auto organism_id = static_cast<std::uint64_t>(std::strtoull(id_text, nullptr, 10));

    std::string body;
    bool found = false;
    bool ready = false;
    {
        SharedStateLock lock(*deps->shared);
        ready = deps->shared->ready;
        if (ready) {
            const auto& organisms = deps->shared->simulation->organisms();
            const auto it = std::find_if(organisms.begin(), organisms.end(),
                [organism_id](const Organism& organism) { return organism.id == organism_id; });
            if (it != organisms.end()) {
                body = inspect_organism(*it, *deps->shared->lineage);
                found = true;
            }
        }
    }

    if (!ready) {
        return send_error(req, "503 Service Unavailable", "simulation starting");
    }

    if (!found) {
        return send_error(req, "404 Not Found", "no living organism with that id");
    }

    add_cors_headers(req);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, body.c_str());
}

esp_err_t control_post_handler(httpd_req_t* req) {
    auto* deps = static_cast<WebServerDeps*>(req->user_ctx);

    constexpr std::size_t MaxBody = 256;
    if (req->content_len == 0 || req->content_len >= MaxBody) {
        return send_error(req, "400 Bad Request", "body must be a small JSON object");
    }

    char buf[MaxBody];
    std::size_t received = 0;
    while (received < req->content_len) {
        const int chunk = httpd_req_recv(req, buf + received, req->content_len - received);
        if (chunk <= 0) {
            return send_error(req, "400 Bad Request", "failed to read body");
        }
        received += static_cast<std::size_t>(chunk);
    }
    buf[received] = '\0';
    const std::string body(buf, received);

    std::string action;
    if (!extract_json_string(body, "action", action)) {
        return send_error(req, "400 Bad Request", "expected {\"action\":...}");
    }

    int value = 0;
    extract_json_int(body, "value", value);    // optional; stays 0 if absent or malformed

    ControlMessage message;
    if (action == "pause") {
        message = { ControlCommand::Pause, 0 };
    } else if (action == "resume") {
        message = { ControlCommand::Resume, 0 };
    } else if (action == "speed") {
        message = { ControlCommand::SetSpeed, value };
    } else if (action == "step") {
        message = { ControlCommand::Step, value };
    } else {
        return send_error(req, "400 Bad Request", "unknown action");
    }

    const bool queued = send_control(deps->control_queue, message);
    add_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, queued ? "{\"ok\":true}" : "{\"ok\":false,\"reason\":\"queue full\"}");
}

esp_err_t ws_handler(httpd_req_t* req) {
    // One-way broadcast channel: whatever a client sends is read and discarded (the frame must be
    // consumed or the next frame would be parsed from the middle of this one). Close/ping/pong
    // control frames are answered by the server itself.
    httpd_ws_frame_t frame{};
    auto ret = httpd_ws_recv_frame(req, &frame, 0);
    if (ret != ESP_OK || frame.len == 0) {
        return ret;
    }

    constexpr std::size_t MaxClientFrame = 128;
    if (frame.len > MaxClientFrame) {
        return ESP_FAIL;    // drops the connection instead of buffering data we would discard
    }
    std::array<std::uint8_t, MaxClientFrame> sink{};
    frame.payload = sink.data();
    return httpd_ws_recv_frame(req, &frame, frame.len);
}

} // namespace

bool web_server_start(const WebServerDeps& deps) {
    g_deps = deps;

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CONFIG_DIGITAL_ECOSYSTEM_HTTP_PORT;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_open_sockets = MaxOpenSockets;
    config.open_fn = enable_tcp_nodelay;
    config.lru_purge_enable = true;                // a stale tab must not lock the board out
    config.stack_size = 6144;                      // JSON building needs a bit more than default
    // Keeps the server off the simulation's dedicated core (see app_main.cpp), as requested: the
    // web server and the simulation never compete for the same core.
    config.core_id = 0;

    if (httpd_start(&g_server, &config) != ESP_OK) {
        ESP_LOGE(Tag, "httpd_start failed; the web server will stay off, the simulation is unaffected");
        g_server = nullptr;
        return false;
    }

    const httpd_uri_t state_uri = { .uri = "/api/state", .method = HTTP_GET, .handler = state_get_handler, .user_ctx = &g_deps };
    const httpd_uri_t metrics_uri = { .uri = "/api/metrics", .method = HTTP_GET, .handler = metrics_get_handler, .user_ctx = &g_deps };
    const httpd_uri_t history_uri = { .uri = "/api/history", .method = HTTP_GET, .handler = history_get_handler, .user_ctx = &g_deps };
    const httpd_uri_t organism_uri = { .uri = "/api/organism", .method = HTTP_GET, .handler = organism_get_handler, .user_ctx = &g_deps };
    const httpd_uri_t control_uri = { .uri = "/api/control", .method = HTTP_POST, .handler = control_post_handler, .user_ctx = &g_deps };
    const httpd_uri_t preflight_uri = { .uri = "/api/*", .method = HTTP_OPTIONS, .handler = cors_preflight_handler, .user_ctx = &g_deps };
    const httpd_uri_t ws_uri = { .uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .user_ctx = &g_deps, .is_websocket = true };

    httpd_register_uri_handler(g_server, &state_uri);
    httpd_register_uri_handler(g_server, &metrics_uri);
    httpd_register_uri_handler(g_server, &history_uri);
    httpd_register_uri_handler(g_server, &organism_uri);
    httpd_register_uri_handler(g_server, &control_uri);
    httpd_register_uri_handler(g_server, &preflight_uri);
    httpd_register_uri_handler(g_server, &ws_uri);

    ESP_LOGI(Tag, "web server listening on port %d", config.server_port);
    return true;
}

void web_server_stop() {
    if (g_server) {
        httpd_stop(g_server);
        g_server = nullptr;
    }
}

void web_server_broadcast_task(void*) {
    // Allocated once (heap/PSRAM, see shared_state.hpp) and reused every cycle, never a stack local.
    auto state = std::make_unique<PublicState>();

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(CONFIG_DIGITAL_ECOSYSTEM_BROADCAST_INTERVAL_MS));

        if (!g_server || !g_deps.shared || !shared_state_is_ready(*g_deps.shared)) {
            continue;
        }

        std::array<int, MaxOpenSockets> fds{};
        const auto count = collect_ws_clients(g_server, fds);
        if (count == 0) {
            continue;    // nobody listening: skip building the JSON at all
        }

        shared_state_copy(*g_deps.shared, *state);
        const auto json = build_state_json(*state);

        httpd_ws_frame_t frame{};
        frame.type = HTTPD_WS_TYPE_TEXT;
        frame.payload = reinterpret_cast<std::uint8_t*>(const_cast<char*>(json.c_str()));
        frame.len = json.size();

        // Measured separately from building `json` above: that cost is the same regardless of
        // how often we broadcast, while this loop's cost is exactly what changes (and matters) as
        // CONFIG_DIGITAL_ECOSYSTEM_BROADCAST_INTERVAL_MS is tuned -- see docs/esp32-autonomy.md.
        const auto send_started_us = esp_timer_get_time();
        std::uint32_t dropped = 0;
        for (std::size_t i = 0; i < count; ++i) {
            // httpd_ws_send_frame_async() writes straight to the socket from whatever task calls
            // it; its own doc says it "should rarely be called directly" outside of a
            // httpd_queue_work callback, since that races with the httpd worker task's own use of
            // the same session/socket. Confirmed on hardware: calling it directly from here
            // worked at 100-500ms broadcast intervals but corrupted the WebSocket stream at 50ms
            // (the client saw "invalid opcode"), i.e. the race window scaled with how often we
            // broadcast. httpd_ws_send_data() is the documented-safe equivalent for pushing data
            // from outside a request context: it queues the actual send onto the httpd worker via
            // httpd_queue_work() and blocks here until that completes, which is fine since this
            // task does nothing else in the meantime.
            if (httpd_ws_send_data(g_server, fds[i], &frame) != ESP_OK) {
                ++dropped;
            }
        }
        const auto send_duration_us = static_cast<std::uint32_t>(esp_timer_get_time() - send_started_us);
        if (g_deps.monitor) {
            resource_monitor_record_broadcast(
                *g_deps.monitor, send_duration_us, static_cast<std::uint32_t>(count), dropped);
        }
    }
}
