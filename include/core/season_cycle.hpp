#pragma once

#include "core/resource.hpp"

#include <array>
#include <cstdint>

// One named season: how much slower or faster each resource regenerates while it holds (1.0 =
// the cell's normal, biome-designed rate; see Environment::base_regeneration_rate()).
struct Season {
	const char* name;
	double light_multiplier;
	double chemical_multiplier;
};

// Spring favors mild, balanced growth, summer favors light-harvesting organisms (at the cost of
// chemical energy), autumn is a real decline rather than "more of summer", and winter is the
// softest of the four despite still being the leanest season overall -- chemical energy barely
// drops in winter (unlike light), so chemical-leaning organisms carry the population through it
// instead of a near-total die-off.
//
// Revised from an earlier version (spring 0.85/1.05, summer 1.30/0.70, autumn 0.65/1.00,
// winter 0.30/0.85) after a live run showed the opposite problem: spring/summer/autumn were all
// comfortable enough that population raced to the cap and stayed there (no real competition), while
// winter's 0.30 light multiplier was harsh enough to crash the population almost immediately. The
// yearly average is now deliberately below 1.0 for both resources (light 0.725, chemical 0.8125)
// -- every season is somewhat leaner than the pre-season baseline, not just winter -- see
// docs/tuning-presets.md for the full reasoning and how to retune this further. Order is fixed:
// spring -> summer -> autumn -> winter -> spring, matching SeasonCycle's season_index.
//
// Autumn's light multiplier was raised again, from 0.55 to 0.70, after per-season statistics
// (see shared_state.hpp's SeasonStatistics) from a real run showed autumn -- not winter -- as the
// most destructive season: average population fell from summer's 96.9 to 58.6, average energy
// from 120.8 to 42.1, and births/deaths per minute both jumped roughly 3x over summer's. The
// summer -> autumn light drop (1.10 -> 0.55, more than half) was simply too sudden for a
// population that had just spent all of summer specializing into light-harvesting strategies.
// Softening it to 0.70 keeps autumn the leanest season before winter without halving light
// overnight; see docs/tuning-presets.md for how to read the per-season panel when judging whether
// this was enough.
//
// Follow-up on real hardware (two consecutive epochs, tracked via SeasonStatistics::extinctions):
// this change alone was not the full story. Both collapses happened during summer's *transition
// tail* (season_progress ~0.92-0.95, still counted as summer since SeasonCycle::state_at() only
// flips `index` at the hard season_ticks boundary), with the light multiplier only partway down
// from summer's 1.10 peak (~0.79-0.86) -- well above this 0.70 floor. The real stressor appears to
// be the drop-off from summer's peak itself, not which value autumn eventually settles on; see
// docs/tuning-presets.md's "A real finding from this metric" subsection before changing autumn
// again -- `transition_ticks` or summer's own peak are the more likely levers to try next.
inline constexpr std::array<Season, 4> Seasons{ {
	{ "spring", 0.80, 0.95 },
	{ "summer", 1.10, 0.60 },
	{ "autumn", 0.70, 0.80 },
	{ "winter", 0.45, 0.90 },
} };

// What the world's seasonal cycle looks like at one particular tick.
struct SeasonState {
	std::size_t index{};              // into Seasons
	double progress{};                 // 0..1 through the current season, including its transition tail
	double light_multiplier{};
	double chemical_multiplier{};
};

// A stateless, pure function of tick (like EnvironmentScheduler, but continuous rather than a
// handful of discrete phases): every season holds its multiplier for most of its length, then
// linearly blends into the next season's multiplier over the final `transition_ticks`, so the
// regeneration rate never jumps -- it only ever ramps. Cheap enough to construct and query on
// every tick; it holds no state of its own beyond its two constructor parameters.
class SeasonCycle {
public:
	// Throws std::invalid_argument if season_ticks is zero or transition_ticks is not strictly
	// shorter than season_ticks (a transition can't be longer than the season it blends out of).
	SeasonCycle(std::uint64_t season_ticks, std::uint64_t transition_ticks);

	[[nodiscard]]
	SeasonState state_at(std::uint64_t tick) const noexcept;

	// Convenience for Simulation::tick(): the multiplier for one resource type at one tick.
	[[nodiscard]]
	double multiplier(ResourceType type, std::uint64_t tick) const noexcept;

private:
	std::uint64_t season_ticks_;
	std::uint64_t transition_ticks_;
};
