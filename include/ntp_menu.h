#pragma once

#include <Adafruit_GFX.h>

#include "device_clock.h"
#include "keypad_layout.h"

class NtpMenu {
public:
    void open();
    bool handleKey(Keypad::Key key, bool shifted);
    bool handleTap(int x, int y);
    bool takeRedraw();
    bool editing() const { return editing_; }
    void draw(Adafruit_GFX& display) const;

private:
    void edit();
    void save();
    void append(char ch);

    DeviceClock::Server draft_{};
    size_t length_ = 0;
    size_t selected_ = 0;
    bool editing_ = false;
    bool symbols_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
