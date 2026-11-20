#include "snapshot_store.hpp"

#include "esp_log.h"
#include "esp_rom_crc.h"

#include <cstring>

namespace {

constexpr const char* Tag = "snapshot_store";
constexpr const char* PartitionLabel = "snapshot";

std::uint32_t crc32_of(const void* data, std::size_t size) {
    // esp_rom_crc32_le() is a raw table-driven CRC32; the complement before and after matches it
    // to the common "CRC-32" convention (what e.g. zlib's crc32() produces). Not load-bearing here
    // (the same function always checks its own output), just conventional.
    return ~esp_rom_crc32_le(~std::uint32_t{0}, static_cast<const std::uint8_t*>(data), static_cast<std::uint32_t>(size));
}

} // namespace

SnapshotStore::SnapshotStore() {
    partition_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, PartitionLabel);
    if (partition_ == nullptr) {
        ESP_LOGW(Tag, "no '%s' partition found; snapshots will not be saved or restored", PartitionLabel);
        return;
    }

    slot_size_ = partition_->size / SlotCount;
    if (slot_size_ == 0 || slot_size_ % partition_->erase_size != 0) {
        ESP_LOGW(Tag, "'%s' partition size is not a clean multiple of %u slots; disabling persistence",
                 PartitionLabel, static_cast<unsigned>(SlotCount));
        partition_ = nullptr;
        slot_size_ = 0;
        return;
    }

    // Scan every slot once, up front: the slot with the highest sequence number among the valid
    // ones is the most recently saved snapshot, and the one after it (in rotation) is where the
    // next save should go.
    bool found = false;
    std::size_t best_slot = 0;
    std::uint32_t best_sequence = 0;

    for (std::size_t slot = 0; slot < SlotCount; ++slot) {
        Header header{};
        std::string text;
        if (!read_slot(slot, header, text)) {
            continue;
        }
        if (!found || header.sequence > best_sequence) {
            found = true;
            best_slot = slot;
            best_sequence = header.sequence;
            loaded_text_ = std::move(text);
        }
    }

    if (found) {
        ESP_LOGI(Tag, "restored snapshot from slot %u (sequence %u, %u bytes)",
                 static_cast<unsigned>(best_slot), best_sequence,
                 static_cast<unsigned>(loaded_text_->size()));
        next_slot_ = (best_slot + 1) % SlotCount;
        next_sequence_ = best_sequence + 1;
    } else {
        ESP_LOGI(Tag, "no valid snapshot found in '%s'; starting fresh", PartitionLabel);
    }
}

bool SnapshotStore::read_slot(std::size_t slot, Header& header, std::string& text) const {
    if (esp_partition_read(partition_, slot_offset(slot), &header, sizeof(header)) != ESP_OK) {
        return false;
    }
    if (header.magic != Magic || sizeof(header) + header.length > slot_size_) {
        return false;
    }

    text.resize(header.length);
    if (!text.empty()
        && esp_partition_read(partition_, slot_offset(slot) + sizeof(header), text.data(), text.size()) != ESP_OK) {
        return false;
    }

    return crc32_of(text.data(), text.size()) == header.crc32;
}

bool SnapshotStore::save(const std::string& text) {
    if (partition_ == nullptr) {
        return false;
    }
    if (sizeof(Header) + text.size() > slot_size_) {
        ESP_LOGW(Tag, "snapshot (%u bytes) does not fit in one %u-byte slot; skipping this save",
                 static_cast<unsigned>(text.size()), static_cast<unsigned>(slot_size_));
        return false;
    }

    const Header header{
        .magic = Magic,
        .sequence = next_sequence_,
        .length = static_cast<std::uint32_t>(text.size()),
        .crc32 = crc32_of(text.data(), text.size()),
    };

    const auto offset = slot_offset(next_slot_);
    if (esp_partition_erase_range(partition_, offset, slot_size_) != ESP_OK) {
        ESP_LOGW(Tag, "failed to erase snapshot slot %u", static_cast<unsigned>(next_slot_));
        return false;
    }
    if (esp_partition_write(partition_, offset, &header, sizeof(header)) != ESP_OK
        || (!text.empty()
            && esp_partition_write(partition_, offset + sizeof(header), text.data(), text.size()) != ESP_OK)) {
        ESP_LOGW(Tag, "failed to write snapshot slot %u", static_cast<unsigned>(next_slot_));
        return false;
    }

    ESP_LOGI(Tag, "saved snapshot to slot %u (sequence %u, %u bytes)",
              static_cast<unsigned>(next_slot_), next_sequence_, static_cast<unsigned>(text.size()));

    ++next_sequence_;
    next_slot_ = (next_slot_ + 1) % SlotCount;
    return true;
}
