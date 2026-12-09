#include "mesh_text.h"

#include <string.h>

namespace MeshText {
// 7 by 7 monochrome glyphs for the e-paper renderer.
const Emoji Emojis[EmojiCount] = {
    {0x1f642, "\xf0\x9f\x99\x82", {0x1c, 0x22, 0x49, 0x41, 0x55, 0x22, 0x1c}},  // Smile
    {0x1f44d, "\xf0\x9f\x91\x8d", {0x08, 0x14, 0x14, 0x67, 0x55, 0x55, 0x7e}},  // Thumbs up
    {0x2764, "\xe2\x9d\xa4\xef\xb8\x8f", {0x36, 0x7f, 0x7f, 0x7f, 0x3e, 0x1c, 0x08}},  // Heart
    {0x1f602, "\xf0\x9f\x98\x82", {0x1c, 0x22, 0x55, 0x41, 0x77, 0x2a, 0x1c}},  // Laughter
    {0x1f44e, "\xf0\x9f\x91\x8e", {0x7e, 0x55, 0x55, 0x67, 0x14, 0x14, 0x08}},  // Thumbs down
    {0x1f622, "\xf0\x9f\x98\xa2", {0x1c, 0x22, 0x49, 0x43, 0x5d, 0x22, 0x1c}},  // Sad
    {0x1f525, "\xf0\x9f\x94\xa5", {0x08, 0x18, 0x2a, 0x66, 0x6f, 0x77, 0x3e}},  // Fire
    {0x1f4a9, "\xf0\x9f\x92\xa9", {0x18, 0x0c, 0x3e, 0x55, 0x7f, 0x5d, 0x3e}},  // Poop
};

uint32_t next(const char*& text)
{
    const auto first = static_cast<uint8_t>(*text);
    if (!first) return 0;
    ++text;
    if (first < 0x80) return first;
    const unsigned extra = first >= 0xf0 && first <= 0xf4 ? 3 :
                           first >= 0xe0 && first <= 0xef ? 2 :
                           first >= 0xc2 && first <= 0xdf ? 1 : 0;
    if (!extra) return '?';
    uint32_t value = first & (0x7f >> (extra + 1));
    for (unsigned i = 0; i < extra; ++i) {
        const auto byte = static_cast<uint8_t>(*text);
        if ((byte & 0xc0) != 0x80) return '?';
        value = (value << 6) | (byte & 0x3f);
        ++text;
    }
    if ((extra == 2 && value < 0x800) || (extra == 3 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) return '?';
    return value;
}

const Emoji* emoji(uint32_t code)
{
    if (code == 0x1f600 || code == 0x1f603 || code == 0x1f60a || code == 0x263a) return &Emojis[0];
    if (code == 0x1f923) return &Emojis[3];
    if (code == 0x1f62d || code == 0x1f641) return &Emojis[5];
    for (const auto& glyph : Emojis) {
        if (glyph.code == code) return &glyph;
    }
    return nullptr;
}

char ascii(uint32_t code)
{
    if (code >= ' ' && code <= '~') return static_cast<char>(code);
    if (code == '\n' || code == '\r' || code == '\t') return ' ';
    constexpr uint16_t Lower[] = {0xe1,0x10d,0x10f,0xe9,0x11b,0xed,0x148,0xf3,0x159,0x161,0x165,0xfa,0x16f,0xfd,0x17e};
    constexpr uint16_t Upper[] = {0xc1,0x10c,0x10e,0xc9,0x11a,0xcd,0x147,0xd3,0x158,0x160,0x164,0xda,0x16e,0xdd,0x17d};
    constexpr char Letters[] = "acdeeinorstuuyz";
    for (size_t i = 0; i < sizeof(Letters) - 1; ++i) {
        if (code == Lower[i]) return Letters[i];
        if (code == Upper[i]) return Letters[i] - 'a' + 'A';
    }
    return '?';
}

void eraseLast(char* text)
{
    size_t length = strlen(text);
    if (!length) return;
    // The heart picker includes a variation selector. Remove it with the base glyph.
    if (length >= 3 && (strcmp(text + length - 3, "\xef\xb8\x8f") == 0 ||
                        strcmp(text + length - 3, "\xef\xb8\x8e") == 0)) length -= 3;
    if (length) {
        --length;
        while (length && (static_cast<uint8_t>(text[length]) & 0xc0) == 0x80) --length;
    }
    text[length] = '\0';
}
}
