#include "mesh_delivery.h"

#include <cstring>

namespace MeshRadio {
uint8_t receivedHops(const MeshPacket::Header& header)
{
    return header.viaMqtt || header.hops > header.startHops ?
           Signal::UnknownHops : header.startHops - header.hops;
}

const char* deliveryLabel(Delivery delivery)
{
    switch (delivery) {
    case Delivery::Received: return "Received";
    case Delivery::Queued: return "Queued";
    case Delivery::Sending: return "Sending";
    case Delivery::Transmitted: return "Sent. No relay heard.";
    case Delivery::Relayed: return "Relay heard";
    case Delivery::AwaitingAck: return "Waiting for peer ACK";
    case Delivery::VerifiedAck: return "Peer ACK verified";
    case Delivery::UnverifiedAck: return "Peer ACK unverified";
    case Delivery::NoAck: return "Sent. No peer ACK.";
    case Delivery::RoutingError: return "Routing error reported";
    case Delivery::Failed: return "Transmit failed";
    case Delivery::Cancelled: return "Send cancelled";
    }
    return "Unknown";
}

void SentHistory::add(const Message& message, const uint8_t* frame, size_t length)
{
    auto& entry = entries_[next_];
    entry.message = message;
    entry.length = !message.direct && length <= sizeof(entry.frame) ? length : 0;
    if (entry.length) memcpy(entry.frame, frame, entry.length);
    next_ = (next_ + 1) % Capacity;
    if (count_ < Capacity) ++count_;
}

SentHistory::Entry* SentHistory::find(uint32_t packetId)
{
    if (!packetId) return nullptr;
    for (unsigned offset = 0; offset < count_; ++offset) {
        auto& entry = entries_[(next_ + Capacity - 1 - offset) % Capacity];
        if (entry.message.packetId == packetId) return &entry;
    }
    return nullptr;
}

bool SentHistory::set(uint32_t packetId, Delivery delivery, const Signal* signal)
{
    auto* entry = find(packetId);
    if (!entry || entry->message.delivery == delivery) return false;
    entry->message.delivery = delivery;
    if (signal) entry->message.signal = *signal;
    return true;
}

bool SentHistory::observeRelay(const MeshPacket::Header& header, const uint8_t* frame, size_t length,
                               const Signal& signal)
{
    const auto* entry = find(header.id);
    MeshPacket::Header sent{};
    if (!entry || entry->message.delivery != Delivery::Transmitted || header.viaMqtt ||
        length != entry->length || !MeshPacket::readHeader(entry->frame, entry->length, sent) ||
        header.from != sent.from || header.to != sent.to || header.channel != sent.channel ||
        header.startHops != sent.startHops || header.hops >= sent.hops) return false;
    // Relays change header routing fields and leave the encrypted body intact.
    constexpr size_t HeaderBytes = 16;
    if (memcmp(frame + HeaderBytes, entry->frame + HeaderBytes, length - HeaderBytes)) return false;
    return set(header.id, Delivery::Relayed, &signal);
}

const Message* SentHistory::at(unsigned offset) const
{
    return offset < count_ ? &entries_[(next_ + Capacity - 1 - offset) % Capacity].message : nullptr;
}
}
