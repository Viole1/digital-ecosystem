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

    // Same as above, but with the "base" regeneration rate -- the biome/scenario-designed rate a
    // season cycle scales up or down -- set independently of the starting current rate. Used only
    // by snapshot loading, so a cell resumed mid-season remembers its true base instead of
    // treating whatever rate was in effect at save time as if it were the base forever after.
    Environment(
        std::uint64_t available_energy,
        std::uint64_t maximum_energy,
        std::uint32_t regeneration_rate,
        std::uint32_t harvest_rate,
        std::uint32_t base_regeneration_rate
    );

    void regenerate();

    std::uint32_t harvest(std::uint32_t requested);

    void return_energy(std::uint32_t amount);

    // Removes up to `amount` of the stored energy regardless of the harvest rate (natural decay,
    // not an organism taking it) and returns how much was actually removed.
    std::uint32_t decay(std::uint32_t amount) noexcept;

    // Changes the rates of an existing pool. Used by EnvironmentScheduler and by the seasonal
    // regeneration scaling in Simulation::tick(). Never touches base_regeneration_rate(), so
    // repeated calls (once per tick, while a season is active) scale from the same fixed point
    // instead of compounding.
    void set_rates(std::uint32_t regeneration_rate, std::uint32_t harvest_rate) noexcept;

    [[nodiscard]]
    std::uint64_t available_energy() const noexcept;

    [[nodiscard]]
    std::uint64_t maximum_energy() const noexcept;

    [[nodiscard]]
    std::uint32_t regeneration_rate() const noexcept;

    [[nodiscard]]
    std::uint32_t harvest_rate() const noexcept;

    // The regeneration rate this cell was built with -- its biome's "normal" intensity, before any
    // seasonal scaling is applied. Fixed for the cell's lifetime (set_rates() never changes it).
    [[nodiscard]]
    std::uint32_t base_regeneration_rate() const noexcept;

private:
    std::uint64_t available_energy_;
    std::uint64_t maximum_energy_;

    std::uint32_t regeneration_rate_;
    std::uint32_t harvest_rate_;
    std::uint32_t base_regeneration_rate_;
};