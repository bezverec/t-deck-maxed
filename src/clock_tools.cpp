#include "clock_tools.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <algorithm>

#include "ui_layout.h"

namespace {
constexpr int64_t Second = 1000000;
constexpr Ui::Rect ClockButton{12, 271, 52, 33};
constexpr Ui::Rect StopwatchButton{70, 271, 76, 33};
constexpr Ui::Rect CountdownButton{152, 271, 76, 33};
constexpr Ui::Rect StartButton{12, 225, 102, 32};
constexpr Ui::Rect ResetButton{126, 225, 102, 32};

Ui::Rect digitButton(int index)
{
    return {12 + index % 6 * 36, 152 + index / 6 * 32, 31, 28};
}

bool digit(char ch) { return ch >= '0' && ch <= '9'; }

unsigned packedTime(const char* digits)
{
    unsigned value = 0;
    while (*digits) value = value * 10 + *digits++ - '0';
    return value;
}

uint32_t secondsFor(unsigned packed)
{
    return packed / 10000 * 3600 + packed / 100 % 100 * 60 + packed % 100;
}

void centered(Adafruit_GFX& display, int y, const char* text, int scale = 1)
{
    display.setTextSize(scale);
    display.setCursor((display.width() - strlen(text) * 6 * scale) / 2, y);
    display.print(text);
}
}

void ClockTools::open()
{
    changePage(Page::Clock);
}

void ClockTools::changePage(Page page)
{
    page_ = page;
    notice_ = "";
    redraw_ = true;
}

uint32_t ClockTools::displayedSeconds(int64_t now) const
{
    if (page_ == Page::Stopwatch) {
        const int64_t running = stopwatchStarted_ >= 0 ? now - stopwatchStarted_ : 0;
        return std::min<int64_t>((elapsed_ + running) / Second, 99 * 3600 + 59 * 60 + 59);
    }
    const int64_t us = deadline_ ? std::max<int64_t>(0, deadline_ - now) : remaining_;
    if (us || finished_) return (us + Second - 1) / Second;
    return secondsFor(packedTime(digits_));
}

void ClockTools::toggle()
{
    const auto now = esp_timer_get_time();
    if (page_ == Page::Stopwatch) {
        if (stopwatchStarted_ < 0) stopwatchStarted_ = now;
        else {
            elapsed_ += now - stopwatchStarted_;
            stopwatchStarted_ = -1;
        }
    } else if (deadline_) {
        remaining_ = std::max<int64_t>(0, deadline_ - now);
        deadline_ = 0;
    } else {
        if (!remaining_) {
            const unsigned packed = packedTime(digits_);
            if (!packed || packed % 100 > 59 || packed / 100 % 100 > 59) {
                notice_ = "Enter a valid duration.";
                return;
            }
            remaining_ = secondsFor(packed) * Second;
        }
        finished_ = pending_ = false;
        deadline_ = now + remaining_;
    }
    notice_ = "";
}

void ClockTools::reset()
{
    if (page_ == Page::Stopwatch) {
        stopwatchStarted_ = -1;
        elapsed_ = 0;
    } else {
        deadline_ = remaining_ = 0;
        finished_ = pending_ = false;
        replaceDigits_ = true;
    }
    notice_ = "";
}

void ClockTools::input(char ch)
{
    size_t length = strlen(digits_);
    if (ch == Keypad::Delete) {
        if (length) digits_[length - 1] = 0;
    } else {
        if (replaceDigits_) length = 0;
        if (length < sizeof(digits_) - 1) {
            digits_[length] = ch;
            digits_[length + 1] = 0;
        }
    }
    replaceDigits_ = false;
    notice_ = "";
}

bool ClockTools::handleKey(Keypad::Key key, bool shifted)
{
    update();
    const char ch = key.normal;
    const bool enteringDuration = page_ == Page::Countdown && !deadline_ && !remaining_ && !finished_;
    const char number = shifted && digit(key.symbol) ? key.symbol : ch;
    if (enteringDuration && (digit(number) || ch == Keypad::Delete)) {
        input(ch == Keypad::Delete ? ch : number);
        redraw_ = true;
    } else if (ch == 27 || (ch == Keypad::Delete && page_ == Page::Clock)) {
        if (page_ == Page::Clock) return true;
        changePage(Page::Clock);
    } else if (ch == 's') {
        changePage(Page::Stopwatch);
    } else if (ch == 'c') {
        changePage(Page::Countdown);
    } else if (ch == 't') {
        changePage(Page::Clock);
    } else if (page_ != Page::Clock) {
        if (ch == Keypad::Enter) {
            toggle();
        } else if (ch == 'r') {
            reset();
        } else if (ch == Keypad::Delete) {
            changePage(Page::Clock);
        } else {
            return false;
        }
        redraw_ = true;
    }
    return false;
}

bool ClockTools::handleTap(int x, int y)
{
    const auto press = [this](char ch) { return handleKey({ch, 0, 0}); };
    if (ClockButton.contains(x, y)) return press('t');
    if (StopwatchButton.contains(x, y)) return press('s');
    if (CountdownButton.contains(x, y)) return press('c');
    if (page_ == Page::Clock) return false;
    if (StartButton.contains(x, y)) return press(Keypad::Enter);
    if (ResetButton.contains(x, y)) return press('r');
    if (page_ == Page::Countdown && !deadline_ && !remaining_ && !finished_) {
        constexpr char keys[] = "1234567890\b";
        for (int i = 0; keys[i]; ++i) if (digitButton(i).contains(x, y)) return press(keys[i]);
    }
    return false;
}

void ClockTools::update()
{
    const auto now = esp_timer_get_time();
    if (deadline_ && now >= deadline_) {
        deadline_ = remaining_ = 0;
        finished_ = pending_ = true;
        redraw_ = true;
        Serial.println("Clock | Countdown finished");
    }
    if (page_ != Page::Clock) {
        const uint32_t seconds = displayedSeconds(now);
        readoutRedraw_ |= seconds != secondsDisplayed_;
        secondsDisplayed_ = seconds;
    }
}

void ClockTools::dismissCountdown()
{
    pending_ = false;
    redraw_ = true;
}

void ClockTools::drawReadout(Adafruit_GFX& display) const
{
    const uint32_t seconds = displayedSeconds(esp_timer_get_time());
    const unsigned packed = page_ == Page::Countdown && !deadline_ && !remaining_ && !finished_ ?
        packedTime(digits_) : seconds / 3600 * 10000 + (seconds / 60 % 60) * 100 + seconds % 60;
    char text[9];
    snprintf(text, sizeof(text), "%02u:%02u:%02u", packed / 10000, packed / 100 % 100, packed % 100);
    centered(display, 72, text, 4);
}

void ClockTools::draw(Adafruit_GFX& display) const
{
    Ui::button(display, ClockButton, "T Clock", page_ == Page::Clock);
    Ui::button(display, StopwatchButton, "S Stopwatch", page_ == Page::Stopwatch);
    Ui::button(display, CountdownButton, "C Countdown", page_ == Page::Countdown);
    if (page_ == Page::Clock) return;
    drawReadout(display);
    const bool stopwatch = page_ == Page::Stopwatch;
    const bool running = stopwatch ? stopwatchStarted_ >= 0 : deadline_ != 0;
    const bool paused = stopwatch ? elapsed_ != 0 : remaining_ != 0 && !running;
    if (stopwatch) centered(display, 120, running ? "Stopwatch running" : paused ? "Stopwatch paused" : "Stopwatch");
    else if (running) centered(display, 120, "Countdown running");
    else if (finished_) centered(display, 120, "Countdown finished");
    else if (paused) centered(display, 120, "Countdown paused");
    else {
        centered(display, 120, "HHMMSS (Shift + number)");
        constexpr char keys[] = "1234567890";
        for (int i = 0; keys[i]; ++i) {
            const char text[] = {keys[i], 0};
            Ui::button(display, digitButton(i), text);
        }
        Ui::button(display, digitButton(10), "Del");
    }
    if (*notice_) centered(display, 212, notice_);
    Ui::button(display, StartButton, running ? "Pause" : paused ? "Resume" : "Start");
    Ui::button(display, ResetButton, "R Reset");
}

bool ClockTools::takeRedraw()
{
    const bool value = redraw_;
    redraw_ = false;
    return value;
}

bool ClockTools::takeReadoutRedraw()
{
    const bool value = readoutRedraw_;
    readoutRedraw_ = false;
    return value;
}

void ClockTools::printStatus() const
{
    Serial.printf("Clock tools | Page: %u | Seconds: %lu | Stopwatch running: %s | Countdown running: %s | Done: %s\n",
                  static_cast<unsigned>(page_), static_cast<unsigned long>(displayedSeconds(esp_timer_get_time())),
                  stopwatchStarted_ >= 0 ? "yes" : "no", deadline_ ? "yes" : "no", finished_ ? "yes" : "no");
}
