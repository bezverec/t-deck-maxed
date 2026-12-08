#pragma once

#include <Adafruit_GFX.h>
#include <GxEPD2.h>

namespace Ui {
struct Rect {
    int x;
    int y;
    int width;
    int height;

    bool contains(int px, int py) const
    {
        return px >= x && px < x + width && py >= y && py < y + height;
    }
};

inline void button(Adafruit_GFX& display, Rect rect, const char* text, bool selected = false)
{
    display.drawRect(rect.x, rect.y, rect.width, rect.height, GxEPD_BLACK);
    if (selected) {
        display.drawRect(rect.x + 2, rect.y + 2, rect.width - 4, rect.height - 4, GxEPD_BLACK);
    }
    display.setTextSize(1);
    display.setCursor(rect.x + (rect.width - static_cast<int>(strlen(text)) * 6) / 2,
                      rect.y + (rect.height - 8) / 2);
    display.print(text);
}
}
