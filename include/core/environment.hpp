#pragma once

#include <cstdint>

class Environment {
public:
    Environment(
        std::uint64_t available_energy = 0,
        std::uint64_t maximum_energy = 10000,
        std::uint32_t regeneration_rate = 10,
        std::uint32_t harvest_rate = 5
    );

    void regenerate();

    std::uint32_t harvest(std::uint32_t requested);

    void return_energy(std::uint32_t amount);

    // Changes the rates of an existing pool. Used by EnvironmentScheduler.
    void set_rates(std::uint32_t regeneration_rate, std::uint32_t harvest_rate) noexcept;

    [[nodiscard]]
    std::uint64_t available_energy() const noexcept;

    [[nodiscard]]
    std::uint64_t maximum_energy() const noexcept;

    [[nodiscard]]
    std::uint32_t regeneration_rate() const noexcept;

    [[nodiscard]]
    std::uint32_t harvest_rate() const noexcept;

private:
    std::uint64_t available_energy_;
    std::uint64_t maximum_energy_;

    std::uint32_t regeneration_rate_;
    std::uint32_t harvest_rate_;
};