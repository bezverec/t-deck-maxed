#pragma once

#include <Adafruit_GFX.h>
#include <stdio.h>

class AudioMenu;

class VideoPlayer {
public:
    explicit VideoPlayer(AudioMenu& audio) : audio_(audio) {}
    const char* open(const char* path);
    void close();
    bool active() const { return file_ != nullptr; }
    void handleKey(char key);
    void handleTap(int x, int y);
    void printStatus() const;

    // Only pumpAudio is safe inside the e-paper BUSY callback.
    void pumpAudio();
    const char* update();
    bool frameDue() const { return dirty_; }
    bool fullRefresh() const { return reset_ || partials_ >= 5; }
    bool landscape() const { return width_ == 320; }
    void draw(Adafruit_GFX& display) const;
    void presented();

private:
    static constexpr unsigned BufferSeconds = 4;
    static constexpr unsigned BitmapBytes = 9600;
    unsigned slots() const { return BufferSeconds * fps_; }
    unsigned durationMs() const { return count_ * frameMs_; }
    uint8_t* record(unsigned index) const { return buffer_ + (index % slots()) * stride_; }
    unsigned positionMs() const;
    void reposition(unsigned ms, bool paused);
    bool fill(unsigned first);
    AudioMenu& audio_;
    FILE* file_ = nullptr;
    uint8_t* buffer_ = nullptr;
    unsigned width_ = 0, height_ = 0, stride_ = 0, count_ = 0;
    unsigned fps_ = 1, frameMs_ = 1000, samplesPerFrame_ = 0;
    unsigned nextRead_ = 0, frame_ = 0, partials_ = 0;
    unsigned shown_ = 0, skipped_ = 0;
    uint32_t playedMs_ = 0;
    unsigned offsetMs_ = 0, samples_ = 0;
    uint32_t started_ = 0, lastSample_ = 0;
    bool sound_ = false, paused_ = false, reset_ = false, dirty_ = false, failed_ = false;
    bool showVolume_ = false;
};
