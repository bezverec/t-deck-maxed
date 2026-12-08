#include "audio_menu.h"

#include <Arduino.h>
#include <Preferences.h>
#include <algorithm>
#include <math.h>

#include "audio_codec.h"
#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr char AudioNamespace[] = "tdeck-audio";
constexpr char VolumeKey[] = "volume";
constexpr unsigned CaptureSeconds = 10;
constexpr unsigned CaptureSamples = AudioCodec::SampleRate * CaptureSeconds;
constexpr unsigned ToneSamples = AudioCodec::SampleRate * 350 / 1000;
constexpr unsigned SettleSamples = AudioCodec::SampleRate * 80 / 1000;
constexpr unsigned BlockSize = 256;
constexpr uint32_t TransferTimeoutMs = 750;
constexpr uint32_t DrainTimeMs = 150;  // Eight 256-frame DMA buffers at 16 kHz, plus a margin.
constexpr int VolumeStep = 10;
constexpr Ui::Rect Down{130, 53, 38, 35};
constexpr Ui::Rect Up{190, 53, 38, 35};
constexpr Ui::Rect Record{12, 102, 216, 39};
constexpr Ui::Rect Play{12, 152, 216, 39};
constexpr Ui::Rect Tone{12, 202, 216, 35};

int toneSample(unsigned frame)
{
    constexpr float PhaseStep = 6.283185307f * 880 / AudioCodec::SampleRate;
    constexpr unsigned FadeSamples = AudioCodec::SampleRate / 200;
    const unsigned edge = std::min({frame, ToneSamples - 1 - frame, FadeSamples});
    return static_cast<int>(14000 * sinf(PhaseStep * frame) * edge / FadeSamples);
}
}

void AudioMenu::begin()
{
    Preferences storage;
    if (storage.begin(AudioNamespace)) {
        volume_ = std::min<uint8_t>(100, storage.getUChar(VolumeKey, volume_));
    }
    codecDetected_ = AudioCodec::begin();
    Serial.printf("Audio | ES8311 %s\n", codecDetected_ ? "detected" : "unavailable");
}

void AudioMenu::close()
{
    if (state_ != State::Idle) {
        finish(state_ == State::Recording ? "Recording stopped." : "Playback stopped.");
    }
}

void AudioMenu::adjustVolume(int step)
{
    const uint8_t updated = std::max(0, std::min(100, volume_ + step));
    if (updated == volume_) {
        return;
    }
    volume_ = updated;
    Preferences storage;
    const bool saved = storage.begin(AudioNamespace) && storage.putUChar(VolumeKey, volume_) == 1;
    if (state_ == State::Idle) {
        message_ = saved ? "" : "Could not save volume.";
    }
    Serial.printf("Audio | Volume: %u%%%s\n", static_cast<unsigned>(volume_), saved ? "" : " (unsaved)");
    redraw_ = true;
}

void AudioMenu::record()
{
    if (state_ == State::Recording) {
        finish(recorded_ ? "Recording ready." : "No audio captured.");
        return;
    }
    if (state_ != State::Idle) {
        return;
    }
    redraw_ = true;
    if (!recording_) {
        recording_ = static_cast<int16_t*>(ps_malloc(CaptureSamples * sizeof(int16_t)));
        if (!recording_) {
            message_ = "Not enough PSRAM to record.";
            return;
        }
    }
    if (!AudioCodec::start(AudioCodec::Direction::Capture)) {
        codecDetected_ = AudioCodec::detected();
        message_ = "Microphone setup failed.";
        Serial.println("Audio | Microphone setup failed");
        return;
    }
    codecDetected_ = true;
    recorded_ = 0;
    discard_ = SettleSamples;
    minimum_ = maximum_ = 0;
    lastTransfer_ = millis();
    state_ = State::Recording;
    message_ = "Recording...";
    Serial.println("Audio | Recording started");
}

void AudioMenu::startPlayback(bool tone)
{
    const State requested = tone ? State::Tone : State::Playing;
    if (state_ == requested) {
        finish("Playback stopped.");
        return;
    }
    if (state_ != State::Idle) {
        return;
    }
    redraw_ = true;
    if (!tone && !recorded_) {
        message_ = "Record a clip first.";
        return;
    }
    if (!volume_) {
        message_ = "Raise the volume to play.";
        return;
    }
    if (!AudioCodec::start(AudioCodec::Direction::Playback)) {
        codecDetected_ = AudioCodec::detected();
        message_ = "Speaker setup failed.";
        Serial.println("Audio | Speaker setup failed");
        return;
    }
    codecDetected_ = true;
    played_ = 0;
    lastTransfer_ = millis();
    state_ = requested;
    message_ = tone ? "Playing test tone..." : "Playing recording...";
    Serial.println(tone ? "Audio | Test tone started" : "Audio | Playback started");
    updatePlayback();
}

void AudioMenu::finish(const char* message)
{
    const bool stopped = AudioCodec::stop();
    if (state_ == State::Recording) {
        Serial.printf("Audio | Captured %u samples | PCM span: %d\n", recorded_, maximum_ - minimum_);
    } else {
        Serial.printf("Audio | Sent %u samples\n", played_);
    }
    state_ = State::Idle;
    message_ = stopped ? message : "Audio shutdown failed.";
    Serial.printf("Audio | %s\n", message_);
    redraw_ = true;
}

void AudioMenu::updateCapture()
{
    AudioCodec::Frame frames[BlockSize];
    for (int batch = 0; batch < 4; ++batch) {
        const unsigned capacity = CaptureSamples - recorded_ + discard_;
        const int received = AudioCodec::read(frames, std::min(capacity, BlockSize));
        if (received < 0 || (received == 0 && millis() - lastTransfer_ >= TransferTimeoutMs)) {
            finish("Microphone stream interrupted.");
            return;
        }
        if (!received) {
            return;
        }
        lastTransfer_ = millis();
        const unsigned skip = std::min(discard_, static_cast<unsigned>(received));
        discard_ -= skip;
        for (unsigned i = skip; i < static_cast<unsigned>(received); ++i) {
            const auto frame = frames[i];
            // The codec has a mono ADC. Accept the active slot if the other carries zeros.
            const int sample = frame.left && frame.right ? (frame.left + frame.right) / 2 :
                               frame.left + frame.right;
            recording_[recorded_++] = static_cast<int16_t>(sample);
            minimum_ = std::min(minimum_, sample);
            maximum_ = std::max(maximum_, sample);
        }
        if (recorded_ == CaptureSamples) {
            finish("Recording ready.");
            return;
        }
    }
}

void AudioMenu::updatePlayback()
{
    const bool tone = state_ == State::Tone;
    const unsigned total = tone ? ToneSamples : recorded_;
    if (played_ == total) {
        if (millis() - lastTransfer_ >= DrainTimeMs) {
            finish(tone ? "Test tone complete." : "Playback complete.");
        }
        return;
    }

    AudioCodec::Frame frames[BlockSize];
    for (int batch = 0; batch < 4 && played_ < total; ++batch) {
        const unsigned count = std::min(BlockSize, total - played_);
        for (unsigned i = 0; i < count; ++i) {
            const unsigned position = played_ + i;
            const int sample = tone ? toneSample(position) : recording_[position];
            const int16_t scaled = sample * volume_ / 100;
            frames[i] = {scaled, scaled};
        }
        const int sent = AudioCodec::write(frames, count);
        if (sent < 0 || (sent == 0 && millis() - lastTransfer_ >= TransferTimeoutMs)) {
            finish("Speaker stream interrupted.");
            return;
        }
        if (!sent) {
            return;
        }
        played_ += sent;
        lastTransfer_ = millis();
        if (static_cast<unsigned>(sent) < count) {
            return;
        }
    }
}

void AudioMenu::update()
{
    if (state_ == State::Recording) {
        updateCapture();
    } else if (state_ == State::Tone || state_ == State::Playing) {
        updatePlayback();
    }
}

void AudioMenu::handleKey(char key)
{
    switch (key) {
    case 'a': adjustVolume(-VolumeStep); break;
    case 'd': adjustVolume(VolumeStep); break;
    case 'r': record(); break;
    case 'p': startPlayback(false); break;
    case 'e': startPlayback(true); break;
    case Keypad::Delete: close(); break;
    }
}

void AudioMenu::handleTap(int x, int y)
{
    if (Down.contains(x, y)) {
        handleKey('a');
    } else if (Up.contains(x, y)) {
        handleKey('d');
    } else if (Record.contains(x, y)) {
        handleKey('r');
    } else if (Play.contains(x, y)) {
        handleKey('p');
    } else if (Tone.contains(x, y)) {
        handleKey('e');
    }
}

void AudioMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 66);
    display.print("Speaker volume");
    Ui::button(display, Down, "-");
    Ui::button(display, Up, "+");
    display.setCursor(165, 66);
    display.printf("%u%%", static_cast<unsigned>(volume_));
    Ui::button(display, Record, state_ == State::Recording ? "Stop recording" : "Record (10 s max)");
    Ui::button(display, Play, state_ == State::Playing ? "Stop playback" : "Play recording");
    Ui::button(display, Tone, state_ == State::Tone ? "Stop test tone" : "Test tone");

    display.setCursor(12, 249);
    if (*message_) {
        display.print(message_);
    } else if (!codecDetected_) {
        display.print("ES8311 unavailable.");
    }
    if (recorded_ && state_ != State::Recording) {
        display.setCursor(12, 264);
        display.printf("Clip in RAM: %.1f s", static_cast<double>(recorded_) / AudioCodec::SampleRate);
    }
    display.setCursor(12, 291);
    display.print("A/D Volume  R Record  P Play");
    display.setCursor(12, 305);
    display.print("E Tone  Del Stop  H Home");
}

void AudioMenu::printStatus() const
{
    Serial.printf("Audio | ES8311 %s | Volume: %u%% | Clip: %u samples\n",
                  codecDetected_ ? "detected" : "unavailable", static_cast<unsigned>(volume_), recorded_);
}

bool AudioMenu::takeRedraw()
{
    const bool changed = redraw_;
    redraw_ = false;
    return changed;
}
