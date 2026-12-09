#include "notification_settings.h"

#include <GxEPD2.h>
#include <Preferences.h>
#include <algorithm>

#include "audio_menu.h"
#include "device_settings.h"
#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr char Storage[] = "tdeck-notify";
constexpr char ProfileKey[] = "profiles-v1";
constexpr const char* Sources[] = {"Calls", "SMS", "LoRa"};
constexpr const char* Sounds[] = {"Silent", "Beep", "Chime", "Melody"};
constexpr unsigned RingIntervalMs = 2200;
constexpr Ui::Rect Back{12, 267, 100, 27};
constexpr Ui::Rect Test{128, 267, 100, 27};

Ui::Rect choice(unsigned row, bool sound)
{
    return {sound ? 124 : 12, 69 + static_cast<int>(row) * 67, 104, 29};
}
}

void NotificationSettings::begin()
{
    Preferences prefs;
    uint8_t bytes[6]{};
    if (!prefs.begin(Storage, true) || !prefs.isKey(ProfileKey) ||
        prefs.getBytesLength(ProfileKey) != sizeof(bytes) ||
        prefs.getBytes(ProfileKey, bytes, sizeof(bytes)) != sizeof(bytes)) return;
    for (unsigned i = 0; i < profiles_.size(); ++i) {
        profiles_[i].vibration = bytes[2 * i] == 1;
        if (bytes[2 * i + 1] < static_cast<uint8_t>(NotificationSound::Count)) {
            profiles_[i].sound = static_cast<NotificationSound>(bytes[2 * i + 1]);
        }
    }
}

bool NotificationSettings::save() const
{
    uint8_t bytes[6];
    for (unsigned i = 0; i < profiles_.size(); ++i) {
        bytes[2 * i] = profiles_[i].vibration;
        bytes[2 * i + 1] = static_cast<uint8_t>(profiles_[i].sound);
    }
    Preferences prefs;
    return prefs.begin(Storage) && prefs.putBytes(ProfileKey, bytes, sizeof(bytes)) == sizeof(bytes);
}

void NotificationSettings::open()
{
    field_ = 0;
    notice_ = "";
    redraw_ = true;
    printStatus();
}

void NotificationSettings::receive(Source source)
{
    const auto index = static_cast<unsigned>(source);
    if (profiles_[index].vibration || profiles_[index].sound != NotificationSound::Silent) pending_ |= 1U << index;
}

void NotificationSettings::play(Source source, bool priority, bool preview)
{
    const auto index = static_cast<unsigned>(source);
    const auto& profile = profiles_[index];
    const bool sounded = profile.sound != NotificationSound::Silent && audio_.playNotification(profile.sound, priority);
    const bool vibrated = profile.vibration && settings_.playNotificationVibration(source == Source::Call);
    Serial.printf("Alert | %s%s | Sound: %s | Vibration: %s\n", Sources[index], preview ? " preview" : "",
                  sounded ? Sounds[static_cast<unsigned>(profile.sound)] :
                      profile.sound == NotificationSound::Silent ? "Silent" : "unavailable",
                  vibrated ? "started" : profile.vibration ? "unavailable" : "Off");
}

void NotificationSettings::update(bool ringing, bool callBusy)
{
    if (ringing) {
        const uint32_t now = millis();
        if (!ringing_ || now - lastRing_ >= RingIntervalMs) {
            if (!ringing_) stop();
            ringing_ = true;
            lastRing_ = now;
            const auto& profile = profiles_[static_cast<unsigned>(Source::Call)];
            if (profile.vibration || profile.sound != NotificationSound::Silent) play(Source::Call, true);
        }
        return;
    }
    if (ringing_) stop();
    if (callBusy || audio_.notificationPlaying() || settings_.notificationVibrating()) return;
    for (const auto source : {Source::Sms, Source::LoRa}) {
        const uint8_t bit = 1U << static_cast<unsigned>(source);
        if (!(pending_ & bit)) continue;
        pending_ &= ~bit;
        play(source, false);
        return;
    }
}

void NotificationSettings::stop()
{
    if (ringing_) Serial.println("Alert | Ring ended");
    ringing_ = false;
    audio_.stopNotification();
    settings_.stopNotificationVibration();
}

void NotificationSettings::adjust(int direction)
{
    auto& profile = profiles_[field_ / 2];
    const auto previous = profile;
    if (field_ % 2 == 0) {
        profile.vibration = !profile.vibration;
    } else {
        constexpr int count = static_cast<int>(NotificationSound::Count);
        profile.sound = static_cast<NotificationSound>((static_cast<int>(profile.sound) + direction + count) % count);
    }
    const bool saved = save();
    if (!saved) profile = previous;
    notice_ = saved ? "" : "Could not save setting.";
    printStatus();
}

void NotificationSettings::preview()
{
    stop();
    play(static_cast<Source>(field_ / 2), false, true);
}

bool NotificationSettings::handleKey(char key)
{
    if (key == Keypad::Delete || key == Keypad::Alt || key == 27) return true;
    if (key == 'w' || key == 's') {
        const int next = static_cast<int>(field_) + (key == 'w' ? -1 : 1);
        field_ = std::max(0, std::min(5, next));
    } else if (key == 'a' || key == 'd' || key == Keypad::Enter) {
        adjust(key == 'a' ? -1 : 1);
    } else if (key == 't') {
        preview();
    } else {
        return false;
    }
    redraw_ = true;
    return false;
}

bool NotificationSettings::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return true;
    if (Test.contains(x, y)) return handleKey('t');
    for (unsigned i = 0; i < profiles_.size(); ++i) {
        for (const bool sound : {false, true}) {
            if (!choice(i, sound).contains(x, y)) continue;
            field_ = 2 * i + sound;
            return handleKey(Keypad::Enter);
        }
    }
    return false;
}

void NotificationSettings::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    for (unsigned i = 0; i < profiles_.size(); ++i) {
        const auto& profile = profiles_[i];
        display.setCursor(12, 51 + i * 67);
        display.print(Sources[i]);
        display.setCursor(124, 51 + i * 67);
        display.print("Sound");
        Ui::button(display, choice(i, false), profile.vibration ? "Vibrate on" : "Vibrate off", field_ == 2 * i);
        Ui::button(display, choice(i, true), Sounds[static_cast<unsigned>(profile.sound)], field_ == 2 * i + 1);
    }
    display.setCursor(12, 243);
    display.print(notice_);
    Ui::button(display, Back, "Del Back");
    Ui::button(display, Test, "T Test");
    display.setCursor(12, 306);
    display.print("W/S Select  A/D Change");
}

void NotificationSettings::printStatus() const
{
    for (unsigned i = 0; i < profiles_.size(); ++i) {
        const auto& profile = profiles_[i];
        Serial.printf("Alert settings | %s | %s | Vibration: %s\n", Sources[i],
                      Sounds[static_cast<unsigned>(profile.sound)], profile.vibration ? "On" : "Off");
    }
}

bool NotificationSettings::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
