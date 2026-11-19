#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include <cstddef>
#include <cstdint>

// Commands the web server (or the memory guard) can ask the simulation task to apply. The
// simulation task only ever reads from this queue; nothing on the other end ever reaches into the
// Simulation object directly, so the simulation stays fully unaware that a web server exists.
enum class ControlCommand : std::uint8_t {
    Pause,
    Resume,
    SetSpeed,     // value = ticks per second, clamped to a sane range by the simulation task
    Step,         // value = number of ticks to force through even while paused
    AutoPause,    // sent only by the memory guard task, see resource_monitor.cpp
    AutoResume,   // sent only by the memory guard task
};

struct ControlMessage {
    ControlCommand command{};
    std::int32_t value{};
};

// Small on purpose: control messages are rare, user- or guard-triggered actions. A full queue
// means a sender is misbehaving (e.g. hammering the control endpoint); the right response is to
// drop and log, never to block the simulation loop or the sender.
inline constexpr std::size_t ControlQueueDepth = 8;

QueueHandle_t create_control_queue();

// Never blocks for long: on a full queue the message is dropped (logged) and false is returned, so
// callers can report the failure, but the simulation task (the only consumer) is unaffected either
// way since it only ever calls xQueueReceive.
bool send_control(QueueHandle_t queue, ControlMessage message);
