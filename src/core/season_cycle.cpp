#include "core/season_cycle.hpp"

#include <stdexcept>

SeasonCycle::SeasonCycle(std::uint64_t season_ticks, std::uint64_t transition_ticks)
	: season_ticks_(season_ticks), transition_ticks_(transition_ticks)
{
	if (season_ticks_ == 0) {
		throw std::invalid_argument("Season length must be greater than zero");
	}
	if (transition_ticks_ >= season_ticks_) {
		throw std::invalid_argument("Transition must be shorter than the season it blends out of");
	}
}

SeasonState SeasonCycle::state_at(std::uint64_t tick) const noexcept {
	const auto season_count = Seasons.size();
	const auto cycle_length = season_ticks_ * season_count;
	const auto local = tick % cycle_length;

	const auto index = static_cast<std::size_t>(local / season_ticks_);
	const auto position = local % season_ticks_;
	const auto hold_length = season_ticks_ - transition_ticks_;

	SeasonState state{};
	state.index = index;
	state.progress = static_cast<double>(position) / static_cast<double>(season_ticks_);

	const auto& current = Seasons[index];
	if (position < hold_length) {
		state.light_multiplier = current.light_multiplier;
		state.chemical_multiplier = current.chemical_multiplier;
		return state;
	}

	// In the transition tail: blend linearly towards next season's multipliers so regeneration
	// ramps smoothly instead of jumping the moment the season changes.
	const auto& next = Seasons[(index + 1) % season_count];
	const auto blend = static_cast<double>(position - hold_length) / static_cast<double>(transition_ticks_);
	state.light_multiplier = current.light_multiplier + (next.light_multiplier - current.light_multiplier) * blend;
	state.chemical_multiplier =
		current.chemical_multiplier + (next.chemical_multiplier - current.chemical_multiplier) * blend;
	return state;
}

double SeasonCycle::multiplier(ResourceType type, std::uint64_t tick) const noexcept {
	const auto state = state_at(tick);
	return type == ResourceType::Light ? state.light_multiplier : state.chemical_multiplier;
}
