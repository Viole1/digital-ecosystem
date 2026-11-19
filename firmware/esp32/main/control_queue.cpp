#include "control_queue.hpp"

#include "esp_log.h"

namespace {
constexpr const char* Tag = "control_queue";
}

QueueHandle_t create_control_queue() {
    return xQueueCreate(ControlQueueDepth, sizeof(ControlMessage));
}

bool send_control(QueueHandle_t queue, ControlMessage message) {
    // A short, non-zero timeout tolerates a momentary burst (e.g. two requests arriving in the
    // same millisecond) without the sender having to retry itself, while still bounding how long
    // an HTTP handler -- or the memory guard task -- can be stalled by this call.
    if (xQueueSend(queue, &message, pdMS_TO_TICKS(20)) != pdPASS) {
        ESP_LOGW(Tag, "control queue full, dropping command %d", static_cast<int>(message.command));
        return false;
    }
    return true;
}
