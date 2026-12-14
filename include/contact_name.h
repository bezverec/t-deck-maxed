#pragma once

#include "contacts.h"
#include "ui_layout.h"

namespace Contacts {
inline void drawName(Adafruit_GFX& display, int x, int y, const char* text, size_t columns, bool tail = false,
                     size_t rows = 1)
{
    if (tail) {
        size_t width = 0;
        for (const char* cursor = text; *cursor;) {
            nextGlyph(cursor);
            ++width;
        }
        while (width > columns) {
            nextGlyph(text);
            --width;
        }
    }
    for (size_t i = 0; *text && i < columns * rows; ++i) {
        const auto glyph = nextGlyph(text);
        const int left = x + 6 * (i % columns);
        const int top = y + 16 * (i / columns);
        if (i + 1 == columns * rows && *text) {
            display.drawChar(left, top, '.', GxEPD_BLACK, GxEPD_WHITE, 1);
            break;
        }
        display.drawChar(left, top, glyph.letter, GxEPD_BLACK, GxEPD_WHITE, 1);
        switch (glyph.accent) {
        case Accent::None: break;
        case Accent::Acute: display.drawLine(left + 2, top - 1, left + 3, top - 2, GxEPD_BLACK); break;
        case Accent::Caron:
            display.drawPixel(left + 1, top - 2, GxEPD_BLACK);
            display.drawPixel(left + 2, top - 1, GxEPD_BLACK);
            display.drawPixel(left + 3, top - 2, GxEPD_BLACK);
            break;
        case Accent::Ring: display.drawCircle(left + 2, top - 2, 1, GxEPD_BLACK); break;
        }
    }
}
}
