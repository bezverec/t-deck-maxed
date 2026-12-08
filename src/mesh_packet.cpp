#include "mesh_packet.h"

#include <mbedtls/aes.h>
#include <stdio.h>
#include <string.h>

namespace MeshPacket {
namespace {
constexpr size_t HeaderLength = 16;
// This is the Meshtastic public channel key ("AQ==").
constexpr uint8_t PublicKey[] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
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

uint8_t channelHash(const char* channel)
{
    uint8_t hash = 0;
    for (uint8_t byte : PublicKey) {
        hash ^= byte;
    }
    for (; *channel; ++channel) {
        hash ^= static_cast<uint8_t>(*channel);
    }
    return hash;
}

bool crypt(uint8_t* bytes, size_t length, uint32_t from, uint32_t id)
{
    uint8_t nonce[16]{};
    uint8_t stream[16]{};
    size_t offset = 0;
    writeLe(nonce, id);
    writeLe(nonce + 8, from);
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    const bool success = mbedtls_aes_setkey_enc(&aes, PublicKey, 128) == 0 &&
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

char displayChar(uint32_t code)
{
    if (code >= ' ' && code <= '~') {
        return static_cast<char>(code);
    }
    if (code == '\n' || code == '\r' || code == '\t') {
        return ' ';
    }
    constexpr uint16_t Lower[] = {0xe1,0x10d,0x10f,0xe9,0x11b,0xed,0x148,0xf3,0x159,0x161,0x165,0xfa,0x16f,0xfd,0x17e};
    constexpr uint16_t Upper[] = {0xc1,0x10c,0x10e,0xc9,0x11a,0xcd,0x147,0xd3,0x158,0x160,0x164,0xda,0x16e,0xdd,0x17d};
    constexpr char Letters[] = "acdeeinorstuuyz";
    for (size_t i = 0; i < sizeof(Letters) - 1; ++i) {
        if (code == Lower[i]) {
            return Letters[i];
        }
        if (code == Upper[i]) {
            return Letters[i] - 'a' + 'A';
        }
    }
    return '?';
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
        const char ch = displayChar(code);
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

size_t encode(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
              uint8_t hops, Type type, const void* bytes, size_t length)
{
    writeLe(frame, Broadcast);
    writeLe(frame + 4, from);
    writeLe(frame + 8, id);
    frame[12] = (hops & 7) | ((hops & 7) << 5);
    frame[13] = channelHash(channel);
    frame[14] = 0;  // No preferred next hop.
    frame[15] = from & 0xff;
    auto* body = frame + HeaderLength;
    body[0] = 0x08;  // Data.portnum
    body[1] = static_cast<uint8_t>(type);
    const auto* end = putBytes(body + 2, 2, bytes, length);  // Data.payload
    return crypt(body, end - body, from, id) ? end - frame : 0;
}
}

bool decode(uint8_t* frame, size_t length, const char* channel, uint32_t localNode, Received& packet)
{
    if (length <= HeaderLength || length > MaxFrame || frame[13] != channelHash(channel)) {
        return false;
    }
    const uint32_t destination = readLe(frame);
    packet = {};
    packet.from = readLe(frame + 4);
    packet.id = readLe(frame + 8);
    packet.viaMqtt = (frame[12] & 0x10) != 0;
    if (packet.from < 4 || packet.from == localNode || packet.from == Broadcast ||
        (destination != Broadcast && destination != localNode) ||
        !crypt(frame + HeaderLength, length - HeaderLength, packet.from, packet.id)) {
        return false;
    }
    const uint8_t* at = frame + HeaderLength;
    const auto* end = frame + length;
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
        }
    }
    if (!payloadLength) {
        return false;
    }
    if (port == static_cast<uint8_t>(Type::Text)) {
        packet.type = Type::Text;
        copyForDisplay(packet.text, sizeof(packet.text), payload, payloadLength);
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
            }
        }
    }
    return packet.text[0] || packet.shortName[0];
}

size_t encodeText(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                  uint8_t hops, const char* text)
{
    const size_t length = strnlen(text, MaxText + 1);
    return length && length <= MaxText ? encode(frame, channel, from, id, hops, Type::Text, text, length) : 0;
}

size_t encodeNodeInfo(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                      uint8_t hops, const char* name, const char* shortName)
{
    char node[10];
    snprintf(node, sizeof(node), "!%08lx", static_cast<unsigned long>(from));
    uint8_t payload[9 + MaxName + MaxCallsign + 6];
    auto* at = putBytes(payload, 1, node, 9);  // User.id
    at = putBytes(at, 2, name, strnlen(name, MaxName));
    at = putBytes(at, 3, shortName, strnlen(shortName, MaxCallsign));
    return encode(frame, channel, from, id, hops, Type::NodeInfo, payload, at - payload);
}
}
