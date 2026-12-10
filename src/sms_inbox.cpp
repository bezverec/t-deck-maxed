#include "sms_inbox.h"

#include <Preferences.h>
#include <algorithm>
#include <new>
#include <string.h>

namespace {
constexpr char Storage[] = "tdeck-sms";
constexpr char UnreadKey[] = "unread-v1";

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

uint64_t deliveryKey(const Sms::Message& message)
{
    uint64_t hash = 14695981039346656037ULL;
    const auto mixField = [&hash](uint32_t field) { hash = (hash ^ field) * 1099511628211ULL; };
    for (const char* text : {message.sender, message.timestamp, message.text}) {
        while (*text) mixField(static_cast<unsigned char>(*text++));
        mixField(0);
    }
    mixField(message.receivedAt);
    mixField(message.reference);
    mixField(message.wideReference);
    mixField(message.coding);
    mixField(message.totalParts);
    mixField(message.part);
    return hash;
}
}

namespace Sms {
void Inbox::begin()
{
    Preferences prefs;
    if (!prefs.begin(Storage, true) || !prefs.isKey(UnreadKey)) return;
    const size_t length = prefs.getBytesLength(UnreadKey);
    if (length < sizeof(uint64_t) || length % sizeof(uint64_t) || length / sizeof(uint64_t) > PartLimit + 1) return;
    std::vector<uint64_t> saved(length / sizeof(uint64_t));
    if (prefs.getBytes(UnreadKey, saved.data(), length) != length || saved.front() > InboxLimit) return;
    unreadCount_ = saved.front();
    unreadParts_.assign(saved.begin() + 1, saved.end());
    std::sort(unreadParts_.begin(), unreadParts_.end());
}

bool Inbox::saveUnread(const std::vector<uint64_t>& keys, unsigned count)
{
    Preferences prefs;
    if (!prefs.begin(Storage, false)) return false;
    if (!count && keys.empty()) return !prefs.isKey(UnreadKey) || prefs.remove(UnreadKey);
    std::vector<uint64_t> saved;
    saved.reserve(keys.size() + 1);
    saved.push_back(count);
    saved.insert(saved.end(), keys.begin(), keys.end());
    const size_t length = saved.size() * sizeof(uint64_t);
    return prefs.putBytes(UnreadKey, saved.data(), length) == length;
}

void Inbox::reset()
{
    count_ = stored_ = 0;
    limited_ = false;
    if (parts_) return;
    // Keep room for a full 255-part SMS plus other recent records. On a
    // system without enough heap, retain a smaller inbox instead.
    for (unsigned capacity : {PartLimit, 48U, 24U}) {
        parts_.reset(new (std::nothrow) StoredPart[capacity]);
        if (parts_) {
            capacity_ = capacity;
            break;
        }
    }
}

void Inbox::add(const Message& message, Store store, uint16_t index, bool modemUnread)
{
    const StoredPart next{message, store, index, modemUnread};
    if (stored_ < capacity_) {
        parts_[stored_++] = next;
        return;
    }
    limited_ = true;
    if (!stored_) return;
    const auto oldest = std::max_element(parts_.get(), parts_.get() + stored_, newer);
    if (newer(next, *oldest)) *oldest = next;
}

bool Inbox::finish(bool complete)
{
    if (stored_) std::sort(parts_.get(), parts_.get() + stored_, newer);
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
    return updateUnread(complete);
}

bool Inbox::updateUnread(bool complete)
{
    // CMGL can change REC UNREAD to REC READ. Keep the delivery's key until its text is opened.
    std::vector<uint64_t> next;
    if (!complete) next = unreadParts_;
    for (unsigned record = 0; record < stored_; ++record) {
        auto& segment = parts_[record];
        const uint64_t key = deliveryKey(segment.message);
        segment.unread |= std::binary_search(unreadParts_.begin(), unreadParts_.end(), key);
        if (segment.unread && next.size() < PartLimit &&
            std::find(next.begin(), next.end(), key) == next.end()) next.push_back(key);
    }

    unsigned count = 0;
    bool newMessage = false;
    for (unsigned i = 0; i < count_; ++i) {
        auto& entry = entries_[i];
        entry.unread = std::any_of(entry.records.begin(), entry.records.end(),
                                   [this](uint16_t record) { return part(record).unread; });
        if (entry.unread && !newMessage) {
            newMessage = std::none_of(entry.records.begin(), entry.records.end(), [this](uint16_t record) {
                const uint64_t key = deliveryKey(part(record).message);
                return std::binary_search(unreadParts_.begin(), unreadParts_.end(), key);
            });
        }
        count += entry.unread;
    }
    if (!complete) count = std::max(unreadCount_, count);
    std::sort(next.begin(), next.end());
    if (!unreadSaved_ || count != unreadCount_ || next != unreadParts_) unreadSaved_ = saveUnread(next, count);
    unreadParts_.swap(next);
    unreadCount_ = count;
    return newMessage;
}

bool Inbox::markRead(unsigned index)
{
    if (index >= count_ || !entries_[index].unread) return true;
    auto& entry = entries_[index];
    auto next = unreadParts_;
    for (const auto record : entry.records) {
        const uint64_t key = deliveryKey(part(record).message);
        const auto position = std::lower_bound(next.begin(), next.end(), key);
        if (position != next.end() && *position == key) next.erase(position);
    }
    if (!saveUnread(next, unreadCount_ - 1)) return false;
    unreadSaved_ = true;
    unreadParts_.swap(next);
    entry.unread = false;
    --unreadCount_;
    return true;
}

void Inbox::visitText(const Entry& entry, const std::function<void(const char*)>& write) const
{
    const auto& first = part(entry.records.front()).message;
    if (first.totalParts <= 1) {
        write(first.text);
        return;
    }
    constexpr char Gap[] = "\n[Missing SMS parts]\n";
    unsigned expected = 1;
    for (const auto record : entry.records) {
        const auto& segment = part(record).message;
        if (segment.part < expected) continue;  // A second stored copy of this part.
        if (segment.part > expected) write(Gap);
        write(segment.text);
        expected = segment.part + 1U;
    }
    if (expected <= first.totalParts) write(Gap);
}

std::string Inbox::text(const Entry& entry) const
{
    std::string result;
    visitText(entry, [&result](const char* chunk) { result += chunk; });
    return result;
}

uint32_t Inbox::signature() const
{
    uint32_t value = 2166136261U ^ limited_;
    for (unsigned i = 0; i < count_; ++i) {
        const auto& entry = entries_[i];
        value = mix(value, entry.records.size());
        value = mix(value, entry.unread);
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
