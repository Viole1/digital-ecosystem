#include "boot_guard.hpp"

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include <cstdint>

namespace {

constexpr const char* Tag = "boot_guard";

// Arbitrary value, just needs to be unlikely to appear in genuinely uninitialised RTC memory on a
// cold power-on (which is effectively random bits left over from whatever ran before, including
// nothing at all on a brand new board).
constexpr std::uint32_t Magic = 0x44454330u;    // "DEC0"

// RTC "no-init" memory: preserved across software resets (abort/panic/watchdog/esp_restart), but
// not reliably preserved across a real power-on -- see boot_guard.hpp for why that boundary is
// exactly what this guard wants.
RTC_NOINIT_ATTR std::uint32_t g_magic;
RTC_NOINIT_ATTR std::uint32_t g_boot_count;

// Start slowing boots down only after a few in a row -- a couple of quick resets in normal use
// (e.g. flashing new firmware, or a brief power flicker) should never trigger a visible delay.
constexpr std::uint32_t QuickBootThreshold = 3;
constexpr std::uint32_t DelaySecondsPerExtraBoot = 5;
constexpr std::uint32_t MaxDelaySeconds = 60;

esp_timer_handle_t g_stability_timer{};

void on_stability_timer(void* /*ctx*/) {
	g_boot_count = 0;
	ESP_LOGI(Tag, "uptime threshold reached; this boot counts as stable, crash-loop counter reset");
}

} // namespace

void boot_guard_on_start() {
	if (g_magic != Magic) {
		// Either the very first boot since the board was powered on, or RTC memory came up as
		// unrelated garbage -- either way, nothing to protect against yet.
		g_magic = Magic;
		g_boot_count = 0;
	}
	++g_boot_count;
	ESP_LOGI(Tag, "boot #%u since the last confirmed-stable run",
			 static_cast<unsigned>(g_boot_count));

	if (g_boot_count > QuickBootThreshold) {
		const std::uint32_t delay_s = std::min(
			MaxDelaySeconds, (g_boot_count - QuickBootThreshold) * DelaySecondsPerExtraBoot);
		ESP_LOGE(Tag,
				 "%u consecutive boots did not stay up long enough to be considered stable -- "
				 "delaying startup by %u s so an unexpected crash loop cannot reboot hotter or "
				 "faster than this (see docs/esp32-autonomy.md)",
				 static_cast<unsigned>(g_boot_count), static_cast<unsigned>(delay_s));
		vTaskDelay(pdMS_TO_TICKS(delay_s * 1000));
	}
}

void boot_guard_arm_stability_timer(unsigned stable_after_ms) {
	const esp_timer_create_args_t timer_args{
		.callback = &on_stability_timer,
		.arg = nullptr,
		.dispatch_method = ESP_TIMER_TASK,
		.name = "boot_stable",
	};
	if (esp_timer_create(&timer_args, &g_stability_timer) != ESP_OK) {
		ESP_LOGW(Tag, "could not arm stability timer; crash-loop counter will never auto-reset");
		return;
	}
	esp_timer_start_once(g_stability_timer, static_cast<std::uint64_t>(stable_after_ms) * 1000);
}
