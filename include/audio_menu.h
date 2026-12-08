#pragma once

#include <Adafruit_GFX.h>

#include "card_recordings.h"

class AudioMenu {
public:
    void begin();
    void open();
    void close();
    void update();
    void updateStorage();
    void handleKey(char key);
    void handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class State { Idle, Recording, Playing, Tone };

    void adjustVolume(int step);
    void toggleOutput();
    void record();
    bool startPlayback(State requested, const int16_t* samples, unsigned count);
    void saveRecording(bool retryMount);
    void openLibrary(bool remount = false);
    void loadPage(unsigned anchor, bool newer);
    void moveSelection(int step);
    void playCardRecording();
    void drawLibrary(Adafruit_GFX& display) const;
    void finish(const char* message);
    void updateCapture();
    void updatePlayback();

    int16_t* recording_ = nullptr;
    int16_t* cardRecording_ = nullptr;
    const int16_t* playback_ = nullptr;
    unsigned recorded_ = 0;
    unsigned playbackCount_ = 0;
    unsigned savedId_ = 0;
    unsigned discard_ = 0;
    unsigned played_ = 0;
    int minimum_ = 0;
    int maximum_ = 0;
    uint32_t lastTransfer_ = 0;
    uint8_t volume_ = 40;
    State state_ = State::Idle;
    bool codecDetected_ = false;
    bool headphones_ = false;
    bool savePending_ = false;
    bool browsing_ = false;
    CardRecordings::Page page_;
    unsigned selected_ = 0;
    bool redraw_ = false;
    const char* message_ = "";
};
