#pragma once

#include <Adafruit_GFX.h>

#include "keypad_layout.h"

class SimPinMenu {
public:
    enum class Action { None, Cancel, Unlock };

    void clear();
    const char* pin() const { return pin_; }
    void showNotice(const char* notice);
    Action handleKey(Keypad::Key key);
    Action handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    bool takeRedraw();

private:
    static constexpr unsigned MinDigits = 4;
    static constexpr unsigned MaxDigits = 8;
    char pin_[MaxDigits + 1]{};
    unsigned length_ = 0;
    const char* notice_ = "";
    bool redraw_ = false;
};
