#pragma once

#include "mesh_packet.h"
#include "mesh_channel.h"

namespace MeshRadio {
enum class Preset : uint8_t { MediumFast, LongFast, ShortFast, ShortSlow, MediumSlow, LongModerate, LongSlow, Count };
constexpr int PeerCapacity = 32;

struct Settings {
    char name[MeshPacket::MaxName + 1] = "T-Deck Max";
    char shortName[MeshPacket::MaxCallsign + 1] = "TDM";
    Preset preset = Preset::MediumFast;
    uint8_t enabled = 1;
    uint8_t transmit = 0;
    uint8_t hops = 2;
    uint16_t minSendSeconds = 60;
    uint16_t announceMinutes = 0;
    uint8_t power = 14;
    uint8_t boosted = 0;
    uint8_t lockPreview = 1;
    uint8_t externalAntenna = 0;
    uint8_t ignoreMqtt = 0;
    uint8_t publicRelay = 0;
    uint8_t frequencySlot = 0;
};

struct Profile {
    float frequencyMHz;
    float bandwidthKHz;
    uint8_t spreadingFactor;
    uint8_t codingRate;
    uint8_t syncWord;
    uint8_t preambleSymbols;
    uint8_t slot;
};

struct Signal {
    static constexpr int16_t UnknownSnr = INT16_MIN;
    static constexpr uint8_t UnknownHops = UINT8_MAX;
    int16_t rssi = 0;
    int16_t snrQuarter = UnknownSnr;
    uint8_t hops = UnknownHops;
    bool available = false;
};

enum class Delivery : uint8_t {
    Received, Queued, Sending, Transmitted, Relayed, AwaitingAck,
    VerifiedAck, UnverifiedAck, NoAck, RoutingError, Failed, Cancelled
};

struct Message {
    uint32_t from;
    Signal signal;
    Preset preset;
    bool direct;
    bool encrypted;
    bool reaction;
    bool unread;
    char text[MeshPacket::MaxFrame + 1];
    uint32_t packetId;
    uint32_t peer;
    uint8_t slot;
    uint32_t channelToken;
    Delivery delivery;
};

void beginIdentity();
void begin();
void setSuspended(bool suspended);
void poll();
void update();
const Settings& settings();
bool save(const Settings& settings);
const MeshChannel::Secondary& secondary();
bool saveSecondary(const char* name, const MeshPacket::GroupKey& key);
bool removeSecondary();
bool channelMuted(bool secondary);
bool setChannelMuted(bool secondary, bool muted);
bool alertsFor(const Message& message);
const char* channelName(Preset preset);
Profile profile(Preset preset, uint8_t slot = 0);
uint8_t slotCount(Preset preset);
const char* status();
void printStatus();
void printPeerStatus();
unsigned messageCount();
unsigned unreadCount();
uint32_t alertCount();
void markRead(unsigned offset);
void flushInbox(bool force = false);
void flushPeers();
uint32_t revision();
const Message* message(unsigned offset);
unsigned sentMessageCount();
const Message* sentMessage(unsigned offset);
const char* deliveryLabel(Delivery delivery);
unsigned reactionGlyphs(const Message& message, uint32_t* glyphs, unsigned capacity);
bool canReact(const Message& message);
const char* queueReaction(const Message& message, const char* text);
void senderName(uint32_t from, char* text, size_t length);
unsigned peerCount();
uint32_t peerNode(unsigned index);
bool peerPublicKey(uint32_t node, MeshCrypto::Key& key);
const char* queueText(const char* text, uint32_t channelToken = 0);
const char* queueDirect(uint32_t to, const MeshCrypto::Key& expectedKey, const char* text);
const char* queueNodeInfo();
const char* sendStatus();
}
