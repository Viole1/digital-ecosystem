
#include "core/environment.hpp"

#include <algorithm>
#include <stdexcept>

Environment::Environment(
    std::uint64_t available_energy,
    std::uint64_t maximum_energy,
    std::uint32_t regeneration_rate,
    std::uint32_t harvest_rate
)
    : Environment(available_energy, maximum_energy, regeneration_rate, harvest_rate, regeneration_rate)
{
}

Environment::Environment(
    std::uint64_t available_energy,
    std::uint64_t maximum_energy,
    std::uint32_t regeneration_rate,
    std::uint32_t harvest_rate,
    std::uint32_t base_regeneration_rate
)
    : available_energy_(available_energy),
      maximum_energy_(maximum_energy),
      regeneration_rate_(regeneration_rate),
      harvest_rate_(harvest_rate),
      base_regeneration_rate_(base_regeneration_rate)
{
    // A maximum of zero is allowed: such a cell is barren -- it can never hold, regenerate or
    // yield any energy, so energy drops landing on it are simply lost.
    if (available_energy_ > maximum_energy_) {
        throw std::invalid_argument(
            "Available energy exceeds maximum energy"
        );
    }
}

void Environment::regenerate() {
    const auto remaining =
        maximum_energy_ - available_energy_;

    available_energy_ += std::min<std::uint64_t>(
        regeneration_rate_,
        remaining
    );
}

std::uint32_t Environment::harvest(
    std::uint32_t requested
) {
    const auto amount = std::min<std::uint64_t>(
        { requested, harvest_rate_, available_energy_ }
    );

    available_energy_ -= amount;

    return static_cast<std::uint32_t>(amount);
}

void Environment::return_energy(std::uint32_t amount) {
    const auto remaining =
        maximum_energy_ - available_energy_;

    available_energy_ += std::min<std::uint64_t>(
        amount,
        remaining
    );
}

std::uint32_t Environment::decay(std::uint32_t amount) noexcept {
    const auto removed = std::min<std::uint64_t>(amount, available_energy_);
    available_energy_ -= removed;
    return static_cast<std::uint32_t>(removed);
}

void Environment::set_rates(
    std::uint32_t regeneration_rate,
    std::uint32_t harvest_rate
) noexcept {
    regeneration_rate_ = regeneration_rate;
    harvest_rate_ = harvest_rate;
}

std::uint64_t Environment::available_energy() const noexcept {
    return available_energy_;
}

std::uint64_t Environment::maximum_energy() const noexcept {
    return maximum_energy_;
}

std::uint32_t Environment::regeneration_rate() const noexcept {
    return regeneration_rate_;
}

std::uint32_t Environment::harvest_rate() const noexcept {
    return harvest_rate_;
}

std::uint32_t Environment::base_regeneration_rate() const noexcept {
    return base_regeneration_rate_;
}