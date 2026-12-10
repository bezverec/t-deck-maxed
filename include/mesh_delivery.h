#pragma once

#include "mesh_radio.h"

namespace MeshRadio {
uint8_t receivedHops(const MeshPacket::Header& header);

class SentHistory {
public:
    void add(const Message& message, const uint8_t* frame, size_t length);
    bool set(uint32_t packetId, Delivery delivery, const Signal* signal = nullptr);
    bool observeRelay(const MeshPacket::Header& header, const uint8_t* frame, size_t length, const Signal& signal);
    const Message* at(unsigned offset) const;
    unsigned size() const { return count_; }

private:
    struct Entry {
        Message message;
        uint8_t frame[MeshPacket::MaxFrame];
        uint8_t length;
    };
    static constexpr unsigned Capacity = 6;
    Entry* find(uint32_t packetId);
    Entry entries_[Capacity]{};
    unsigned next_ = 0;
    unsigned count_ = 0;
};
}
