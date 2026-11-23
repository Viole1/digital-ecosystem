#include "core/world.hpp"

#include <numeric>
#include <stdexcept>

World::World(
    std::uint16_t width,
    std::uint16_t height,
    const Environment& light,
    const Environment& chemical,
    const Environment& organic,
    const Environment& water
)
    : width_(width),
      height_(height)
{
    if (width == 0 || height == 0) {
        throw std::invalid_argument("World size must be at least 1x1");
    }

    const std::size_t count = static_cast<std::size_t>(width) * height;
    cells_[static_cast<std::size_t>(ResourceType::Light)].assign(count, light);
    cells_[static_cast<std::size_t>(ResourceType::Chemical)].assign(count, chemical);
    cells_[static_cast<std::size_t>(ResourceType::Organic)].assign(count, organic);
    cells_[static_cast<std::size_t>(ResourceType::Water)].assign(count, water);
}

std::uint16_t World::width() const noexcept {
    return width_;
}

std::uint16_t World::height() const noexcept {
    return height_;
}

bool World::contains(Position position) const noexcept {
    return position.x < width_ && position.y < height_;
}

std::optional<Position> World::neighbor(Position position, Direction direction) const noexcept {
    switch (direction) {
    case Direction::North:
        if (position.y > 0) return Position{ position.x, static_cast<std::uint16_t>(position.y - 1) };
        break;
    case Direction::East:
        if (position.x + 1 < width_) return Position{ static_cast<std::uint16_t>(position.x + 1), position.y };
        break;
    case Direction::South:
        if (position.y + 1 < height_) return Position{ position.x, static_cast<std::uint16_t>(position.y + 1) };
        break;
    case Direction::West:
        if (position.x > 0) return Position{ static_cast<std::uint16_t>(position.x - 1), position.y };
        break;
    }

    return std::nullopt;
}

Environment& World::cell(ResourceType type, Position position) {
    return cells_[static_cast<std::size_t>(type)][index(position)];
}

const Environment& World::cell(ResourceType type, Position position) const {
    return cells_[static_cast<std::size_t>(type)][index(position)];
}

std::span<Environment> World::cells(ResourceType type) {
    return cells_[static_cast<std::size_t>(type)];
}

std::span<const Environment> World::cells(ResourceType type) const {
    return cells_[static_cast<std::size_t>(type)];
}

std::uint64_t World::total_energy(ResourceType type) const {
    return std::accumulate(
        cells(type).begin(), cells(type).end(), std::uint64_t{ 0 },
        [](std::uint64_t sum, const Environment& cell) { return sum + cell.available_energy(); });
}

std::size_t World::index(Position position) const {
    if (!contains(position)) {
        throw std::out_of_range("Position is outside of the world");
    }
    return static_cast<std::size_t>(position.y) * width_ + position.x;
}
