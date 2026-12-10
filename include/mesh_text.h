#pragma once

#include <stddef.h>
#include <stdint.h>

namespace MeshText {
struct Emoji {
    uint32_t code;
    const char* utf8;
    uint8_t rows[7];
    const char* label;
};
constexpr size_t EmojiCount = 24;
extern const Emoji Emojis[EmojiCount];

uint32_t next(const char*& text);
const Emoji* emoji(uint32_t code);
char ascii(uint32_t code);
void eraseLast(char* text);
}
