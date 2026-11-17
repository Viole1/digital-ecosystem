#pragma once

#include <cstddef>
#include <cstdint>

// A cell of the world grid. x grows to the east, y grows to the south; (0, 0) is the north-west corner.
struct Position {
    std::uint16_t x{};
    std::uint16_t y{};

    bool operator==(const Position&) const = default;
};

// The values of the MOVE operand.
enum class Direction : std::uint8_t {
    North = 0,
    East = 1,
    South = 2,
    West = 3
};

inline constexpr std::size_t DirectionCount = 4;
