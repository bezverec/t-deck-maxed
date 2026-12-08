#include "ntp_menu.h"

#include "ui_layout.h"

namespace {
const char* const Names[] = {"Primary", "Backup 1", "Backup 2", "Backup 3"};
const char* const Keys[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm.-"};
constexpr Ui::Rect Back{12, 263, 65, 34};
constexpr Ui::Rect Erase{87, 263, 65, 34};
constexpr Ui::Rect Save{162, 263, 66, 34};

Ui::Rect serverRow(int index)
{
    return {12, 52 + index * 49, 216, 42};
}

Ui::Rect keyCell(int row, int column)
{
    return {12 + column * 22, 126 + row * 30, 20, 27};
}

void line(Adafruit_GFX& display, int x, int y, const char* text)
{
    display.setCursor(x, y);
    display.print(text);
}
}

void NtpMenu::open()
{
    selected_ = 0;
    editing_ = false;
    notice_ = "";
    redraw_ = true;
}

void NtpMenu::edit()
{
    draft_ = DeviceClock::servers()[selected_];
    length_ = strlen(draft_.data());
    editing_ = true;
    symbols_ = false;
    notice_ = "";
    redraw_ = true;
}

void NtpMenu::save()
{
    if ((length_ || selected_ == 0) && !DeviceClock::validServer(draft_.data())) {
        notice_ = selected_ == 0 && !length_ ? "Primary server is required." : "Use a host name or IPv4 address.";
    } else {
        auto servers = DeviceClock::servers();
        servers[selected_].fill('\0');
        strlcpy(servers[selected_].data(), draft_.data(), servers[selected_].size());
        if (DeviceClock::setServers(servers)) {
            editing_ = false;
            notice_ = "";
        } else {
            notice_ = "Could not save server.";
        }
    }
    redraw_ = true;
}

void NtpMenu::append(char ch)
{
    if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '.') {
        if (length_ < draft_.size() - 1) {
            draft_[length_++] = ch;
            draft_[length_] = '\0';
            notice_ = "";
        } else {
            notice_ = "Server name is too long.";
        }
        redraw_ = true;
    }
}

bool NtpMenu::handleKey(Keypad::Key key, bool shifted)
{
    if (!editing_) {
        if (key.normal == Keypad::Delete) {
            return true;
        }
        if (key.normal == Keypad::Enter) {
            edit();
        } else if (key.normal == 'w' && selected_ > 0) {
            --selected_;
            redraw_ = true;
        } else if (key.normal == 's' && selected_ + 1 < DeviceClock::ServerCount) {
            ++selected_;
            redraw_ = true;
        }
        return false;
    }

    switch (key.normal) {
    case Keypad::Enter: save(); break;
    case Keypad::Alt:
    case 27:
        editing_ = false;
        redraw_ = true;
        break;
    case Keypad::Sym:
        symbols_ = !symbols_;
        redraw_ = true;
        break;
    case Keypad::Delete:
        if (shifted) {
            length_ = 0;
        } else if (length_) {
            --length_;
        }
        draft_[length_] = '\0';
        notice_ = "";
        redraw_ = true;
        break;
    default: append(symbols_ || shifted ? key.symbol : key.normal); break;
    }
    return false;
}

bool NtpMenu::handleTap(int x, int y)
{
    if (!editing_) {
        for (size_t i = 0; i < DeviceClock::ServerCount; ++i) {
            if (serverRow(i).contains(x, y)) {
                selected_ = i;
                edit();
                return false;
            }
        }
        return Back.contains(x, y);
    }

    if (Back.contains(x, y)) {
        handleKey({27, 0, 0}, false);
    } else if (Erase.contains(x, y)) {
        handleKey({Keypad::Delete, 0, 0}, false);
    } else if (Save.contains(x, y)) {
        save();
    } else {
        for (size_t row = 0; row < sizeof(Keys) / sizeof(Keys[0]); ++row) {
            for (size_t column = 0; Keys[row][column]; ++column) {
                if (keyCell(row, column).contains(x, y)) {
                    append(Keys[row][column]);
                    return false;
                }
            }
        }
    }
    return false;
}

bool NtpMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

void NtpMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (!editing_) {
        const auto& servers = DeviceClock::servers();
        for (size_t i = 0; i < servers.size(); ++i) {
            const auto rect = serverRow(i);
            display.drawRect(rect.x, rect.y, rect.width, rect.height, GxEPD_BLACK);
            if (i == selected_) {
                display.fillRect(rect.x + 1, rect.y + 1, 4, rect.height - 2, GxEPD_BLACK);
            }
            line(display, rect.x + 10, rect.y + 8, Names[i]);
            String host = servers[i][0] ? servers[i].data() : "Disabled";
            if (host.length() > 32) {
                host = host.substring(0, 29) + "...";
            }
            line(display, rect.x + 10, rect.y + 24, host.c_str());
        }
        Ui::button(display, Back, "Back");
        line(display, 12, 305, "W/S Move  Enter Edit  Del Back");
        return;
    }

    line(display, 12, 54, Names[selected_]);
    display.drawRect(12, 69, 216, 28, GxEPD_BLACK);
    display.setCursor(17, 79);
    if (length_ > 33) {
        display.print("...");
    }
    display.print(draft_.data() + (length_ > 33 ? length_ - 30 : 0));
    line(display, 12, 104, symbols_ ? "Mode: numbers and symbols" : "Mode: letters");
    for (size_t row = 0; row < sizeof(Keys) / sizeof(Keys[0]); ++row) {
        for (size_t column = 0; Keys[row][column]; ++column) {
            const char label[] = {Keys[row][column], '\0'};
            Ui::button(display, keyCell(row, column), label);
        }
    }
    line(display, 12, 249, notice_);
    Ui::button(display, Back, "Cancel");
    Ui::button(display, Erase, "Erase");
    Ui::button(display, Save, "Save");
    line(display, 12, 305, "Alt Cancel  Sym  Shift+Del Clear");
}
