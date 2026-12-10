#pragma once

#include "mesh_packet.h"

namespace MeshChannel {
constexpr size_t MaxName = 11;
constexpr size_t MaxKeyInput = 64;

struct Secondary {
    char name[MaxName + 1]{};
    MeshPacket::GroupKey key;
    uint32_t token = 0;
};

bool validName(const char* name);
bool parseKey(const char* input, MeshPacket::GroupKey& key);
}
