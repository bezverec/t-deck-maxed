#pragma once

#include <Adafruit_GFX.h>
#include <array>

class AudioMenu;
class DeviceSettings;

enum class NotificationSound : uint8_t { Silent, Beep, Chime, Melody, Count };

class NotificationSettings {
public:
    enum class Source : uint8_t { Call, Sms, LoRa };

    NotificationSettings(AudioMenu& audio, DeviceSettings& settings) : audio_(audio), settings_(settings) {}
    void begin();
    void open();
    void receive(Source source);
    void update(bool ringing, bool callBusy);
    void stop();
    bool handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    struct Profile {
        bool vibration = false;
        NotificationSound sound = NotificationSound::Silent;
    };

    void adjust(int direction);
    void preview();
    void play(Source source, bool priority, bool preview = false);
    bool save() const;

    AudioMenu& audio_;
    DeviceSettings& settings_;
    std::array<Profile, 3> profiles_{};
    unsigned field_ = 0;
    uint8_t pending_ = 0;
    bool ringing_ = false;
    uint32_t lastRing_ = 0;
    bool redraw_ = false;
    const char* notice_ = "";
};
