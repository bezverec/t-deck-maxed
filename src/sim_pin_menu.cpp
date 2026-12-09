#include "sim_pin_menu.h"

#include "ui_layout.h"

namespace {
constexpr Ui::Rect Cancel{12, 274, 104, 29};
constexpr Ui::Rect Unlock{124, 274, 104, 29};
constexpr const char* KeyLabels[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "Del", "0", "Clear"};

Ui::Rect digitButton(int index)
{
    return {12 + index % 3 * 74, 108 + index / 3 * 34, 68, 30};
}
}

void SimPinMenu::clear()
{
    // Wipe the draft even when leaving the editor without submitting it.
    volatile char* bytes = pin_;
    for (unsigned i = 0; i < sizeof(pin_); ++i) bytes[i] = '\0';
    length_ = 0;
    showNotice("");
}

void SimPinMenu::showNotice(const char* notice)
{
    notice_ = notice;
    redraw_ = true;
}

SimPinMenu::Action SimPinMenu::handleKey(Keypad::Key key)
{
    if (key.normal == Keypad::Alt || key.normal == 27) return Action::Cancel;
    if (key.normal == Keypad::Enter) {
        if (length_ >= MinDigits) return Action::Unlock;
        showNotice("Enter at least 4 digits.");
    } else if (key.normal == Keypad::Delete && length_) {
        pin_[--length_] = '\0';
        showNotice("");
    } else {
        const char digit = key.symbol ? key.symbol : key.normal;
        if (digit >= '0' && digit <= '9' && length_ < MaxDigits) {
            pin_[length_++] = digit;
            showNotice("");
        }
    }
    return Action::None;
}

SimPinMenu::Action SimPinMenu::handleTap(int x, int y)
{
    if (Cancel.contains(x, y)) return Action::Cancel;
    if (Unlock.contains(x, y)) return handleKey({Keypad::Enter, 0, 0});
    for (int i = 0; i < 12; ++i) {
        if (!digitButton(i).contains(x, y)) continue;
        if (i == 11) clear();
        else return handleKey({i == 9 ? Keypad::Delete : KeyLabels[i][0], 0, 0});
        break;
    }
    return Action::None;
}

void SimPinMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 55);
    display.print("Enter your 4-8 digit SIM PIN.");
    display.setTextSize(2);
    display.setCursor(12, 78);
    for (unsigned i = 0; i < MaxDigits; ++i) display.print(i < length_ ? '*' : '_');
    for (int i = 0; i < 12; ++i) Ui::button(display, digitButton(i), KeyLabels[i]);
    display.setTextSize(1);
    display.setCursor(12, 251);
    display.print(notice_);
    Ui::button(display, Cancel, "Cancel");
    Ui::button(display, Unlock, "Unlock");
    display.setCursor(12, 308);
    display.print("Enter Unlock   Alt Cancel");
}

bool SimPinMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
