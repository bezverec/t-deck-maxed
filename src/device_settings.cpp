#include "device_settings.h"

#include <Arduino.h>
#include <GxEPD2.h>
#include <Preferences.h>
#include <Wire.h>
#include <algorithm>

#include "board_io.h"
#include "board_pins.h"
#include "gps_status.h"
#include "keypad_layout.h"
#include "ui_layout.h"
#include "weather.h"
#include "wifi_menu.h"

namespace {
constexpr char SettingsNamespace[] = "tdeck-ui";
constexpr char SettingsKey[] = "settings-v1";
constexpr char PowerSavingKey[] = "power-save";
constexpr char GpsSettingsKey[] = "gps-mode";
constexpr char NetworkSettingsKey[] = "network-mode";
constexpr uint8_t GpsDisabled = 1U << 0;
constexpr uint8_t GpsOffOnLock = 1U << 1;
constexpr uint8_t WifiDisabled = 1U << 0;
constexpr uint8_t MobileDataDisabled = 1U << 1;
constexpr uint8_t WifiReconnectDisabled = 1U << 2;
constexpr uint8_t BluetoothEnabled = 1U << 3;
constexpr uint8_t DisplayPwm = 0;
constexpr uint8_t KeyboardPwm = 1;
constexpr uint32_t PwmFrequency = 5000;
constexpr uint8_t PwmBits = 8;
constexpr uint8_t BrightnessStep = 10;
constexpr uint32_t LightPreviewMs = 10000;
constexpr uint8_t PreviewDisplay = 40;
constexpr uint8_t PreviewKeyboard = 30;

constexpr uint8_t Standby = 0x40;
constexpr uint8_t ErmLibrary = 1;
constexpr uint8_t FeedbackEffect = 3;  // Strong click at 30%.
constexpr uint8_t TestEffect = 11;     // Double click at 60%.
constexpr uint32_t EffectTimeoutMs = 600;
constexpr int VisibleRows = 6;
constexpr Ui::Rect Previous{12, 241, 66, 27};
constexpr Ui::Rect Next{162, 241, 66, 27};

Ui::Rect settingsRow(int row)
{
    return {12, 45 + row * 32, 216, 30};
}

Ui::Rect decrease(Ui::Rect row)
{
    return {row.x + 121, row.y + 2, 26, row.height - 4};
}

Ui::Rect increase(Ui::Rect row)
{
    return {row.x + 187, row.y + 2, 26, row.height - 4};
}

uint32_t brightnessDuty(uint8_t percent)
{
    return (percent * 255U + 50U) / 100U;
}
}

void DeviceSettings::begin()
{
    Preferences storage;
    uint8_t stored[5] = {};
    uint8_t gps = 0;
    uint8_t network = 0;
    if (storage.begin(SettingsNamespace)) {
        const size_t size = storage.isKey(SettingsKey) ? storage.getBytes(SettingsKey, stored, sizeof(stored)) : 0;
        if (size >= 3 && size <= sizeof(stored) && stored[0] <= 100 &&
            stored[1] <= 100 && stored[2] <= 1) {
            const auto timeMode = stored[3] < static_cast<uint8_t>(DeviceClock::Mode::Count) ?
                                  static_cast<DeviceClock::Mode>(stored[3]) : DeviceClock::Mode::Auto;
            legacyWeatherPlace_ = stored[4];
            values_ = {stored[0], stored[1], stored[2] != 0, timeMode, false, true, false, true, true, true, false};
        }
        values_.powerSaving = storage.isKey(PowerSavingKey) && storage.getBool(PowerSavingKey);
        if (storage.isKey(GpsSettingsKey)) {
            gps = storage.getUChar(GpsSettingsKey, 0);
        }
        if (storage.isKey(NetworkSettingsKey)) {
            network = storage.getUChar(NetworkSettingsKey, 0);
        }
    }
    values_.gpsEnabled = !(gps & GpsDisabled);
    values_.gpsOffWhenLocked = gps & GpsOffOnLock;
    values_.wifiEnabled = !(network & WifiDisabled);
    values_.wifiAutoReconnect = !(network & WifiReconnectDisabled);
    values_.mobileDataEnabled = !(network & MobileDataDisabled);
    values_.bluetoothEnabled = network & BluetoothEnabled;
    wifi_.setAutoReconnect(values_.wifiAutoReconnect);
    Gps::begin(values_.gpsEnabled);
    saved_ = values_;
    DeviceClock::setMode(values_.timeMode);
    Weather::useLegacyPlace(legacyWeatherPlace_);

    ledcSetup(DisplayPwm, PwmFrequency, PwmBits);
    ledcSetup(KeyboardPwm, PwmFrequency, PwmBits);
    applyLights();
    ledcAttachPin(Board::DisplayLight, DisplayPwm);
    ledcAttachPin(Board::KeyboardLight, KeyboardPwm);

    BoardIO::setExpanderOutput(Board::MotorEnable, false);
    if (values_.vibrations) {
        enableMotor();
    }
    printStatus();
}

void DeviceSettings::open(bool keepSelection)
{
    if (!keepSelection) {
        row_ = DisplayLight;
    }
    notice_ = "";
    redraw_ = true;
}

void DeviceSettings::applyLights() const
{
    if (lightOverrideActive()) {
        ledcWrite(DisplayPwm, brightnessDuty(values_.display ? values_.display : PreviewDisplay));
        ledcWrite(KeyboardPwm, brightnessDuty(values_.keyboard ? values_.keyboard : PreviewKeyboard));
        return;
    }
    ledcWrite(DisplayPwm, lightsSuspended_ ? 0 : brightnessDuty(values_.display));
    ledcWrite(KeyboardPwm, lightsSuspended_ ? 0 : brightnessDuty(values_.keyboard));
}

void DeviceSettings::toggleLightPreview()
{
    if (lightOverride_ == LightOverride::Timed) {
        stopLightPreview();
    } else if (lightOverride_ == LightOverride::None) {
        lightPreviewStarted_ = millis();
        lightOverride_ = LightOverride::Timed;
        applyLights();
    }
}

void DeviceSettings::toggleLightHold()
{
    lightOverride_ = lightOverride_ == LightOverride::Held ? LightOverride::None : LightOverride::Held;
    applyLights();
}

void DeviceSettings::stopLightPreview()
{
    if (lightOverride_ == LightOverride::Timed) {
        lightOverride_ = LightOverride::None;
        applyLights();
    }
}

void DeviceSettings::setLightsSuspended(bool suspended)
{
    lightsSuspended_ = suspended;
    applyLights();
}

bool DeviceSettings::save()
{
    const bool uiChanged = values_.display != saved_.display || values_.keyboard != saved_.keyboard ||
                           values_.vibrations != saved_.vibrations || values_.timeMode != saved_.timeMode;
    const bool modeChanged = values_.powerSaving != saved_.powerSaving;
    const bool gpsChanged = values_.gpsEnabled != saved_.gpsEnabled ||
                            values_.gpsOffWhenLocked != saved_.gpsOffWhenLocked;
    const bool networkChanged = values_.wifiEnabled != saved_.wifiEnabled ||
                                values_.bluetoothEnabled != saved_.bluetoothEnabled ||
                                values_.wifiAutoReconnect != saved_.wifiAutoReconnect ||
                                values_.mobileDataEnabled != saved_.mobileDataEnabled;
    if (!uiChanged && !modeChanged && !gpsChanged && !networkChanged) {
        return true;
    }

    const uint8_t stored[] = {values_.display, values_.keyboard,
                              static_cast<uint8_t>(values_.vibrations),
                              static_cast<uint8_t>(values_.timeMode), legacyWeatherPlace_};
    const uint8_t gps = (values_.gpsEnabled ? 0 : GpsDisabled) |
                        (values_.gpsOffWhenLocked ? GpsOffOnLock : 0);
    const uint8_t network = (values_.wifiEnabled ? 0 : WifiDisabled) |
                            (values_.bluetoothEnabled ? BluetoothEnabled : 0) |
                            (values_.wifiAutoReconnect ? 0 : WifiReconnectDisabled) |
                            (values_.mobileDataEnabled ? 0 : MobileDataDisabled);
    Preferences storage;
    if (!storage.begin(SettingsNamespace) ||
        (uiChanged && storage.putBytes(SettingsKey, stored, sizeof(stored)) != sizeof(stored)) ||
        (modeChanged && storage.putBool(PowerSavingKey, values_.powerSaving) != 1) ||
        (gpsChanged && storage.putUChar(GpsSettingsKey, gps) != 1) ||
        (networkChanged && storage.putUChar(NetworkSettingsKey, network) != 1)) {
        notice_ = "Save failed. Try leaving again.";
        redraw_ = true;
        Serial.println("Device settings save failed.");
        return false;
    }
    saved_ = values_;
    Serial.println("Device settings saved.");
    return true;
}

bool DeviceSettings::enableMotor()
{
    if (motorReady_) return true;
    if (!BoardIO::setExpanderOutput(Board::MotorEnable, true)) {
        return false;
    }
    delay(5);
    if (!motor_.begin(&Wire)) {
        BoardIO::writeExpanderPin(Board::MotorEnable, false);
        return false;
    }
    motor_.selectLibrary(ErmLibrary);
    motor_.setMode(Standby);
    motorReady_ = true;
    return true;
}

bool DeviceSettings::disableMotor()
{
    if (motorReady_) {
        motor_.stop();
        motor_.setMode(Standby);
    }
    playing_ = testing_ = notifying_ = motorReady_ = false;
    return BoardIO::setExpanderOutput(Board::MotorEnable, false);
}

void DeviceSettings::powerDown()
{
    lightOverride_ = LightOverride::None;
    setLightsSuspended(true);
    if (!disableMotor()) Serial.println("Power off | Vibration power control failed");
}

void DeviceSettings::setVibrations(bool enabled)
{
    if (enabled == values_.vibrations) {
        return;
    }
    if (enabled && !enableMotor()) {
        notice_ = "Vibration controller unavailable.";
    } else {
        values_.vibrations = enabled;
        notice_ = "";
        if (enabled) {
            playFeedback();
        } else if (!notifying_ && !disableMotor()) {
            notice_ = "Could not cut motor power.";
        }
    }
    printStatus();
}

bool DeviceSettings::playEffect(uint8_t waveform, bool test)
{
    if (!motorReady_) {
        return false;
    }
    if (playing_) {
        if (!test || testing_) {
            return false;
        }
        motor_.stop();
        playing_ = false;
    }

    motor_.setMode(DRV2605_MODE_INTTRIG);
    delay(2);  // Allow the controller to wake from software standby.
    motor_.setWaveform(0, waveform);
    motor_.setWaveform(1, 0);
    if (!BoardIO::writeRegister(Board::HapticAddress, DRV2605_REG_GO, 1) ||
        BoardIO::readRegister(Board::HapticAddress, DRV2605_REG_GO) != 1) {
        disableMotor();
        return false;
    }
    started_ = millis();
    playing_ = true;
    testing_ = test;
    return true;
}

void DeviceSettings::playFeedback()
{
    if (values_.vibrations) playEffect(FeedbackEffect, false);
}

bool DeviceSettings::playNotificationVibration(bool call)
{
    if (playing_ || !enableMotor()) return false;
    notifying_ = playEffect(call ? TestEffect : FeedbackEffect, false);
    return notifying_;
}

void DeviceSettings::stopNotificationVibration()
{
    if (!notifying_) return;
    if (!values_.vibrations) {
        disableMotor();
    } else {
        motor_.stop();
        motor_.setMode(Standby);
        playing_ = notifying_ = false;
    }
    Serial.println("Alert motor | stopped");
}

void DeviceSettings::update()
{
    if (lightOverride_ == LightOverride::Timed && millis() - lightPreviewStarted_ >= LightPreviewMs) {
        stopLightPreview();
    }
    if (!playing_) {
        return;
    }
    const int go = BoardIO::readRegister(Board::HapticAddress, DRV2605_REG_GO);
    const bool complete = go == 0;
    if (go > 0 && millis() - started_ < EffectTimeoutMs) {
        return;
    }

    const bool wasTest = testing_;
    const bool wasNotification = notifying_;
    playing_ = testing_ = notifying_ = false;
    if (go < 0 || !values_.vibrations) {
        disableMotor();
    } else {
        if (!complete) {
            motor_.stop();
        }
        motor_.setMode(Standby);
    }
    if (wasTest) {
        notice_ = complete ? "Vibration test complete." : "Vibration test interrupted.";
        Serial.println(notice_);
        redraw_ = true;
    }
    if (wasNotification) Serial.println(complete ? "Alert motor | complete" : "Alert motor | interrupted");
}

int DeviceSettings::firstRowOnPage() const
{
    return (row_ / VisibleRows) * VisibleRows;
}

int DeviceSettings::endOfPage(int first)
{
    return std::min(first + VisibleRows, int(RowCount));
}

bool DeviceSettings::handleKey(char key)
{
    if (key == Keypad::Delete) {
        return save();
    }
    if (key == 'q' || key == 'p') {
        const int next = firstRowOnPage() + (key == 'q' ? -VisibleRows : VisibleRows);
        if (next >= 0 && next < RowCount) {
            row_ = static_cast<Row>(constrain(int(row_), next, endOfPage(next) - 1));
            redraw_ = true;
        }
        return false;
    }
    if (key == 'w' || key == 's') {
        const int next = row_ + (key == 'w' ? -1 : 1);
        if (next >= 0 && next < RowCount) {
            row_ = static_cast<Row>(next);
            playFeedback();
            redraw_ = true;
        }
        return false;
    }
    if (key != 'a' && key != 'd' && key != Keypad::Enter) {
        return false;
    }

    if (row_ == DisplayLight || row_ == KeyboardLight) {
        if (key == Keypad::Enter) {
            return false;
        }
        uint8_t& level = row_ == DisplayLight ? values_.display : values_.keyboard;
        const int step = key == 'a' ? -BrightnessStep : BrightnessStep;
        const int next = std::max(0, std::min(100, level + step));
        if (next != level) {
            level = next;
            applyLights();
            playFeedback();
            printStatus();
        }
    } else if (row_ == Vibrations) {
        setVibrations(key == 'd' || (key == Keypad::Enter && !values_.vibrations));
    } else if (row_ == LockMode) {
        const bool saving = key == 'd' || (key == Keypad::Enter && !values_.powerSaving);
        if (saving != values_.powerSaving) {
            values_.powerSaving = saving;
            notice_ = saving ? "Wi-Fi, GPS and LoRa pause." : "Wi-Fi and enabled LoRa stay on.";
            playFeedback();
            printStatus();
        }
    } else if (row_ == GpsPower) {
        const bool enabled = key == 'd' || (key == Keypad::Enter && !values_.gpsEnabled);
        if (Gps::setEnabled(enabled)) {
            values_.gpsEnabled = enabled;
            notice_ = enabled ? "GPS enabled." : "GPS powered off.";
            printStatus();
        } else {
            notice_ = "Could not change GPS power.";
        }
    } else if (row_ == GpsOnLock) {
        values_.gpsOffWhenLocked = key == 'd' || (key == Keypad::Enter && !values_.gpsOffWhenLocked);
        notice_ = "Applies to Normal lock mode.";
        printStatus();
    } else if (row_ == WifiPower) {
        const bool enabled = key == 'd' || (key == Keypad::Enter && !values_.wifiEnabled);
        if (wifi_.setEnabled(enabled)) {
            values_.wifiEnabled = enabled;
            notice_ = enabled ? "Wi-Fi enabled." : "Wi-Fi radio off.";
            printStatus();
            wifi_.printStatus();
        } else {
            notice_ = "Could not turn off Wi-Fi.";
        }
    } else if (row_ == WifiReconnect) {
        values_.wifiAutoReconnect = key == 'd' || (key == Keypad::Enter && !values_.wifiAutoReconnect);
        wifi_.setAutoReconnect(values_.wifiAutoReconnect);
        notice_ = values_.wifiAutoReconnect ? "Retry the last saved network." : "Background Wi-Fi retries off.";
        printStatus();
    } else if (row_ == BluetoothPower) {
        values_.bluetoothEnabled = key == 'd' || (key == Keypad::Enter && !values_.bluetoothEnabled);
        notice_ = values_.bluetoothEnabled ? "Ready for manual BLE scans." : "Bluetooth off.";
        printStatus();
    } else if (row_ == MobileData) {
        values_.mobileDataEnabled = key == 'd' || (key == Keypad::Enter && !values_.mobileDataEnabled);
        notice_ = values_.mobileDataEnabled ? "Mobile data enabled." : "Calls and SMS stay enabled.";
        printStatus();
    } else if (row_ == TimeMode) {
        const int count = static_cast<int>(DeviceClock::Mode::Count);
        const int offset = key == 'a' ? count - 1 : 1;
        values_.timeMode = static_cast<DeviceClock::Mode>((static_cast<int>(values_.timeMode) + offset) % count);
        DeviceClock::setMode(values_.timeMode);
        notice_ = "";
        playFeedback();
        DeviceClock::printStatus();
    } else if (row_ == VibrationTest && key == Keypad::Enter && !testing_) {
        if (!values_.vibrations) {
            notice_ = "Turn vibrations on to test.";
        } else if (playEffect(TestEffect, true)) {
            notice_ = "Testing vibration...";
            Serial.println(notice_);
        } else {
            notice_ = "Vibration controller unavailable.";
        }
    }
    redraw_ = true;
    return false;
}

bool DeviceSettings::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

bool DeviceSettings::handleTap(int x, int y)
{
    if (Previous.contains(x, y) || Next.contains(x, y)) {
        return handleKey(Previous.contains(x, y) ? 'q' : 'p');
    }
    const int first = firstRowOnPage();
    const int end = endOfPage(first);
    for (int i = first; i < end; ++i) {
        const Ui::Rect row = settingsRow(i - first);
        if (!row.contains(x, y)) {
            continue;
        }
        row_ = static_cast<Row>(i);
        redraw_ = true;
        if (subpageSelected()) {
            return true;
        }
        if (row_ == DisplayLight || row_ == KeyboardLight) {
            if (decrease(row).contains(x, y)) {
                handleKey('a');
            } else if (increase(row).contains(x, y)) {
                handleKey('d');
            }
        } else {
            handleKey(Keypad::Enter);
        }
        return false;
    }
    return false;
}

void DeviceSettings::draw(Adafruit_GFX& display) const
{
    constexpr int Left = 12;
    const char* labels[] = {"Display light", "Keyboard light", "Vibrations", "Test vibration",
                            "Time mode", "NTP servers", "Weather place", "Lock mode", "Audio", "LoRa",
                            "Tile order", "GPS", "GPS on lock", "Set date/time", "Wi-Fi", "Wi-Fi reconnect",
                            "Mobile data", "Notifications", "Bluetooth"};
    const String values[] = {
        String(values_.display) + "%",
        String(values_.keyboard) + "%",
        values_.vibrations ? (motorReady_ ? "On" : "Unavailable") : "Off",
        testing_ ? "Running" : "Test",
        DeviceClock::modeLabel(values_.timeMode),
        "Edit",
        "Choose",
        values_.powerSaving ? "Power saver" : "Normal",
        "Open",
        "Open",
        "Open",
        values_.gpsEnabled ? "On" : "Off",
        values_.gpsOffWhenLocked ? "Power off" : "Keep on",
        "Set",
        values_.wifiEnabled ? "On" : "Off",
        values_.wifiAutoReconnect ? "On" : "Off",
        values_.mobileDataEnabled ? "On" : "Off",
        "Open",
        values_.bluetoothEnabled ? "On" : "Off",
    };

    display.setTextSize(1);
    const int first = firstRowOnPage();
    const int end = endOfPage(first);
    for (int i = first; i < end; ++i) {
        const Ui::Rect row = settingsRow(i - first);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (row_ == i) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        const int centerY = row.y + (row.height - 8) / 2;
        display.setCursor(row.x + 12, centerY);
        display.print(labels[i]);
        if (i == DisplayLight || i == KeyboardLight) {
            Ui::button(display, decrease(row), "-");
            Ui::button(display, increase(row), "+");
            display.setCursor(row.x + 167 - 3 * static_cast<int>(values[i].length()), centerY);
            display.print(values[i]);
        } else {
            Ui::button(display, {row.x + 121, row.y + 2, 92, row.height - 4}, values[i].c_str());
        }
    }
    if (first > 0) {
        Ui::button(display, Previous, "Q Prev");
    }
    if (end < RowCount) {
        Ui::button(display, Next, "P Next");
    }
    char position[18];
    snprintf(position, sizeof(position), "%d-%d / %d", first + 1, end, RowCount);
    display.setCursor((display.width() - 6 * static_cast<int>(strlen(position))) / 2, 250);
    display.print(position);
    display.setCursor(Left, 275);
    display.print(notice_);
    display.drawFastHLine(Left, 286, display.width() - 2 * Left, GxEPD_BLACK);
    display.setCursor(Left, 294);
    display.print("W/S Move  A/D Adjust");
    display.setCursor(Left, 307);
    display.print("Enter Change  H/Del Save & Home");
}

void DeviceSettings::printPage() const
{
    const int first = firstRowOnPage();
    Serial.printf("Settings | Page: %d-%d/%d | Selected: %d\n", first + 1, endOfPage(first), RowCount, row_ + 1);
}

void DeviceSettings::printStatus() const
{
    Serial.printf("Settings | Bluetooth: %s\n", values_.bluetoothEnabled ? "On" : "Off");
    const char* lights = lightOverride_ == LightOverride::Held ? "hold" :
                        lightOverride_ == LightOverride::Timed ? "timed" : "normal";
    Serial.printf("Settings | Display: %u%% (PWM %lu) | Keyboard: %u%% (PWM %lu) | Vibrations: %s | DRV2605: %s | Lights: %s | Lock mode: %s | GPS: %s | GPS on lock: %s | Wi-Fi: %s | Mobile data: %s | Wi-Fi reconnect: %s\n",
                  static_cast<unsigned>(values_.display), static_cast<unsigned long>(ledcRead(DisplayPwm)),
                  static_cast<unsigned>(values_.keyboard), static_cast<unsigned long>(ledcRead(KeyboardPwm)),
                  values_.vibrations ? "On" : "Off",
                  motorReady_ ? "ready" : (values_.vibrations ? "unavailable" : "off"), lights,
                  values_.powerSaving ? "Power saver" : "Normal", values_.gpsEnabled ? "On" : "Off",
                  values_.gpsOffWhenLocked ? "Power off" : "Keep on",
                  values_.wifiEnabled ? "On" : "Off", values_.mobileDataEnabled ? "On" : "Off",
                  values_.wifiAutoReconnect ? "On" : "Off");
}
