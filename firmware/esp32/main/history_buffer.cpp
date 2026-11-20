#include "history_buffer.hpp"

#include <algorithm>

namespace {

class HistoryLock {
public:
	explicit HistoryLock(HistoryBuffer& buffer) : mutex_(buffer.mutex) {
		xSemaphoreTake(mutex_, portMAX_DELAY);
	}
	~HistoryLock() { xSemaphoreGive(mutex_); }
	HistoryLock(const HistoryLock&) = delete;
	HistoryLock& operator=(const HistoryLock&) = delete;

private:
	SemaphoreHandle_t mutex_;
};

} // namespace

void history_buffer_init(HistoryBuffer& buffer, std::size_t capacity) {
	buffer.mutex = xSemaphoreCreateMutex();
	// operator new is overridden (psram_new.cpp) to prefer PSRAM, so this array lives there
	// regardless of how large CONFIG_DIGITAL_ECOSYSTEM_HISTORY_CAPACITY is configured.
	buffer.samples = std::make_unique<HistorySample[]>(capacity);
	buffer.capacity = capacity;
	buffer.count = 0;
	buffer.next = 0;
}

void history_buffer_push(HistoryBuffer& buffer, const HistorySample& sample) {
	HistoryLock lock(buffer);
	if (buffer.capacity == 0) {
		return;
	}
	buffer.samples[buffer.next] = sample;
	buffer.next = (buffer.next + 1) % buffer.capacity;
	buffer.count = std::min(buffer.count + 1, buffer.capacity);
}

std::vector<HistorySample> history_buffer_copy_all(HistoryBuffer& buffer) {
	HistoryLock lock(buffer);
	std::vector<HistorySample> out;
	out.reserve(buffer.count);
	// The oldest valid sample is at `next` once the buffer has wrapped (count == capacity);
	// before that it is simply at index 0, which this formula also produces (next == count then).
	const std::size_t oldest = buffer.count == buffer.capacity ? buffer.next : 0;
	for (std::size_t i = 0; i < buffer.count; ++i) {
		out.push_back(buffer.samples[(oldest + i) % buffer.capacity]);
	}
	return out;
}
