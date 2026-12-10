#pragma once

#include <Adafruit_GFX.h>

#include "card_export.h"

class SmsMenu;

class ExportMenu {
public:
    ExportMenu(const PhoneHistory& history, const SmsMenu& sms) : history_(history), sms_(sms) {}
    void open();
    bool handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    void select(int row);
    void save();

    const PhoneHistory& history_;
    const SmsMenu& sms_;
    CardExport::Result result_{};
    int selected_ = 0;
    bool attempted_ = false;
    bool redraw_ = false;
};
