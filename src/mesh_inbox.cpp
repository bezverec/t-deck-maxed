#include "mesh_inbox.h"

#include <Arduino.h>
#include <Preferences.h>
#include <algorithm>
#include <cstring>

namespace {
constexpr char Storage[] = "tdeck-mesh";
constexpr char KeyFormat[] = "lr-msg-%02u";
constexpr uint8_t Version = 1;
constexpr uint8_t Direct = 1U << 0;
constexpr uint8_t Encrypted = 1U << 1;
constexpr uint8_t Reaction = 1U << 2;
constexpr uint8_t Unread = 1U << 3;
constexpr uint8_t Flags = Direct | Encrypted | Reaction | Unread;
constexpr uint32_t RetryMs = 10000;

struct Record {
    uint32_t sequence;
    uint32_t sender;
    uint32_t packetId;
    int16_t rssi;
    uint8_t preset;
    uint8_t flags;
};
static_assert(sizeof(Record) == 16, "LoRa inbox record layout");
constexpr size_t HeaderSize = 1 + sizeof(Record);
constexpr size_t MaxRecordSize = HeaderSize + sizeof(MeshRadio::Message::text);
}

namespace MeshRadio {
void Inbox::begin()
{
    if (!load()) Serial.println("LoRa storage | Could not restore all messages");
    if (count_) Serial.printf("LoRa storage | Restored %u | Unread: %u\n", count_, unreadCount());
}

bool Inbox::load()
{
    Preferences prefs;
    if (!prefs.begin(Storage, true)) return false;
    uint8_t data[MaxRecordSize];
    bool complete = true;
    for (unsigned slot = 0; slot < Capacity; ++slot) {
        char key[12];
        snprintf(key, sizeof(key), KeyFormat, slot);
        if (!prefs.isKey(key)) continue;
        const size_t size = prefs.getBytesLength(key);
        if (size <= HeaderSize || size > sizeof(data) ||
            prefs.getBytes(key, data, sizeof(data)) != size || data[0] != Version ||
            memchr(data + HeaderSize, 0, size - HeaderSize) != data + size - 1) {
            complete = false;
            continue;
        }
        Record record;
        memcpy(&record, data + 1, sizeof(record));
        if (!record.sequence || record.preset >= static_cast<uint8_t>(Preset::Count) || (record.flags & ~Flags)) {
            complete = false;
            continue;
        }

        auto& entry = entries_[count_++];
        auto& item = entry.message;
        entry.packetId = record.packetId;
        entry.sequence = record.sequence;
        entry.slot = slot;
        usedSlots_ |= 1U << slot;
        item.from = record.sender;
        item.rssi = record.rssi;
        item.preset = static_cast<Preset>(record.preset);
        item.direct = record.flags & Direct;
        item.encrypted = record.flags & Encrypted;
        item.reaction = record.flags & Reaction;
        item.unread = record.flags & Unread;
        memcpy(item.text, data + HeaderSize, size - HeaderSize);
    }

    // Store each slot independently so marking one message read rewrites only that record.
    std::sort(entries_, entries_ + count_, [](const Entry& a, const Entry& b) { return a.sequence < b.sequence; });
    if (count_) {
        newest_ = count_ - 1;
        lastSequence_ = entries_[newest_].sequence;
    }
    return complete;
}

bool Inbox::save()
{
    Preferences prefs;
    if (!prefs.begin(Storage, false)) return false;
    uint8_t data[MaxRecordSize];
    data[0] = Version;
    for (unsigned i = count_; i > 0; --i) {
        auto& entry = entries_[index(i - 1)];
        if (!entry.dirty) continue;
        const auto& item = entry.message;
        const uint8_t flags = (item.direct ? Direct : 0) | (item.encrypted ? Encrypted : 0) |
                              (item.reaction ? Reaction : 0) | (item.unread ? Unread : 0);
        const Record record{entry.sequence, item.from, entry.packetId, item.rssi,
                            static_cast<uint8_t>(item.preset), flags};
        memcpy(data + 1, &record, sizeof(record));
        const size_t length = strlen(item.text) + 1;
        memcpy(data + HeaderSize, item.text, length);
        char key[12];
        snprintf(key, sizeof(key), KeyFormat, static_cast<unsigned>(entry.slot));
        if (prefs.putBytes(key, data, HeaderSize + length) != HeaderSize + length) return false;
        entry.dirty = false;
    }
    return true;
}

void Inbox::flush(bool force)
{
    if (!dirty_) return;
    const uint32_t now = millis();
    if (!force && writeFailed_ && now - lastWrite_ < RetryMs) return;
    lastWrite_ = now;
    writeFailed_ = !save();
    dirty_ = writeFailed_;
    if (writeFailed_) Serial.println("LoRa storage | Save failed");
}

bool Inbox::contains(uint32_t from, uint32_t packetId) const
{
    if (!packetId) return false;
    for (unsigned i = 0; i < count_; ++i) {
        const auto& entry = entries_[index(i)];
        if (entry.packetId == packetId && entry.message.from == from) return true;
    }
    return false;
}

void Inbox::add(const Message& item, uint32_t packetId)
{
    newest_ = (newest_ + 1) % Capacity;
    auto& entry = entries_[newest_];
    unsigned slot = entry.slot;
    if (count_ < Capacity) {
        // A corrupt or missing record can leave an unused storage slot anywhere in the ring.
        slot = 0;
        while (usedSlots_ & (1U << slot)) ++slot;
        usedSlots_ |= 1U << slot;
        ++count_;
    }
    entry = {item, packetId, ++lastSequence_, static_cast<uint8_t>(slot), true};
    dirty_ = true;
}

void Inbox::markRead(unsigned offset)
{
    if (offset >= count_) return;
    auto& entry = entries_[index(offset)];
    if (!entry.message.unread) return;
    entry.message.unread = false;
    entry.dirty = true;
    dirty_ = true;
}

unsigned Inbox::unreadCount() const
{
    unsigned count = 0;
    for (unsigned i = 0; i < count_; ++i) count += message(i)->unread;
    return count;
}

const Message* Inbox::message(unsigned offset) const
{
    return offset < count_ ? &entries_[index(offset)].message : nullptr;
}
}
