#pragma once

#include <stddef.h>
#include <stdint.h>

#include "contacts.h"

class PhoneHistory {
public:
    enum class Direction : uint8_t { None, Incoming, Outgoing };
    enum class Kind : uint8_t { Missed, Incoming, Outgoing, Unconnected };
    struct Entry {
        uint32_t utc;
        uint32_t seconds;
        char number[Contacts::PhoneBytes];
        Kind kind;
    };

    void begin();
    void start(Direction direction, const char* number, uint32_t utc);
    void connected(uint32_t now);
    void finish(uint32_t now);
    unsigned missedCount() const;
    bool markRecentsSeen();
    bool clear();
    size_t count() const { return book_.count; }
    const Entry& at(size_t index) const { return book_.entries[index]; }
    bool stored() const { return stored_; }
    void printStatus() const;
    static const char* label(Kind kind);

private:
    static constexpr unsigned Capacity = 32;
    static constexpr uint32_t Version = 2;
    struct Book {
        uint32_t version = Version;
        uint32_t count = 0;
        Entry entries[Capacity]{};
        uint32_t unseen = 0;
    };

    bool save();
    Book book_;
    Entry pending_{};
    Direction direction_ = Direction::None;
    uint32_t connectedAt_ = 0;
    bool answered_ = false;
    bool stored_ = true;
};
