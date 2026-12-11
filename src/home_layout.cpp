#include "home_layout.h"

#include <Arduino.h>
#include <Preferences.h>
#include <algorithm>

#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr char StorageNamespace[] = "tdeck-ui";
constexpr char OrderKey[] = "home-order-v2";
constexpr char LegacyOrderKey[] = "home-order";
constexpr Home::App LegacyDefaultOrder[] = {
    Home::App::Wifi, Home::App::Settings, Home::App::Diagnostics, Home::App::Radio, Home::App::Recorder,
    Home::App::Files, Home::App::Calculator, Home::App::Messages, Home::App::Contacts, Home::App::About,
    Home::App::Web, Home::App::PowerOff, Home::App::Phone, Home::App::Clock, Home::App::Weather,
    Home::App::Notepad, Home::App::Calendar, Home::App::Gemini,
};
constexpr int VisibleRows = 6;
constexpr int LastPage = Home::AppCount - VisibleRows;
constexpr Ui::Rect Previous{12, 225, 58, 28};
constexpr Ui::Rect Cancel{91, 225, 58, 28};
constexpr Ui::Rect Next{170, 225, 58, 28};
constexpr Ui::Rect Up{12, 261, 44, 32};
constexpr Ui::Rect Down{62, 261, 44, 32};
constexpr Ui::Rect Defaults{112, 261, 62, 32};
constexpr Ui::Rect Save{180, 261, 48, 32};

Ui::Rect tileRow(int slot)
{
    return {12, 46 + slot * 26, 216, 24};
}
}

void HomeLayout::begin()
{
    Preferences storage;
    if (!storage.begin(StorageNamespace, true)) {
        return;
    }
    const bool legacy = !storage.isKey(OrderKey);
    const char* key = legacy ? LegacyOrderKey : OrderKey;
    if (legacy && !storage.isKey(key)) return;
    Home::App stored[32];
    const size_t size = storage.getBytesLength(key);
    if (!size || size > sizeof(stored) || storage.getBytes(key, stored, sizeof(stored)) != size) {
        return;
    }
    const size_t count = size / sizeof(*stored);
    // Older default layouts are prefixes of this order, apart from the retired SMS tile.
    // The new key lets users explicitly restore the old sequence as a custom layout.
    const auto* end = stored + count;
    if (legacy) {
        const auto* withoutSms = std::remove(stored, stored + count, static_cast<Home::App>('j'));
        const size_t legacyCount = withoutSms - stored;
        if (legacyCount <= sizeof(LegacyDefaultOrder) / sizeof(*LegacyDefaultOrder) &&
            std::equal(LegacyDefaultOrder, LegacyDefaultOrder + legacyCount, stored)) return;
        end = withoutSms;
    }

    auto next = order_.begin();
    const auto append = [&](Home::App app) {
        if (std::find(order_.begin(), next, app) == next) {
            *next++ = app;
        }
    };
    const Home::App* begin = stored;
    const bool hasGemini = std::find(begin, end, Home::App::Gemini) != end;
    for (const auto* app = begin; app != end; ++app) {
        const auto candidate = *app == Home::App::Web && !hasGemini ? Home::App::Gemini : *app;
        if (std::find(Home::DefaultOrder.begin(), Home::DefaultOrder.end(), candidate) != Home::DefaultOrder.end()) {
            append(candidate);
        }
    }
    // Ignore retired IDs and place apps missing from an older save at the end.
    for (auto app : Home::DefaultOrder) {
        append(app);
    }
}

void HomeLayout::open()
{
    draft_ = order_;
    row_ = first_ = 0;
    saveFailed_ = false;
    redraw_ = true;
}

void HomeLayout::select(int row)
{
    row_ = constrain(row, 0, Home::AppCount - 1);
    first_ = constrain(first_, row_ - VisibleRows + 1, row_);
    redraw_ = true;
}

void HomeLayout::browse(int direction)
{
    first_ = constrain(first_ + direction * VisibleRows, 0, LastPage);
    select(constrain(row_, first_, first_ + VisibleRows - 1));
}

void HomeLayout::move(int direction)
{
    const int next = row_ + direction;
    if (next >= 0 && next < Home::AppCount) {
        std::swap(draft_[row_], draft_[next]);
        select(next);
    }
}

bool HomeLayout::save()
{
    if (draft_ == order_) {
        return true;
    }
    Preferences storage;
    if (!storage.begin(StorageNamespace) || storage.putBytes(OrderKey, draft_.data(), draft_.size()) != draft_.size()) {
        saveFailed_ = redraw_ = true;
        return false;
    }
    order_ = draft_;
    return true;
}

bool HomeLayout::handleKey(char key)
{
    switch (key) {
    case 'w': select(row_ - 1); break;
    case 's': select(row_ + 1); break;
    case 'a': move(-1); break;
    case 'd': move(1); break;
    case 'q': browse(-1); break;
    case 'p': browse(1); break;
    case 'r':
        draft_ = Home::DefaultOrder;
        row_ = first_ = 0;
        saveFailed_ = false;
        redraw_ = true;
        break;
    case Keypad::Enter: return save();
    case Keypad::Delete: return true;
    }
    return false;
}

bool HomeLayout::handleTap(int x, int y)
{
    if (Up.contains(x, y)) return handleKey('a');
    if (Down.contains(x, y)) return handleKey('d');
    if (Defaults.contains(x, y)) return handleKey('r');
    if (Save.contains(x, y)) return handleKey(Keypad::Enter);
    if (Previous.contains(x, y) && first_) return handleKey('q');
    if (Next.contains(x, y) && first_ < LastPage) return handleKey('p');
    if (Cancel.contains(x, y)) return handleKey(Keypad::Delete);
    for (int slot = 0; slot < VisibleRows; ++slot) {
        if (tileRow(slot).contains(x, y)) {
            select(first_ + slot);
            break;
        }
    }
    return false;
}

void HomeLayout::draw(Adafruit_GFX& display, const char* (*label)(Home::App)) const
{
    display.setTextSize(1);
    for (int slot = 0; slot < VisibleRows; ++slot) {
        const int index = first_ + slot;
        const auto row = tileRow(slot);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (row_ == index) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        display.setCursor(row.x + 12, row.y + 8);
        display.print(index + 1);
        display.setCursor(row.x + 38, row.y + 8);
        display.print(label(draft_[index]));
    }
    if (first_) Ui::button(display, Previous, "Prev");
    if (first_ < LastPage) Ui::button(display, Next, "Next");
    Ui::button(display, Cancel, "Cancel");
    Ui::button(display, Up, "Up");
    Ui::button(display, Down, "Down");
    Ui::button(display, Defaults, "Default");
    Ui::button(display, Save, "Save");
    display.setCursor(12, 302);
    display.print(saveFailed_ ? "Could not save tile order." : "W/S Select  A/D Move  Enter Save");
}

bool HomeLayout::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
