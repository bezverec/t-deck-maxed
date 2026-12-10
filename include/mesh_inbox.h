#pragma once

#include "mesh_radio.h"

namespace MeshRadio {
class Inbox {
public:
    static constexpr unsigned Capacity = 12;

    void begin();
    void flush(bool force = false);
    bool contains(uint32_t from, uint32_t packetId) const;
    void add(const Message& message, uint32_t packetId);
    void markRead(unsigned offset);
    unsigned size() const { return count_; }
    unsigned unreadCount() const;
    const Message* message(unsigned offset) const;

private:
    struct Entry {
        Message message;
        uint32_t sequence;
        uint8_t slot;
        bool dirty;
    };

    bool load();
    bool save();
    unsigned index(unsigned offset) const { return (newest_ + Capacity - offset) % Capacity; }

    Entry entries_[Capacity]{};
    unsigned newest_ = Capacity - 1;
    unsigned count_ = 0;
    uint32_t lastSequence_ = 0;
    uint16_t usedSlots_ = 0;
    bool dirty_ = false;
    bool writeFailed_ = false;
    uint32_t lastWrite_ = 0;
};

class Reactions {
public:
    bool add(const Message& packet, uint32_t replyId, uint32_t glyph);
    unsigned glyphs(const Message& message, uint32_t* output, unsigned capacity) const;

private:
    struct Entry {
        uint32_t id;
        uint32_t from;
        uint32_t replyId;
        uint32_t peer;
        uint32_t glyph;
        uint32_t channelToken;
        Preset preset;
        uint8_t slot;
        bool direct;
        bool encrypted;
    };
    static constexpr unsigned Capacity = 24;
    Entry entries_[Capacity]{};
    unsigned next_ = 0;
};
}
