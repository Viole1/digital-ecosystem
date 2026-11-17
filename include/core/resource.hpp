#pragma once

#include <cstddef>
#include <cstdint>

// The energy sources of the world. Each one is an independent Environment pool.
enum class ResourceType : std::uint8_t {
    Light = 0,
    Chemical = 1
};

inline constexpr std::size_t ResourceCount = 2;
