#include "mesh_packet.h"
#include "mesh_text.h"

#include <mbedtls/aes.h>
#include <stdio.h>
#include <string.h>

namespace MeshPacket {
namespace {
constexpr size_t HeaderLength = 16;
// This is the Meshtastic public channel's shared key ("AQ==").
constexpr uint8_t ChannelKey[] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                 0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

uint32_t readLe(const uint8_t* at)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        value |= uint32_t(at[i]) << (8 * i);
    }
    return value;
}

void writeLe(uint8_t* at, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        at[i] = value >> (8 * i);
    }
}

uint8_t channelHash(const char* channel, const GroupKey* key)
{
    uint8_t hash = 0;
    const uint8_t* bytes = key ? key->bytes : ChannelKey;
    const size_t size = key ? key->size : sizeof(ChannelKey);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
    }
    for (; *channel; ++channel) {
        hash ^= static_cast<uint8_t>(*channel);
    }
    return hash;
}

bool crypt(uint8_t* bytes, size_t length, uint32_t from, uint32_t id, const GroupKey* key)
{
    uint8_t nonce[16]{};
    uint8_t stream[16]{};
    size_t offset = 0;
    writeLe(nonce, id);
    writeLe(nonce + 8, from);
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    const bool success = mbedtls_aes_setkey_enc(&aes, key ? key->bytes : ChannelKey,
                                               8 * (key ? key->size : sizeof(ChannelKey))) == 0 &&
                         mbedtls_aes_crypt_ctr(&aes, length, &offset, nonce, stream, bytes, bytes) == 0;
    mbedtls_aes_free(&aes);
    return success;
}

bool readVarint(const uint8_t*& at, const uint8_t* end, uint64_t& value)
{
    value = 0;
    for (unsigned shift = 0; at != end && shift < 64; shift += 7) {
        const uint8_t byte = *at++;
        if (shift == 63 && byte > 1) {
            return false;
        }
        value |= uint64_t(byte & 0x7f) << shift;
        if (!(byte & 0x80)) {
            return true;
        }
    }
    return false;
}

struct Field {
    uint32_t number;
    uint8_t wireType;
    uint64_t value;
    const uint8_t* bytes;
    size_t length;
};

bool readField(const uint8_t*& at, const uint8_t* end, Field& field)
{
    uint64_t tag;
    if (!readVarint(at, end, tag) || tag < 8 || tag > UINT32_MAX) {
        return false;
    }
    field = {};
    field.number = tag >> 3;
    field.wireType = tag & 7;
    switch (field.wireType) {
    case 0:
        return readVarint(at, end, field.value);
    case 1:
        field.length = 8;
        break;
    case 2:
        if (!readVarint(at, end, field.value) || field.value > static_cast<uint64_t>(end - at)) {
            return false;
        }
        field.length = field.value;
        break;
    case 5:
        field.length = 4;
        break;
    default:
        return false;
    }
    if (field.length > static_cast<size_t>(end - at)) {
        return false;
    }
    field.bytes = at;
    at += field.length;
    return true;
}

void copyForDisplay(char* output, size_t capacity, const uint8_t* input, size_t length)
{
    size_t written = 0;
    for (size_t i = 0; i < length && written + 1 < capacity;) {
        const uint8_t first = input[i++];
        uint32_t code = first;
        if (first >= 0x80) {
            const size_t extra = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : first >= 0xc2 ? 1 : 0;
            code = extra ? first & (0x7f >> (extra + 1)) : 0;
            size_t remaining = extra;
            while (remaining && i < length && (input[i] & 0xc0) == 0x80) {
                code = (code << 6) | (input[i++] & 0x3f);
                --remaining;
            }
            if (remaining) {
                code = 0;
            }
        }
        const char ch = MeshText::ascii(code);
        if (ch != ' ' || (written && output[written - 1] != ' ')) {
            output[written++] = ch;
        }
    }
    if (written && output[written - 1] == ' ') {
        --written;
    }
    output[written] = '\0';
}

uint8_t* putBytes(uint8_t* at, uint8_t field, const void* bytes, size_t length)
{
    *at++ = (field << 3) | 2;
    if (length >= 128) {
        *at++ = (length & 0x7f) | 0x80;
        *at++ = length >> 7;
    } else {
        *at++ = length;
    }
    memcpy(at, bytes, length);
    return at + length;
}

void putHeader(uint8_t* frame, uint32_t from, uint32_t to, uint32_t id, uint8_t hops, uint8_t channel)
{
    writeLe(frame, to);
    writeLe(frame + 4, from);
    writeLe(frame + 8, id);
    frame[12] = (hops & 7) | ((hops & 7) << 5);
    frame[13] = channel;
    frame[14] = 0;  // No preferred next hop.
    frame[15] = from & 0xff;
}

size_t putData(uint8_t* body, Type type, const void* bytes, size_t length, uint32_t requestId = 0,
               uint32_t reactionTo = 0)
{
    body[0] = 0x08;  // Data.portnum
    body[1] = static_cast<uint8_t>(type);
    auto* end = putBytes(body + 2, 2, bytes, length);  // Data.payload
    if (requestId) {
        *end++ = 0x35;  // Data.request_id, fixed32
        writeLe(end, requestId);
        end += 4;
    }
    if (reactionTo) {
        *end++ = 0x3d;  // Data.reply_id, fixed32
        writeLe(end, reactionTo);
        end += 4;
        *end++ = 0x45;  // Data.emoji, fixed32
        writeLe(end, 1);
        end += 4;
    }
    return end - body;
}

size_t encode(uint8_t* frame, const char* channel, uint32_t from, uint32_t to, uint32_t id,
              uint8_t hops, Type type, const void* bytes, size_t length, uint32_t requestId = 0,
              uint32_t reactionTo = 0, const GroupKey* groupKey = nullptr)
{
    if (groupKey && !validGroupKey(*groupKey)) return 0;
    putHeader(frame, from, to, id, hops, channelHash(channel, groupKey));
    auto* body = frame + HeaderLength;
    const size_t bodyLength = putData(body, type, bytes, length, requestId, reactionTo);
    return crypt(body, bodyLength, from, id, groupKey) ? HeaderLength + bodyLength : 0;
}
}

bool readHeader(const uint8_t* frame, size_t length, Header& header)
{
    if (length <= HeaderLength || length > MaxFrame) {
        return false;
    }
    const uint8_t flags = frame[12];
    header = {readLe(frame), readLe(frame + 4), readLe(frame + 8), frame[13], uint8_t(flags & 7),
              uint8_t(flags >> 5), (flags & 0x10) != 0, (flags & 0x08) != 0};
    return header.from >= 4 && header.from != Broadcast;
}

bool validGroupKey(const GroupKey& key)
{
    return key.size == 32 || (key.size == 16 &&
           // Meshtastic's predefined simple keys share this public prefix.
           memcmp(key.bytes, ChannelKey, sizeof(ChannelKey) - 1) != 0);
}

bool decode(const uint8_t* frame, size_t length, const Header& header, const char* channel,
            uint32_t localNode, Received& packet, const MeshCrypto::Key* directKey,
            const GroupKey* groupKey)
{
    if (length <= HeaderLength || length > MaxFrame || header.from == localNode ||
        (header.to != Broadcast && header.to != localNode) ||
        (groupKey && (!validGroupKey(*groupKey) || header.to != Broadcast))) {
        return false;
    }
    packet = {};
    uint8_t plain[MaxFrame - HeaderLength];
    const uint8_t* at = frame + HeaderLength;
    const uint8_t* end = frame + length;
    if (header.encryptedDirect()) {
        if (!directKey || !MeshCrypto::decrypt(*directKey, header.from, header.id, at, end - at, plain)) {
            return false;
        }
        at = plain;
        end = plain + length - HeaderLength - MeshCrypto::Overhead;
    } else {
        if (header.channel != channelHash(channel, groupKey)) return false;
        const auto bodyLength = length - HeaderLength;
        memcpy(plain, at, bodyLength);
        if (!crypt(plain, bodyLength, header.from, header.id, groupKey)) return false;
        at = plain;
        end = plain + bodyLength;
    }
    const uint8_t* payload = nullptr;
    size_t payloadLength = 0;
    uint64_t port = 0;
    while (at != end) {
        Field field;
        if (!readField(at, end, field)) {
            return false;
        }
        if (field.number == 1 && field.wireType == 0) {
            port = field.value;
        } else if (field.number == 2 && field.wireType == 2) {
            payload = field.bytes;
            payloadLength = field.length;
        } else if (field.number == 3 && field.wireType == 0) {
            packet.wantResponse = field.value != 0;
        } else if (field.number == 6 && field.wireType == 5) {
            packet.requestId = readLe(field.bytes);
        } else if (field.number == 7 && field.wireType == 5) {
            packet.replyId = readLe(field.bytes);
        } else if (field.number == 8 && field.wireType == 5) {
            packet.reaction = readLe(field.bytes) != 0;
        }
    }
    if (port == static_cast<uint8_t>(Type::Routing)) {
        if (header.to != localNode || !packet.requestId) return false;
        packet.type = Type::Routing;
        if (!payloadLength) return true;
        at = payload;
        end = payload + payloadLength;
        while (at != end) {
            const auto* start = at;
            Field field;
            if (!readField(at, end, field) || field.number == 1 || field.number == 2) return false;
            if (field.number == 3) {
                if (field.wireType != 0 || field.value > UINT8_MAX) return false;
                packet.routingError = field.value;
            } else if (field.number == 4) {
                if (packet.hasAckProof || field.wireType != 2 || field.length != sizeof(packet.ackProof)) return false;
                memcpy(packet.ackProof, field.bytes, field.length);
                packet.hasAckProof = true;
                continue;
            }
            memcpy(packet.routing + packet.routingLength, start, at - start);
            packet.routingLength += at - start;
        }
        return true;
    }
    if (!payloadLength) {
        return false;
    }
    if (port == static_cast<uint8_t>(Type::Text)) {
        packet.type = Type::Text;
        if (payloadLength >= sizeof(packet.text) || memchr(payload, '\0', payloadLength)) return false;
        memcpy(packet.text, payload, payloadLength);
        return true;
    } else if (port == static_cast<uint8_t>(Type::NodeInfo)) {
        packet.type = Type::NodeInfo;
        at = payload;
        end = payload + payloadLength;
        while (at != end) {
            Field field;
            if (!readField(at, end, field)) {
                return false;
            }
            if (field.number == 2 && field.wireType == 2) {
                copyForDisplay(packet.text, MaxName + 1, field.bytes, field.length);
            } else if (field.number == 3 && field.wireType == 2) {
                copyForDisplay(packet.shortName, sizeof(packet.shortName), field.bytes, field.length);
            } else if (field.number == 8 && field.wireType == 2 && field.length == packet.publicKey.size()) {
                memcpy(packet.publicKey.data(), field.bytes, field.length);
                packet.hasPublicKey = true;
            }
        }
    }
    return packet.text[0] || packet.shortName[0] || packet.hasPublicKey;
}

size_t encodeText(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                  uint8_t hops, const char* text, uint32_t reactionTo, const GroupKey* groupKey)
{
    const size_t length = strnlen(text, MaxText + 1);
    return length && length <= MaxText ?
           encode(frame, channel, from, Broadcast, id, hops, Type::Text, text, length, 0, reactionTo, groupKey) : 0;
}

size_t encodeDirect(uint8_t* frame, uint32_t from, uint32_t to, uint32_t id, uint8_t hops,
                    const char* text, const MeshCrypto::Key& key, uint32_t extraNonce, uint32_t reactionTo)
{
    const size_t length = strnlen(text, MaxText + 1);
    if (!length || length > MaxText || to < 4 || to == Broadcast || from == to) {
        return 0;
    }
    uint8_t body[MaxText + 15];
    const size_t written = putData(body, Type::Text, text, length, 0, reactionTo);
    putHeader(frame, from, to, id, hops, 0);
    frame[12] |= 0x08;  // WantAck applies to addressed packets.
    return MeshCrypto::encrypt(key, from, id, extraNonce, body, written, frame + HeaderLength) ?
           HeaderLength + written + MeshCrypto::Overhead : 0;
}

size_t encodeNodeInfo(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                      uint8_t hops, const char* name, const char* shortName, const MeshCrypto::Key* publicKey,
                      uint32_t to, uint32_t requestId)
{
    char node[10];
    snprintf(node, sizeof(node), "!%08lx", static_cast<unsigned long>(from));
    uint8_t payload[9 + MaxName + MaxCallsign + MeshCrypto::Key{}.size() + 8];
    auto* at = putBytes(payload, 1, node, 9);  // User.id
    at = putBytes(at, 2, name, strnlen(name, MaxName));
    at = putBytes(at, 3, shortName, strnlen(shortName, MaxCallsign));
    if (publicKey) {
        at = putBytes(at, 8, publicKey->data(), publicKey->size());  // User.public_key
    }
    return encode(frame, channel, from, to, id, hops, Type::NodeInfo, payload, at - payload, requestId);
}

size_t encodeAck(uint8_t* frame, const char* channel, uint32_t from, uint32_t to, uint32_t id,
                 uint8_t hops, uint32_t requestId, const MeshCrypto::Key* key)
{
    uint8_t routing[4 + MeshCrypto::AckProofSize] = {0x18, 0};  // Routing.error_reason = NONE
    const uint8_t* end = routing + 2;
    if (key) {
        uint8_t proof[MeshCrypto::AckProofSize];
        if (!MeshCrypto::ackProof(*key, from, to, requestId, routing, 2, proof)) return 0;
        end = putBytes(routing + 2, 4, proof, sizeof(proof));
    }
    return encode(frame, channel, from, to, id, hops, Type::Routing, routing, end - routing, requestId);
}

bool verifyAck(const Received& packet, const Header& header, const MeshCrypto::Key& key)
{
    if (!packet.hasAckProof || packet.routingError) return false;
    uint8_t expected[MeshCrypto::AckProofSize];
    if (!MeshCrypto::ackProof(key, header.from, header.to, packet.requestId, packet.routing,
                              packet.routingLength, expected)) return false;
    uint8_t mismatch = 0;
    for (size_t i = 0; i < sizeof(expected); ++i) mismatch |= expected[i] ^ packet.ackProof[i];
    return mismatch == 0;
}

bool relayPublicText(uint8_t* frame, const Header& header, uint32_t localNode)
{
    if (header.to != Broadcast || !header.hops || header.hops != header.startHops || header.viaMqtt) return false;
    frame[12] = (frame[12] & 0xf0) | (header.hops - 1);
    frame[14] = 0;
    frame[15] = localNode & 0xff;
    return true;
}
}
