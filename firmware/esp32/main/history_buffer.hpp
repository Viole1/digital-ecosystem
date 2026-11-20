#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// One point on the frontend's memory/population history charts. Deliberately smaller than
// ResourceMetrics/PublicState (plain fixed-width fields only): with up to
// CONFIG_DIGITAL_ECOSYSTEM_HISTORY_CAPACITY of these held in a ring buffer, keeping each sample
// small keeps the buffer's total PSRAM footprint small too (see HistoryBuffer below).
struct HistorySample {
	std::uint32_t uptime_s{};                      // seconds since boot, for the chart's x-axis
	std::uint32_t free_heap_internal{};
	std::uint32_t min_free_heap_internal{};
	std::uint32_t largest_free_block_internal{};
	std::uint32_t free_heap_psram{};
	std::uint32_t population{};
	std::uint32_t lineage_records{};
	float chip_temperature_c{};
};

// Fixed-capacity ring buffer of HistorySamples, sampled about once a minute (see
// CONFIG_DIGITAL_ECOSYSTEM_HISTORY_INTERVAL_S) so long-term trends -- e.g. "is PSRAM free
// shrinking in step with lineage_records growing?" -- survive a closed browser tab, unlike the
// frontend-only PopulationChart history. Capacity is fixed at startup (see history_buffer_init),
// so memory use never grows unbounded even over weeks of uptime.
//
// The backing storage is allocated once on the heap (routed to PSRAM by psram_new.cpp) rather
// than a plain `std::array` member, since CONFIG_DIGITAL_ECOSYSTEM_HISTORY_CAPACITY can be
// reconfigured to a size too large to comfortably place in internal RAM.
struct HistoryBuffer {
	SemaphoreHandle_t mutex{};
	std::unique_ptr<HistorySample[]> samples;
	std::size_t capacity{};
	std::size_t count{};    // how many of `samples` are valid so far, <= capacity
	std::size_t next{};     // index the next push() writes to (wraps around at capacity)
};

void history_buffer_init(HistoryBuffer& buffer, std::size_t capacity);
void history_buffer_push(HistoryBuffer& buffer, const HistorySample& sample);

// Oldest sample first. A plain copy (not a reference into the buffer), so the caller can hold it
// as long as it likes without the mutex.
std::vector<HistorySample> history_buffer_copy_all(HistoryBuffer& buffer);
