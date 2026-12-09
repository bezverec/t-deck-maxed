#include "manual_clock_menu.h"

#include <Arduino.h>

#include "ui_layout.h"

namespace {
using DeviceClock::ClockChoice;
constexpr Ui::Rect Back{12, 274, 96, 29};
constexpr Ui::Rect Save{132, 274, 96, 29};
constexpr Ui::Rect Standard{12, 119, 96, 37};
constexpr Ui::Rect Daylight{132, 119, 96, 37};
constexpr const char* KeyLabels[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "Del", "0", "Clear"};

Ui::Rect digitButton(int index)
{
    return {12 + index % 3 * 74, 108 + index / 3 * 34, 68, 30};
}

bool isDigit(char ch)
{
    return ch >= '0' && ch <= '9';
}

int number(const char* digits, unsigned count)
{
    int result = 0;
    for (unsigned i = 0; i < count; ++i) result = result * 10 + digits[i] - '0';
    return result;
}
}

void ManualClockMenu::open()
{
    erase(true);
}

void ManualClockMenu::append(char digit)
{
    if (length_ == Digits) return;
    draft_[length_++] = digit;
    draft_[length_] = '\0';
    notice_ = "";
    redraw_ = true;
}

void ManualClockMenu::erase(bool all)
{
    length_ = all ? 0 : (length_ ? length_ - 1 : 0);
    draft_[length_] = '\0';
    ambiguous_ = false;
    choice_ = ClockChoice::Unspecified;
    notice_ = "";
    redraw_ = true;
}

bool ManualClockMenu::save()
{
    redraw_ = true;
    if (length_ != Digits) {
        notice_ = "Enter all 12 digits first.";
        return false;
    }
    const DeviceClock::LocalTime local{
        number(draft_ + 4, 4), number(draft_ + 2, 2), number(draft_, 2),
        number(draft_ + 8, 2), number(draft_ + 10, 2),
    };
    switch (DeviceClock::setLocalTime(local, choice_)) {
    case DeviceClock::SetResult::Ok:
        DeviceClock::printStatus();
        return true;
    case DeviceClock::SetResult::Invalid: notice_ = "Invalid date or time."; break;
    case DeviceClock::SetResult::Nonexistent: notice_ = "Invalid time or skipped by DST."; break;
    case DeviceClock::SetResult::Ambiguous:
        ambiguous_ = true;
        notice_ = "This time occurs twice.";
        break;
    case DeviceClock::SetResult::Failed: notice_ = "Could not set the clock."; break;
    }
    Serial.printf("Manual clock | %s\n", notice_);
    return false;
}

bool ManualClockMenu::handleKey(Keypad::Key key, bool shifted)
{
    if (key.normal == Keypad::Alt || key.normal == 27) return true;
    if (key.normal == Keypad::Enter) return save();
    if (key.normal == Keypad::Delete) {
        erase(shifted);
    } else if (ambiguous_) {
        if (key.normal == 'a' || key.normal == 'd') {
            choice_ = key.normal == 'a' ? ClockChoice::Standard : ClockChoice::Daylight;
            redraw_ = true;
        }
    } else if (isDigit(key.normal) || isDigit(key.symbol)) {
        append(isDigit(key.normal) ? key.normal : key.symbol);
    }
    return false;
}

bool ManualClockMenu::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return true;
    if (Save.contains(x, y)) return save();
    if (ambiguous_) {
        if (Standard.contains(x, y)) handleKey({'a', 0, 0}, false);
        if (Daylight.contains(x, y)) handleKey({'d', 0, 0}, false);
        return false;
    }
    for (int i = 0; i < 12; ++i) {
        if (!digitButton(i).contains(x, y)) continue;
        if (i == 9 || i == 11) erase(i == 11);
        else append(KeyLabels[i][0]);
        break;
    }
    return false;
}

void ManualClockMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 50);
    display.print("Local time  ");
    display.print(DeviceClock::modeLabel(DeviceClock::currentMode()));
    display.setCursor(12, 66);
    display.print("DD.MM.YYYY HH:MM");
    char time[] = "__.__.____ __:__";
    const unsigned positions[] = {0, 1, 3, 4, 6, 7, 8, 9, 11, 12, 14, 15};
    for (unsigned i = 0; i < length_; ++i) time[positions[i]] = draft_[i];
    display.setTextSize(2);
    display.setCursor(12, 83);
    display.print(time);

    if (ambiguous_) {
        Ui::button(display, Standard, "CET (A)", choice_ == ClockChoice::Standard);
        Ui::button(display, Daylight, "CEST (D)", choice_ == ClockChoice::Daylight);
    } else {
        for (int i = 0; i < 12; ++i) Ui::button(display, digitButton(i), KeyLabels[i]);
    }
    display.setTextSize(1);
    display.setCursor(12, 257);
    display.print(notice_);
    Ui::button(display, Back, "Cancel");
    Ui::button(display, Save, "Save");
    display.setCursor(12, 308);
    display.print("Enter Save   Alt Cancel");
}

bool ManualClockMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
