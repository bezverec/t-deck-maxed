#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mesh_crypto.h"

namespace MeshPacket {
constexpr size_t MaxFrame = 255;
constexpr size_t MaxText = 200;
constexpr size_t MaxName = 39;
constexpr size_t MaxCallsign = 4;
constexpr uint32_t Broadcast = 0xffffffff;

enum class Type : uint8_t { Text = 1, NodeInfo = 4, Routing = 5 };

struct GroupKey {
    uint8_t bytes[32]{};
    uint8_t size = 0;
};

struct Header {
    uint32_t to;
    uint32_t from;
    uint32_t id;
    uint8_t channel;
    uint8_t hops;
    uint8_t startHops;
    bool viaMqtt;
    bool wantAck;
    bool encryptedDirect() const { return channel == 0 && to != Broadcast; }
};

struct Received {
    Type type;
    bool wantResponse;
    uint32_t requestId;
    uint32_t replyId;
    bool reaction;
    uint8_t routingError;
    bool hasAckProof;
    uint8_t ackProof[MeshCrypto::AckProofSize];
    uint8_t routingLength;
    uint8_t routing[MaxFrame];
    char text[MaxFrame + 1];
    char shortName[MaxCallsign + 1];
    bool hasPublicKey;
    MeshCrypto::Key publicKey;
};

bool readHeader(const uint8_t* frame, size_t length, Header& header);
bool validGroupKey(const GroupKey& key);
bool decode(const uint8_t* frame, size_t length, const Header& header, const char* channel,
            uint32_t localNode, Received& packet, const MeshCrypto::Key* directKey = nullptr,
            const GroupKey* groupKey = nullptr);
size_t encodeText(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                  uint8_t hops, const char* text, uint32_t reactionTo = 0, const GroupKey* groupKey = nullptr);
size_t encodeDirect(uint8_t* frame, uint32_t from, uint32_t to, uint32_t id, uint8_t hops,
                    const char* text, const MeshCrypto::Key& key, uint32_t extraNonce, uint32_t reactionTo = 0);
size_t encodeNodeInfo(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                      uint8_t hops, const char* name, const char* shortName, const MeshCrypto::Key* publicKey,
                      uint32_t to = Broadcast, uint32_t requestId = 0);
size_t encodeAck(uint8_t* frame, const char* channel, uint32_t from, uint32_t to, uint32_t id,
                 uint8_t hops, uint32_t requestId, const MeshCrypto::Key* key = nullptr);
bool verifyAck(const Received& packet, const Header& header, const MeshCrypto::Key& key);
bool relayPublicText(uint8_t* frame, const Header& header, uint32_t localNode);
}
