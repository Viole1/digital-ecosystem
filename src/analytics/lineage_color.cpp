#include "analytics/lineage_color.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

// SplitMix64 finalizer: spreads a value over all 64 bits so nearby ids do not get nearby hues.
std::uint64_t mix64(std::uint64_t value) {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

// A fraction in [0, 1) taken from the high bits of a hash (the high bits mix the most).
float unit(std::uint64_t hash) {
    return static_cast<float>(hash >> 40) / static_cast<float>(1ULL << 24);
}

// The direction and size of the hue nudge a mutation applies, derived from the child's own id so
// that it is deterministic and reproducible from a saved snapshot, but unrelated to the parent's hue.
float mutation_drift(std::uint64_t organism_id) {
    const auto hash = mix64(organism_id * 0x9E3779B97F4A7C15ULL);
    const float magnitude = 0.02f + 0.05f * unit(hash);         // small step: stays close to the parent
    return (hash & 1U) ? magnitude : -magnitude;                // either side of the color wheel
}

} // namespace

OrganismColor hue_to_rgb(float hue, float saturation, float value) {
    hue -= std::floor(hue);
    saturation = std::clamp(saturation, 0.0f, 1.0f);
    value = std::clamp(value, 0.0f, 1.0f);

    const float h = hue * 6.0f;
    const int sector = static_cast<int>(h) % 6;
    const float f = h - std::floor(h);

    const float p = value * (1.0f - saturation);
    const float q = value * (1.0f - saturation * f);
    const float t = value * (1.0f - saturation * (1.0f - f));

    float r = value, g = p, b = p;
    switch (sector) {
        case 0: r = value; g = t;     b = p;     break;
        case 1: r = q;     g = value; b = p;     break;
        case 2: r = p;     g = value; b = t;     break;
        case 3: r = p;     g = q;     b = value; break;
        case 4: r = t;     g = p;     b = value; break;
        default: r = value; g = p;   b = q;      break;
    }

    const auto channel = [](float v) {
        return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return { channel(r), channel(g), channel(b) };
}

LineageColorTracker::LineageColorTracker(const std::vector<LineageRecord>& records) {
    // Records are in birth order (same order as ids), so a parent's hue is always already
    // cached by the time its children are processed.
    for (const auto& record : records) {
        record_birth(record.organism_id, record.parent_id, !record.changes.empty());
    }
}

void LineageColorTracker::record_birth(std::uint64_t organism_id, std::uint64_t parent_id, bool mutated) noexcept {
    float hue;

    if (parent_id == 0) {
        // A new dynasty: pick a stable hue straight from the founder's own id.
        hue = unit(mix64(organism_id));
    } else {
        const auto parent = hue_by_id_.find(parent_id);
        hue = parent != hue_by_id_.end() ? parent->second : unit(mix64(parent_id));

        // An exact copy keeps the parent's hue exactly; a mutation nudges it a little.
        if (mutated) {
            hue += mutation_drift(organism_id);
            hue -= std::floor(hue);
        }
    }

    hue_by_id_.emplace(organism_id, hue);
}

void LineageColorTracker::on_organism_born(const OrganismBorn& event) noexcept {
    record_birth(event.id, event.parent_id, !event.changes.empty());
}

void LineageColorTracker::on_organism_died(const OrganismDied&) noexcept {
    // Colors are kept so a legend or an inspector can still show the color of a dead ancestor,
    // until the owner decides to bound memory with retain_only().
}

OrganismColor LineageColorTracker::color_of(std::uint64_t organism_id) const {
    const auto it = hue_by_id_.find(organism_id);
    if (it == hue_by_id_.end()) {
        return { 0, 0, 0 };
    }
    return hue_to_rgb(it->second, 0.82f, 0.95f);
}

void LineageColorTracker::retain_only(const std::vector<std::uint64_t>& living_ids) {
    std::unordered_map<std::uint64_t, float> kept;
    kept.reserve(living_ids.size());
    for (const auto id : living_ids) {
        if (const auto it = hue_by_id_.find(id); it != hue_by_id_.end()) {
            kept.emplace(id, it->second);
        }
    }
    hue_by_id_ = std::move(kept);
}
