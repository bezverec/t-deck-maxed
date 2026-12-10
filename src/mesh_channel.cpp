#include "mesh_channel.h"

#include <cstring>

namespace {
char lower(char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }

bool reserved(const char* name, const char* word)
{
    while (*word && lower(*name) == *word) {
        ++name;
        ++word;
    }
    return !*name && !*word;
}

int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    const char letter = lower(c);
    return letter >= 'a' && letter <= 'f' ? letter - 'a' + 10 : -1;
}

int base64(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}
}

namespace MeshChannel {
bool validName(const char* name)
{
    const size_t size = strnlen(name, MaxName + 1);
    if (!size || size > MaxName || name[0] == ' ' || name[size - 1] == ' ' ||
        reserved(name, "default") || reserved(name, "admin")) return false;
    for (size_t i = 0; i < size; ++i) {
        if (name[i] < ' ' || name[i] > '~') return false;
    }
    return true;
}

bool parseKey(const char* input, MeshPacket::GroupKey& key)
{
    key = {};
    MeshPacket::GroupKey decoded;
    const size_t size = strnlen(input, MaxKeyInput + 1);
    if (size == 32 || size == 64) {
        for (size_t i = 0; i < size; i += 2) {
            const int high = hex(input[i]);
            const int low = hex(input[i + 1]);
            if (high < 0 || low < 0) return false;
            decoded.bytes[decoded.size++] = high * 16 + low;
        }
    } else {
        size_t digits = size;
        while (digits && input[digits - 1] == '=') --digits;
        if (!((digits == 22 && (size == 22 || size == 24)) ||
              (digits == 43 && (size == 43 || size == 44)))) return false;
        uint32_t bits = 0;
        unsigned remaining = 0;
        for (size_t i = 0; i < digits; ++i) {
            const int digit = base64(input[i]);
            if (digit < 0) return false;
            bits = (bits << 6) | digit;
            remaining += 6;
            if (remaining >= 8) {
                remaining -= 8;
                decoded.bytes[decoded.size++] = bits >> remaining;
            }
        }
        if (bits & ((1U << remaining) - 1)) return false;
    }
    if (!MeshPacket::validGroupKey(decoded)) return false;
    key = decoded;
    return true;
}
}
