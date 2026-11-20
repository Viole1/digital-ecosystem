#pragma once

#include "genetics/genome_diff.hpp"
#include "simulation/events.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ostream>
#include <vector>

// The life of one organism: who its parent was and how its genome differs from the parent's.
struct LineageRecord {
    std::uint64_t organism_id{};
    std::uint64_t parent_id{};                  // 0 for initial organisms
    std::uint32_t generation{};
    std::uint64_t birth_tick{};
    std::optional<std::uint64_t> death_tick;    // empty while the organism is alive
    std::vector<GenomeChange> changes;          // empty for an exact copy of the parent
};

// Keeps a record for every organism that was ever born, so memory grows with the number of births.
// Attach it to the Simulation before the first organism is added.
class LineageTracker : public SimulationObserver {
public:
    // The records of the organisms that were born before the tracker was attached, e.g. from a saved snapshot.
    explicit LineageTracker(std::vector<LineageRecord> records = {});

    void on_organism_born(const OrganismBorn& event) noexcept override;
    void on_organism_died(const OrganismDied& event) noexcept override;

    // In birth order, which is also the order of ids.
    const std::vector<LineageRecord>& records() const;

    // Returns nullptr for an unknown id. The pointer is valid until the next birth.
    const LineageRecord* find(std::uint64_t organism_id) const;

    // The records from the oldest known ancestor down to the organism itself.
    // Same pointer lifetime as find().
    std::vector<const LineageRecord*> ancestry(std::uint64_t organism_id) const;

    // Pass as max_depth to retain_ancestry_of() for no limit (keep full ancestry chains).
    static constexpr std::size_t UnlimitedDepth = std::numeric_limits<std::size_t>::max();

    // Drops every record that is neither one of `living_ids` nor among the `max_depth` nearest
    // ancestors of one of them (the organism itself counts as depth 1), so memory is bounded by the
    // living population and a fixed lineage depth instead of growing with every birth ever -- this is
    // what keeps long-running simulations (e.g. the ESP32's) from needing unbounded PSRAM for history.
    // Invalidates pointers returned by find()/ancestry(); the remaining records keep their order.
    void retain_ancestry_of(const std::vector<std::uint64_t>& living_ids, std::size_t max_depth = UnlimitedDepth);

private:
    // records().size() if the id is unknown.
    std::size_t index_of(std::uint64_t organism_id) const;

    std::vector<LineageRecord> records_;
};

// One row per organism; death_tick is empty for living organisms,
// mutations is the number of instructions that differ from the parent.
void write_lineage_csv_header(std::ostream& out);
void write_lineage_csv_row(std::ostream& out, const LineageRecord& record);
