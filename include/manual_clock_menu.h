#pragma once

#include <Adafruit_GFX.h>

#include "device_clock.h"
#include "keypad_layout.h"

class ManualClockMenu {
public:
    void open();
    bool handleKey(Keypad::Key key, bool shifted);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    bool takeRedraw();

private:
    bool save();
    void append(char digit);
    void erase(bool all = false);

    static constexpr unsigned Digits = 12;
    char draft_[Digits + 1]{};
    unsigned length_ = 0;
    bool ambiguous_ = false;
    bool redraw_ = false;
    DeviceClock::ClockChoice choice_ = DeviceClock::ClockChoice::Unspecified;
    const char* notice_ = "";
};
