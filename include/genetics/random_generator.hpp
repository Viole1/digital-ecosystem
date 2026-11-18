#pragma once

#include <cstdint>

// A small deterministic generator (SplitMix64).
// The result depends only on the seed, not on the compiler or platform,
// so the same seed always gives the same experiment.
class RandomGenerator {
public:
    explicit RandomGenerator(std::uint64_t seed = 1) noexcept
        : state_(seed) {}

    std::uint64_t next() noexcept {
        state_ += 0x9E3779B97F4A7C15ULL;

        std::uint64_t value = state_;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    // Returns a number in [0, bound). The bound must be greater than zero.
    std::uint32_t next_below(std::uint32_t bound) noexcept {
        // Values below this limit would make some results more likely than others, so skip them.
        const std::uint64_t limit = (0 - static_cast<std::uint64_t>(bound)) % bound;

        std::uint64_t value = next();
        while (value < limit) {
            value = next();
        }

        return static_cast<std::uint32_t>(value % bound);
    }

    // The generator that was created from this value continues exactly where this one is now.
    // Used to save and restore a simulation.
    std::uint64_t state() const noexcept { return state_; }

private:
    std::uint64_t state_;
};
