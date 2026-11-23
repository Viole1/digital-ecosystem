#pragma once

#include <cstddef>
#include <cstdint>

// The pools of the world. Each one is an independent Environment pool. Light and Chemical are
// energy sources, Organic is the energy left behind by dead organisms (it decays into Chemical
// energy), Water is hydration -- it is drunk, not eaten.
enum class ResourceType : std::uint8_t {
    Light = 0,
    Chemical = 1,
    Organic = 2,
    Water = 3
};

inline constexpr std::size_t ResourceCount = 4;
