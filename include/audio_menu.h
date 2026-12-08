#pragma once

#include <Adafruit_GFX.h>

class AudioMenu {
public:
    void begin();
    void close();
    void update();
    void handleKey(char key);
    void handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class State { Idle, Recording, Playing, Tone };

    void adjustVolume(int step);
    void record();
    void startPlayback(bool tone);
    void finish(const char* message);
    void updateCapture();
    void updatePlayback();

    int16_t* recording_ = nullptr;
    unsigned recorded_ = 0;
    unsigned discard_ = 0;
    unsigned played_ = 0;
    int minimum_ = 0;
    int maximum_ = 0;
    uint32_t lastTransfer_ = 0;
    uint8_t volume_ = 40;
    State state_ = State::Idle;
    bool codecDetected_ = false;
    bool redraw_ = false;
    const char* message_ = "";
};
