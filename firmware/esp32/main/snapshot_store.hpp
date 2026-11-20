#pragma once

#include "esp_partition.h"

#include <cstdint>
#include <optional>
#include <string>

// Best-effort persistence of a Snapshot's text form (see persistence/snapshot.hpp) to a dedicated
// flash partition, so the simulation survives a reboot (power loss, crash, manual reset, OTA)
// instead of always starting from scratch -- see docs/esp32-autonomy.md, section 5.
//
// Uses a small rotating set of fixed-size slots instead of pulling in a full wear-leveled
// filesystem (LittleFS): saving always erases and writes exactly one slot and round-robins
// through all of them, so any one physical flash sector is erased roughly SlotCount times less
// often than with a single slot, multiplying the number of saves the partition can survive before
// wearing out. Not safe for concurrent use from more than one task.
class SnapshotStore {
public:
    // How many slots the "snapshot" partition is divided into (see partitions.csv).
    static constexpr std::size_t SlotCount = 8;

    // Finds the "snapshot" partition. If it is missing (e.g. a build using the stock partition
    // table), the store is left unusable: load() always returns nothing and save() always returns
    // false. Logged once here, so the rest of the firmware does not need to know or care whether
    // persistence is actually available.
    SnapshotStore();

    // The most recently saved snapshot text, if any slot holds one that passes its CRC32 check.
    // Computed once at construction time (this is the only flash read SnapshotStore ever does),
    // so it is only meaningful to call this once, right after startup.
    const std::optional<std::string>& load() const { return loaded_text_; }

    // Writes `text` to the next slot in rotation (erasing it first). Returns false without
    // retrying or throwing if the partition is unusable, or if `text` is too big for one slot --
    // callers should just skip the save and try again at the next interval.
    bool save(const std::string& text);

private:
    // On-flash layout of one slot: this header followed immediately by `length` bytes of text.
    // Fixed-width fields only and no padding, so the layout does not depend on the compiler.
    struct Header {
        std::uint32_t magic;
        std::uint32_t sequence;    // higher is newer; keeps incrementing across saves
        std::uint32_t length;      // of the text that follows, in bytes
        std::uint32_t crc32;       // over exactly `length` bytes of text
    };
    static_assert(sizeof(Header) == 16);

    static constexpr std::uint32_t Magic = 0x45434F31;    // "ECO1"

    // Reads and validates the header+text of one slot. Returns false (and leaves the outputs
    // untouched) if the slot is empty, has a bad magic, or fails its CRC32 check.
    bool read_slot(std::size_t slot, Header& header, std::string& text) const;

    std::size_t slot_offset(std::size_t slot) const { return slot * slot_size_; }

    const esp_partition_t* partition_{};
    std::size_t slot_size_{};    // 0 if no usable partition was found

    std::optional<std::string> loaded_text_;
    std::size_t next_slot_{};
    std::uint32_t next_sequence_{1};
};
