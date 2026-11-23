#pragma once

#include "core/environment.hpp"
#include "core/position.hpp"
#include "core/resource.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// A bounded rectangular grid. Every cell has its own Environment for each resource,
// so a cell can be rich in light and poor in chemical energy, and its neighbor the other way round.
// A 1x1 world is the same as one shared energy pool.
class World {
public:
    // Every cell starts as a copy of the given environment; change single cells with cell().
    // Organic matter and water default to barren pools (capacity 0), so a world built without
    // them behaves exactly as it did before they existed.
    // Throws std::invalid_argument if the width or the height is zero.
    World(
        std::uint16_t width,
        std::uint16_t height,
        const Environment& light,
        const Environment& chemical,
        const Environment& organic = Environment{ 0, 0, 0, 0 },
        const Environment& water = Environment{ 0, 0, 0, 0 }
    );

    std::uint16_t width() const noexcept;
    std::uint16_t height() const noexcept;
    bool contains(Position position) const noexcept;

    // The cell next to `position`, or nothing at the edge of the world.
    std::optional<Position> neighbor(Position position, Direction direction) const noexcept;

    // Throws std::out_of_range for a position outside of the world.
    Environment& cell(ResourceType type, Position position);
    const Environment& cell(ResourceType type, Position position) const;

    // All cells of one resource, row by row.
    std::span<Environment> cells(ResourceType type);
    std::span<const Environment> cells(ResourceType type) const;

    // The sum over all cells.
    std::uint64_t total_energy(ResourceType type) const;

private:
    std::size_t index(Position position) const;

    std::uint16_t width_;
    std::uint16_t height_;
    std::array<std::vector<Environment>, ResourceCount> cells_;
};
