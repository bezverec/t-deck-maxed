#pragma once

#include <stddef.h>
#include <stdint.h>

namespace MeshPacket {
constexpr size_t MaxFrame = 255;
constexpr size_t MaxText = 200;
constexpr size_t MaxName = 39;
constexpr size_t MaxCallsign = 4;
constexpr uint32_t Broadcast = 0xffffffff;

enum class Type : uint8_t { Text = 1, NodeInfo = 4 };

struct Received {
    uint32_t from;
    uint32_t id;
    Type type;
    bool viaMqtt;
    char text[MaxFrame + 1];
    char shortName[MaxCallsign + 1];
};

bool decode(uint8_t* frame, size_t length, const char* channel, uint32_t localNode, Received& packet);
size_t encodeText(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                  uint8_t hops, const char* text);
size_t encodeNodeInfo(uint8_t* frame, const char* channel, uint32_t from, uint32_t id,
                      uint8_t hops, const char* name, const char* shortName);
}
