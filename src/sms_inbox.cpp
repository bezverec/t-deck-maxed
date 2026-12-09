#include "sms_inbox.h"

#include <algorithm>
#include <new>
#include <string.h>

namespace {
bool newer(const Sms::StoredPart& first, const Sms::StoredPart& second)
{
    if (first.message.receivedAt != second.message.receivedAt) {
        return first.message.receivedAt > second.message.receivedAt;
    }
    if (first.store != second.store) return first.store < second.store;
    return first.index > second.index;
}

bool sameSeries(const Sms::Message& latest, const Sms::Message& part)
{
    // Modulo-256 references can be reused. Limit matches to nearby SMSC timestamps.
    constexpr uint32_t MatchSeconds = 24U * 60 * 60;
    return part.part && latest.part && part.totalParts > 1 && part.totalParts == latest.totalParts &&
           part.reference == latest.reference && part.wideReference == latest.wideReference &&
           part.coding == latest.coding && strcmp(latest.sender, part.sender) == 0 &&
           (latest.receivedAt == part.receivedAt ||
            (part.receivedAt && latest.receivedAt - part.receivedAt <= MatchSeconds));
}

uint32_t mix(uint32_t hash, uint32_t field)
{
    return (hash ^ field) * 16777619U;
}

uint32_t mixText(uint32_t hash, const char* text)
{
    while (*text) hash = mix(hash, static_cast<unsigned char>(*text++));
    return mix(hash, 0);
}
}

namespace Sms {
void Inbox::reset()
{
    count_ = stored_ = 0;
    limited_ = false;
    if (parts_) return;
    // Keep room for a full 255-part SMS plus other recent records. On a
    // system without enough heap, retain a smaller inbox instead.
    for (unsigned capacity : {384U, 48U, 24U}) {
        parts_.reset(new (std::nothrow) StoredPart[capacity]);
        if (parts_) {
            capacity_ = capacity;
            break;
        }
    }
}

void Inbox::add(const Message& message, Store store, uint16_t index)
{
    const StoredPart next{message, store, index};
    if (stored_ < capacity_) {
        parts_[stored_++] = next;
        return;
    }
    limited_ = true;
    if (!stored_) return;
    const auto oldest = std::max_element(parts_.get(), parts_.get() + stored_, newer);
    if (newer(next, *oldest)) *oldest = next;
}

void Inbox::finish()
{
    if (!stored_) return;
    std::sort(parts_.get(), parts_.get() + stored_, newer);
    const auto byNumber = [this](uint16_t record, unsigned sequence) {
        return part(record).message.part < sequence;
    };
    for (uint16_t record = 0; record < stored_; ++record) {
        const auto& segment = part(record).message;
        bool joined = false;
        if (segment.totalParts > 1 && segment.part) {
            for (unsigned i = 0; i < count_; ++i) {
                auto& entry = entries_[i];
                if (!sameSeries(part(entry.latest).message, segment)) continue;
                const auto position = std::lower_bound(entry.records.begin(), entry.records.end(), segment.part, byNumber);
                const bool present = position != entry.records.end() && part(*position).message.part == segment.part;
                if (present && strcmp(part(*position).message.text, segment.text) != 0) continue;
                entry.records.insert(position, record);
                if (!present) ++entry.receivedParts;
                joined = true;
                break;
            }
        }
        if (joined) continue;
        if (count_ == InboxLimit) {
            limited_ = true;
            continue;
        }
        auto& entry = entries_[count_++];
        entry.latest = record;
        entry.receivedParts = 1;
        entry.records.clear();
        entry.records.push_back(record);
    }
}

std::string Inbox::text(const Entry& entry) const
{
    const auto& first = part(entry.records.front()).message;
    if (first.totalParts <= 1) return first.text;
    constexpr char Gap[] = "\n[Missing SMS parts]\n";
    std::string result;
    unsigned expected = 1;
    for (const auto record : entry.records) {
        const auto& segment = part(record).message;
        if (segment.part < expected) continue;  // A second stored copy of this part.
        if (segment.part > expected) result += Gap;
        result += segment.text;
        expected = segment.part + 1U;
    }
    if (expected <= first.totalParts) result += Gap;
    return result;
}

uint32_t Inbox::signature() const
{
    uint32_t value = 2166136261U ^ limited_;
    for (unsigned i = 0; i < count_; ++i) {
        const auto& entry = entries_[i];
        value = mix(value, entry.records.size());
        for (const auto record : entry.records) {
            const auto& stored = part(record);
            const auto& message = stored.message;
            value = mix(value, stored.index);
            value = mix(value, static_cast<uint32_t>(stored.store));
            value = mix(value, message.receivedAt);
            value = mix(value, message.reference);
            value = mix(value, message.wideReference);
            value = mix(value, message.coding);
            value = mix(value, message.totalParts);
            value = mix(value, message.part);
            value = mixText(value, message.sender);
            value = mixText(value, message.timestamp);
            value = mixText(value, message.text);
        }
    }
    return value;
}
}
