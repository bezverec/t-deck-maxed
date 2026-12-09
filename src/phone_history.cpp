#include "phone_history.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

namespace {
constexpr char Storage[] = "tdeck-calls";
constexpr char HistoryKey[] = "recent-v1";
}

void PhoneHistory::begin()
{
    Preferences prefs;
    stored_ = prefs.begin(Storage, false);
    if (stored_ && prefs.isKey(HistoryKey)) {
        const size_t length = prefs.getBytesLength(HistoryKey);
        const bool legacy = length == offsetof(Book, unseen);
        stored_ = (legacy || length == sizeof(book_)) &&
                  prefs.getBytes(HistoryKey, &book_, length) == length &&
                  book_.version == (legacy ? 1 : Version) && book_.count <= Capacity;
        for (size_t i = 0; stored_ && i < book_.count; ++i) {
            const auto& entry = book_.entries[i];
            stored_ = entry.kind <= Kind::Unconnected && memchr(entry.number, '\0', sizeof(entry.number));
        }
    }
    if (!stored_) book_ = {};
    book_.version = Version;
}

bool PhoneHistory::save()
{
    Preferences prefs;
    return stored_ = prefs.begin(Storage, false) && prefs.putBytes(HistoryKey, &book_, sizeof(book_)) == sizeof(book_);
}

void PhoneHistory::start(Direction direction, const char* number, uint32_t utc)
{
    if (direction == Direction::None) return;
    if (direction_ == Direction::None) {
        direction_ = direction;
        pending_ = {};
        pending_.utc = utc;
        answered_ = false;
    }
    if (direction_ == direction && !pending_.number[0] && number[0]) {
        strlcpy(pending_.number, number, sizeof(pending_.number));
    }
}

void PhoneHistory::connected(uint32_t now)
{
    if (direction_ == Direction::None || answered_) return;
    connectedAt_ = now;
    answered_ = true;
}

void PhoneHistory::finish(uint32_t now)
{
    if (direction_ == Direction::None) return;
    if (direction_ == Direction::Incoming) pending_.kind = answered_ ? Kind::Incoming : Kind::Missed;
    else pending_.kind = answered_ ? Kind::Outgoing : Kind::Unconnected;
    pending_.seconds = answered_ ? (now - connectedAt_) / 1000 : 0;
    direction_ = Direction::None;

    if (book_.count < Capacity) ++book_.count;
    memmove(book_.entries + 1, book_.entries, (book_.count - 1) * sizeof(Entry));
    book_.entries[0] = pending_;
    book_.unseen = (book_.unseen << 1) | (pending_.kind == Kind::Missed);
    save();
    Serial.printf("Phone history | Added: %s | Count: %u | Storage: %s\n", label(pending_.kind),
                  static_cast<unsigned>(book_.count), stored_ ? "saved" : "error");
}

unsigned PhoneHistory::missedCount() const
{
    return __builtin_popcount(book_.unseen);
}

bool PhoneHistory::markRecentsSeen()
{
    if (!book_.unseen) return true;
    const uint32_t unseen = book_.unseen;
    book_.unseen = 0;
    if (save()) return true;
    book_.unseen = unseen;
    return false;
}

bool PhoneHistory::clear()
{
    Preferences prefs;
    if (!prefs.begin(Storage, false) || (prefs.isKey(HistoryKey) && !prefs.remove(HistoryKey))) return false;
    book_ = {};
    stored_ = true;
    Serial.println("Phone history | Cleared");
    return true;
}

const char* PhoneHistory::label(Kind kind)
{
    switch (kind) {
    case Kind::Missed: return "Missed incoming";
    case Kind::Incoming: return "Answered incoming";
    case Kind::Outgoing: return "Connected outgoing";
    case Kind::Unconnected: return "Unconnected outgoing";
    default: return "Unknown";
    }
}

void PhoneHistory::printStatus() const
{
    Serial.printf("Phone history | Count: %u | Storage: %s", static_cast<unsigned>(book_.count),
                  stored_ ? "saved" : "error");
    if (book_.count) Serial.printf(" | Latest: %s", label(book_.entries[0].kind));
    Serial.println();
}
