#pragma once

#include <Adafruit_DRV2605.h>
#include <Adafruit_GFX.h>

#include "device_clock.h"

class DeviceSettings {
public:
    void begin();
    void open();
    bool handleKey(char key);
    bool handleTap(int x, int y);
    bool ntpSelected() const { return row_ == NtpServers; }
    void update();
    bool takeRedraw();
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;

private:
    enum Row : uint8_t { DisplayLight, KeyboardLight, Vibrations, VibrationTest, TimeMode, NtpServers, RowCount };
    struct Values {
        uint8_t display;
        uint8_t keyboard;
        bool vibrations;
        DeviceClock::Mode timeMode;
    };

    void applyLights() const;
    bool save();
    bool enableMotor();
    bool disableMotor();
    void setVibrations(bool enabled);
    void playFeedback();
    bool playEffect(uint8_t waveform, bool test);

    Values values_{};
    Values saved_{};
    Row row_ = DisplayLight;
    const char* notice_ = "";
    Adafruit_DRV2605 motor_;
    bool motorReady_ = false;
    bool playing_ = false;
    bool testing_ = false;
    uint32_t started_ = 0;
    bool redraw_ = false;
};
