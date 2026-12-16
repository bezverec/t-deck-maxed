#pragma once

#include <Adafruit_DRV2605.h>
#include <Adafruit_GFX.h>

#include "device_clock.h"

class WifiMenu;

class DeviceSettings {
public:
    explicit DeviceSettings(WifiMenu& wifi) : wifi_(wifi) {}
    void begin();
    void open(bool keepSelection = false);
    void powerDown();
    void setLightsSuspended(bool suspended);
    void toggleLightPreview();
    void toggleLightHold();
    void stopLightPreview();
    bool lightOverrideActive() const { return lightOverride_ != LightOverride::None; }
    bool handleKey(char key);
    bool handleTap(int x, int y);
    bool ntpSelected() const { return row_ == NtpServers; }
    bool weatherSelected() const { return row_ == WeatherPlace; }
    bool audioSelected() const { return row_ == AudioSettings; }
    bool notificationsSelected() const { return row_ == Notifications; }
    bool meshSelected() const { return row_ == MeshSettings; }
    bool tileOrderSelected() const { return row_ == TileOrder; }
    bool manualClockSelected() const { return row_ == ManualClock; }
    bool subpageSelected() const
    {
        return ntpSelected() || weatherSelected() || audioSelected() || meshSelected() || tileOrderSelected() ||
               manualClockSelected() || notificationsSelected();
    }
    bool powerSaving() const { return values_.powerSaving; }
    bool gpsEnabled() const { return values_.gpsEnabled; }
    bool gpsOffWhenLocked() const { return values_.gpsOffWhenLocked; }
    bool wifiEnabled() const { return values_.wifiEnabled; }
    bool bluetoothEnabled() const { return values_.bluetoothEnabled; }
    void selectBluetooth() { row_ = BluetoothPower; redraw_ = true; }
    bool mobileDataEnabled() const { return values_.mobileDataEnabled; }
    void update();
    bool playNotificationVibration(bool call);
    bool notificationVibrating() const { return notifying_; }
    void stopNotificationVibration();
    bool takeRedraw();
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    void printPage() const;
    int firstRowOnPage() const;

private:
    enum class LightOverride : uint8_t { None, Timed, Held };
    enum Row : uint8_t { DisplayLight, KeyboardLight, Vibrations, VibrationTest, TimeMode, NtpServers,
                         WeatherPlace, LockMode, AudioSettings, MeshSettings, TileOrder, GpsPower, GpsOnLock,
                         ManualClock, WifiPower, WifiReconnect, MobileData, Notifications, BluetoothPower, RowCount };
    struct Values {
        uint8_t display;
        uint8_t keyboard;
        bool vibrations;
        DeviceClock::Mode timeMode;
        bool powerSaving;
        bool gpsEnabled;
        bool gpsOffWhenLocked;
        bool wifiEnabled;
        bool wifiAutoReconnect;
        bool mobileDataEnabled;
        bool bluetoothEnabled;
    };

    void applyLights() const;
    bool save();
    bool enableMotor();
    bool disableMotor();
    void setVibrations(bool enabled);
    void playFeedback();
    bool playEffect(uint8_t waveform, bool test);
    static int endOfPage(int first);

    WifiMenu& wifi_;
    Values values_{};
    Values saved_{};
    uint8_t legacyWeatherPlace_ = 0;
    bool lightsSuspended_ = false;
    LightOverride lightOverride_ = LightOverride::None;
    uint32_t lightPreviewStarted_ = 0;
    Row row_ = DisplayLight;
    const char* notice_ = "";
    Adafruit_DRV2605 motor_;
    bool motorReady_ = false;
    bool playing_ = false;
    bool testing_ = false;
    bool notifying_ = false;
    uint32_t started_ = 0;
    bool redraw_ = false;
};
