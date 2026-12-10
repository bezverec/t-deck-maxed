#pragma once

#include <Adafruit_GFX.h>

#include "keypad_layout.h"

class ClockTools {
public:
    enum class Page { Clock, Stopwatch, Countdown };
    void open();
    Page page() const { return page_; }
    bool handleKey(Keypad::Key key, bool shifted = false);
    bool handleTap(int x, int y);
    void update();
    bool takeRedraw();
    bool takeReadoutRedraw();
    void draw(Adafruit_GFX& display) const;
    void drawReadout(Adafruit_GFX& display) const;
    bool countdownAlert() const { return pending_; }
    void dismissCountdown();
    int64_t countdownDeadline() const { return deadline_; }
    void printStatus() const;

private:
    void changePage(Page page);
    void toggle();
    void reset();
    void input(char digit);
    uint32_t displayedSeconds(int64_t now) const;

    Page page_ = Page::Clock;
    int64_t stopwatchStarted_ = -1;
    int64_t elapsed_ = 0;
    int64_t deadline_ = 0;
    int64_t remaining_ = 0;
    uint32_t secondsDisplayed_ = 0;
    char digits_[7] = "0500";
    bool replaceDigits_ = true;
    bool finished_ = false;
    bool pending_ = false;
    bool redraw_ = false;
    bool readoutRedraw_ = false;
    const char* notice_ = "";
};
