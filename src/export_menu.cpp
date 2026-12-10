#include "export_menu.h"

#include <Arduino.h>

#include "card_recordings.h"
#include "sms_menu.h"
#include "ui_layout.h"

namespace {
using CardExport::Dataset;
using CardExport::Status;
constexpr int Count = static_cast<int>(Dataset::Count);
constexpr Ui::Rect Back{12, 274, 100, 31};
constexpr Ui::Rect Save{128, 274, 100, 31};

Ui::Rect row(int index) { return {12, 65 + index * 36, 216, 32}; }
}

void ExportMenu::open()
{
    selected_ = 0;
    attempted_ = false;
    redraw_ = true;
}

void ExportMenu::select(int index)
{
    if (index >= 0 && index < Count && selected_ != index) {
        selected_ = index;
        attempted_ = false;
        redraw_ = true;
    }
}

void ExportMenu::save()
{
    result_ = CardExport::save(static_cast<Dataset>(selected_), history_, sms_.exportInbox());
    attempted_ = redraw_ = true;
    printStatus();
}

bool ExportMenu::handleKey(char key)
{
    if (key == Keypad::Delete || key == 27) return true;
    if (key == 'w') select(selected_ - 1);
    if (key == 's') select(selected_ + 1);
    if (key == Keypad::Enter) save();
    return false;
}

bool ExportMenu::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return true;
    if (Save.contains(x, y)) save();
    for (int i = 0; i < Count; ++i) {
        if (row(i).contains(x, y)) {
            select(i);
            break;
        }
    }
    return false;
}

void ExportMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 46);
    display.print("Unencrypted files in /exports");
    for (int i = 0; i < Count; ++i) {
        const auto bounds = row(i);
        const auto dataset = static_cast<Dataset>(i);
        display.drawRect(bounds.x, bounds.y, bounds.width, bounds.height, GxEPD_BLACK);
        if (selected_ == i) display.fillRect(bounds.x + 1, bounds.y + 1, 4, bounds.height - 2, GxEPD_BLACK);
        display.setCursor(bounds.x + 9, bounds.y + 5);
        display.print(CardExport::label(dataset));
        display.setCursor(bounds.x + 9, bounds.y + 18);
        display.print(CardExport::description(dataset));
    }
    display.setCursor(12, 220);
    if (!attempted_) {
        display.print(CardRecordings::mounted() ? "W/S Select  Enter Export" : "Insert a microSD card.");
    } else {
        if (result_.status == Status::SourceUnavailable && selected_ == static_cast<int>(Dataset::Sms)) {
            display.print("Open SMS and refresh first.");
        } else {
            display.print(CardExport::statusLabel(result_.status));
        }
        if (result_.status == Status::Ok) {
            display.printf(" (%u)", result_.records);
            display.setCursor(12, 237);
            display.print(result_.name);
            if (result_.limited) {
                display.setCursor(12, 251);
                display.print("Saved the newest inbox entries.");
            }
        } else if (result_.status == Status::NoCard || result_.status == Status::IoError) {
            display.setCursor(12, 237);
            display.print("Check card in Files > Rescan.");
        }
    }
    Ui::button(display, Back, "Back");
    Ui::button(display, Save, "Export");
}

void ExportMenu::printStatus() const
{
    Serial.printf("Export | %s | %s", CardExport::label(static_cast<Dataset>(selected_)),
                  attempted_ ? CardExport::statusLabel(result_.status) : "Ready");
    if (attempted_ && result_.status == Status::Ok) {
        Serial.printf(" | Records: %u | Limited: %s", result_.records, result_.limited ? "yes" : "no");
    }
    Serial.println();
}

bool ExportMenu::takeRedraw()
{
    const bool value = redraw_;
    redraw_ = false;
    return value;
}
