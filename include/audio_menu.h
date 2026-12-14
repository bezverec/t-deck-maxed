#pragma once

#include <Adafruit_GFX.h>

#include "audio_codec.h"
#include "card_recordings.h"
#include "recording_wav.h"

enum class NotificationSound : uint8_t;

class AudioMenu {
public:
    enum class View { Recorder, Library, Radio, Settings };

    void begin();
    void open(View view);
    void close();
    void update();
    void updateStorage();
    bool handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();
    void playWav(const char* path);
    void stopWav();
    bool playingWav() const { return state_ == State::Wav; }
    bool startVideoAudio();
    void stopVideoAudio();
    int writeVideoAudio(const int16_t* samples, size_t count);
    bool muted() const { return volume_ == 0; }
    unsigned volume() const { return volume_; }
    void stepVolume(bool up);
    bool usesSpeaker() const { return !headphones_; }
    bool playNotification(NotificationSound sound, bool priority);
    bool notificationPlaying() const { return state_ == State::Notification; }
    void stopNotification();
    const char* message() const { return message_; }

private:
    enum class State { Idle, Recording, Playing, Tone, Notification, RadioConnecting, RadioPlaying, Wav, Video };
    static constexpr unsigned BlockSize = 256;
    static constexpr size_t WavBufferFrames = AudioCodec::SampleRate * 4;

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
    void playRadio(unsigned station);
    void handleRadioKey(char key);
    void drawRadio(Adafruit_GFX& display) const;
    void drawVolume(Adafruit_GFX& display) const;
    void drawSettings(Adafruit_GFX& display) const;
    bool radioActive() const;
    void finish(const char* message);
    void finishNotification(const char* result);
    void updateCapture();
    void updatePlayback();
    void updateRadio();
    void fillWavBuffer();
    void updateWav();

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
    NotificationSound notificationSound_{};
    bool codecDetected_ = false;
    bool headphones_ = false;
    bool savePending_ = false;
    View view_ = View::Recorder;
    CardRecordings::Page page_;
    unsigned selected_ = 0;
    unsigned selectedStation_ = 0;
    unsigned playingStation_ = 0;
    bool radioStarted_ = false;
    AudioCodec::Frame radioFrames_[BlockSize];
    size_t radioFramesRead_ = 0;
    size_t radioFramesSent_ = 0;
    int radioPeak_ = 0;
    RecordingWav::Stream wav_;
    AudioCodec::Frame* wavBuffer_ = nullptr;
    size_t wavRead_ = 0;
    size_t wavCount_ = 0;
    bool redraw_ = false;
    const char* message_ = "";
};
