#pragma once

#include "analytics/lineage_tracker.hpp"
#include "simulation/events.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

// An RGB color in 0..255. Kept free of any graphics library so both the desktop viewer
// (which wraps it into an sf::Color) and the ESP32 firmware (which serializes it to JSON)
// can share one definition of "what color is this organism".
struct OrganismColor {
    std::uint8_t r{};
    std::uint8_t g{};
    std::uint8_t b{};
};

// Converts a full-saturation, full-value HSV color to RGB. hue is wrapped into [0, 1);
// saturation and value are clamped into [0, 1].
OrganismColor hue_to_rgb(float hue, float saturation, float value);

// Gives every organism a color derived from its ancestry instead of from its raw genome bytes.
//
// A dynasty founder (parent_id == 0) picks a hue from its own id. Every child's hue starts as
// an exact copy of its parent's and is nudged by a small, bounded step only when its genome
// actually differs from the parent's (an exact copy keeps the parent's color exactly). That
// way a whole family of related genomes stays visually close -- so you can tell "whose
// descendant" an organism is at a glance -- while a lineage that keeps mutating slowly drifts
// across the color wheel. A color that spreads unchanged marks a successful, stable strategy;
// a color that drifts away and vanishes marks a failed mutation.
//
// Attach to the Simulation as an observer before the first organism is added, exactly like
// LineageTracker (the two are usually attached together). Colors are cached until retain_only() is
// called (the desktop tools never do, so there the growth profile equals LineageTracker's), so a
// lookup is O(1) after the organism's birth has been observed once.
class LineageColorTracker : public SimulationObserver {
public:
    // Rebuilds the cache from existing records, e.g. the LineageTracker of a loaded snapshot,
    // so organisms that were born before this tracker existed still get a color.
    explicit LineageColorTracker(const std::vector<LineageRecord>& records = {});

    void on_organism_born(const OrganismBorn& event) noexcept override;
    void on_organism_died(const OrganismDied& event) noexcept override;

    // Black if the organism's birth was never observed.
    OrganismColor color_of(std::uint64_t organism_id) const;

    // Forgets the colors of every organism except `living_ids`, so the cache is bounded by the
    // population instead of by every birth ever. Call it only between ticks: a child's color is
    // derived from its parent's, and the parent must still be cached when the child is born.
    void retain_only(const std::vector<std::uint64_t>& living_ids);

private:
    void record_birth(std::uint64_t organism_id, std::uint64_t parent_id, bool mutated) noexcept;

    std::unordered_map<std::uint64_t, float> hue_by_id_;   // 0..1, one entry per organism ever born
};
