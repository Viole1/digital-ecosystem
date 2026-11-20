#include "analytics/lineage_tracker.hpp"

#include <algorithm>
#include <utility>

LineageTracker::LineageTracker(std::vector<LineageRecord> records)
    : records_(std::move(records))
{
}

void LineageTracker::on_organism_born(const OrganismBorn& event) noexcept {
    records_.push_back({
        .organism_id = event.id,
        .parent_id = event.parent_id,
        .generation = event.generation,
        .birth_tick = event.tick,
        .death_tick = std::nullopt,
        .changes = event.changes
    });
}

void LineageTracker::on_organism_died(const OrganismDied& event) noexcept {
    const auto index = index_of(event.id);
    if (index < records_.size()) {
        records_[index].death_tick = event.tick;
    }
}

const std::vector<LineageRecord>& LineageTracker::records() const {
    return records_;
}

// Records are sorted by id, so a binary search is enough.
std::size_t LineageTracker::index_of(std::uint64_t organism_id) const {
    const auto it = std::lower_bound(
        records_.begin(), records_.end(), organism_id,
        [](const LineageRecord& record, std::uint64_t id) { return record.organism_id < id; });

    return it != records_.end() && it->organism_id == organism_id
        ? static_cast<std::size_t>(it - records_.begin())
        : records_.size();
}

const LineageRecord* LineageTracker::find(std::uint64_t organism_id) const {
    const auto index = index_of(organism_id);
    return index < records_.size() ? &records_[index] : nullptr;
}

std::vector<const LineageRecord*> LineageTracker::ancestry(std::uint64_t organism_id) const {
    std::vector<const LineageRecord*> chain;

    for (const auto* record = find(organism_id); record != nullptr; record = find(record->parent_id)) {
        chain.push_back(record);
    }

    std::reverse(chain.begin(), chain.end());
    return chain;
}

void LineageTracker::retain_ancestry_of(const std::vector<std::uint64_t>& living_ids, std::size_t max_depth) {
    std::vector<bool> keep(records_.size(), false);
    const bool unlimited = max_depth == UnlimitedDepth;

    for (const auto id : living_ids) {
        std::size_t depth = 0;
        for (auto index = index_of(id); index < records_.size(); index = index_of(records_[index].parent_id)) {
            // With no depth limit, stop at the first already-kept record: everything above it was
            // marked by an earlier walk that went all the way to the root, so this one would too.
            if (keep[index] && unlimited) {
                break;
            }

            keep[index] = true;
            if (++depth >= max_depth) {
                break;
            }
        }
    }

    std::size_t kept = 0;
    for (std::size_t i = 0; i < records_.size(); ++i) {
        if (keep[i]) {
            if (kept != i) {
                records_[kept] = std::move(records_[i]);
            }
            ++kept;
        }
    }
    records_.resize(kept);
    records_.shrink_to_fit();
}

void write_lineage_csv_header(std::ostream& out) {
    out << "organism_id,parent_id,generation,birth_tick,death_tick,mutations\n";
}

void write_lineage_csv_row(std::ostream& out, const LineageRecord& record) {
    out << record.organism_id << ','
        << record.parent_id << ','
        << record.generation << ','
        << record.birth_tick << ',';

    if (record.death_tick) {
        out << *record.death_tick;
    }

    out << ',' << record.changes.size() << '\n';
}
