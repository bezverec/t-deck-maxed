#include "audio_menu.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <algorithm>
#include <math.h>

#include "audio_codec.h"
#include "internet_radio.h"
#include "keypad_layout.h"
#include "notification_settings.h"
#include "ui_layout.h"

namespace {
constexpr char AudioNamespace[] = "tdeck-audio";
constexpr char VolumeKey[] = "volume";
constexpr char HeadphonesKey[] = "headphones";
constexpr unsigned CaptureSeconds = 10;
constexpr unsigned CaptureSamples = AudioCodec::SampleRate * CaptureSeconds;
constexpr unsigned ToneSamples = AudioCodec::SampleRate * 350 / 1000;
constexpr unsigned NoteFrames = AudioCodec::SampleRate * 170 / 1000;
constexpr unsigned AudibleFrames = AudioCodec::SampleRate * 140 / 1000;
constexpr unsigned SettleSamples = AudioCodec::SampleRate * 80 / 1000;
constexpr uint32_t TransferTimeoutMs = 750;
constexpr uint32_t DrainTimeMs = 150;  // Eight 256-frame DMA buffers at 16 kHz, plus a margin.
constexpr uint32_t RadioStartTimeoutMs = 15000;
constexpr uint32_t RadioDataTimeoutMs = 6000;
constexpr size_t RadioPrebufferFrames = AudioCodec::SampleRate * 2 / 5;
constexpr int VolumeStep = 10;
constexpr Ui::Rect Output{12, 53, 108, 35};
constexpr Ui::Rect Down{122, 53, 38, 35};
constexpr Ui::Rect Up{190, 53, 38, 35};
constexpr Ui::Rect Record{12, 57, 216, 36};
constexpr Ui::Rect Play{12, 103, 216, 36};
constexpr Ui::Rect Save{12, 149, 216, 36};
constexpr Ui::Rect Browse{12, 195, 216, 36};
constexpr Ui::Rect Tone{12, 102, 216, 36};
constexpr Ui::Rect SettingsBack{12, 159, 92, 33};
constexpr Ui::Rect Back{12, 249, 48, 29};
constexpr Ui::Rect Newer{68, 249, 48, 29};
constexpr Ui::Rect Older{124, 249, 48, 29};
constexpr Ui::Rect Rescan{180, 249, 48, 29};

struct Station {
    const char* name;
    const char* url;
};

constexpr Station Stations[] = {
    {"Radiozurnal", "https://rozhlas.stream/radiozurnal.mp3"},
    {"Dvojka", "https://rozhlas.stream/dvojka.mp3"},
    {"Vltava", "https://rozhlas.stream/vltava.mp3"},
    {"Jazz", "https://rozhlas.stream/jazz.mp3"},
};
constexpr unsigned StationCount = sizeof(Stations) / sizeof(Stations[0]);

Ui::Rect stationRow(unsigned row)
{
    return {12, 103 + static_cast<int>(row) * 40, 216, 34};
}

Ui::Rect recordingRow(unsigned row)
{
    return {12, 66 + static_cast<int>(row) * 29, 216, 26};
}

const char* cardError(CardRecordings::Result result)
{
    switch (result) {
    case CardRecordings::Result::Unavailable: return "microSD unavailable.";
    case CardRecordings::Result::InvalidWav: return "Unsupported or incomplete WAV.";
    case CardRecordings::Result::NamesExhausted: return "Recording names exhausted.";
    default: return "microSD read/write failed.";
    }
}

int toneSample(unsigned frame, unsigned frequency = 880, unsigned length = ToneSamples)
{
    constexpr unsigned FadeSamples = AudioCodec::SampleRate / 200;
    const unsigned edge = std::min({frame, length - 1 - frame, FadeSamples});
    const float phase = (6.283185307f / AudioCodec::SampleRate) * frequency * frame;
    return static_cast<int>(14000 * sinf(phase) * edge / FadeSamples);
}

int notificationSample(NotificationSound sound, unsigned frame)
{
    constexpr unsigned Chime[] = {784, 1047};
    constexpr unsigned Melody[] = {523, 659, 784, 1047};
    const unsigned step = frame / NoteFrames;
    const unsigned offset = frame % NoteFrames;
    if (offset >= AudibleFrames) return 0;
    const unsigned frequency = sound == NotificationSound::Melody ? Melody[step] :
                               sound == NotificationSound::Chime ? Chime[step] : 880;
    return toneSample(offset, frequency, AudibleFrames);
}
}

void AudioMenu::begin()
{
    Preferences storage;
    if (storage.begin(AudioNamespace)) {
        volume_ = std::min<uint8_t>(100, storage.getUChar(VolumeKey, volume_));
        if (storage.isKey(HeadphonesKey)) {
            headphones_ = storage.getBool(HeadphonesKey);
        }
    }
    codecDetected_ = AudioCodec::begin();
    Serial.printf("Audio | ES8311 %s\n", codecDetected_ ? "detected" : "unavailable");
}

void AudioMenu::open(View view)
{
    updateStorage();
    view_ = view;
    message_ = view == View::Radio && WiFi.status() != WL_CONNECTED ? "Connect to Wi-Fi to play." : "";
    if (view == View::Radio) {
        played_ = 0;
        radioPeak_ = 0;
    }
}

void AudioMenu::close()
{
    if (notificationPlaying()) {
        stopNotification();
    } else if (state_ != State::Idle || savePending_) {
        finish(state_ == State::Recording ? "Recording stopped." : "Playback stopped.");
    }
}

bool AudioMenu::playNotification(NotificationSound sound, bool priority)
{
    if (!volume_ || sound == NotificationSound::Silent || sound >= NotificationSound::Count) return false;
    if (state_ != State::Idle) {
        if (!priority) return false;
        close();
    }
    codecDetected_ = AudioCodec::start(AudioCodec::Direction::Playback, !headphones_);
    if (!codecDetected_) return false;
    notificationSound_ = sound;
    playbackCount_ = NoteFrames * (sound == NotificationSound::Melody ? 4 : sound == NotificationSound::Chime ? 2 : 1);
    played_ = 0;
    lastTransfer_ = millis();
    state_ = State::Notification;
    updatePlayback();
    return notificationPlaying();
}

void AudioMenu::finishNotification(const char* result)
{
    const bool stopped = AudioCodec::stop();
    state_ = State::Idle;
    Serial.printf("Alert audio | %s | Frames: %u\n", stopped ? result : "shutdown failed", played_);
}

void AudioMenu::stopNotification()
{
    if (notificationPlaying()) finishNotification("stopped");
}

void AudioMenu::stepVolume(bool up)
{
    adjustVolume(up ? VolumeStep : -VolumeStep);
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

void AudioMenu::toggleOutput()
{
    if (state_ != State::Idle) {
        return;
    }
    headphones_ = !headphones_;
    Preferences storage;
    const bool saved = storage.begin(AudioNamespace) && storage.putBool(HeadphonesKey, headphones_) == 1;
    message_ = saved ? "" : "Could not save output.";
    Serial.printf("Audio | Output: %s%s\n", headphones_ ? "Headphones" : "Speaker",
                  saved ? "" : " (unsaved)");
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
    savedId_ = 0;
    discard_ = SettleSamples;
    minimum_ = maximum_ = 0;
    lastTransfer_ = millis();
    state_ = State::Recording;
    message_ = "Recording...";
    Serial.println("Audio | Recording started");
}

bool AudioMenu::startPlayback(State requested, const int16_t* samples, unsigned count)
{
    const bool tone = requested == State::Tone;
    if (state_ == requested) {
        finish("Playback stopped.");
        return false;
    }
    if (state_ != State::Idle) {
        return false;
    }
    redraw_ = true;
    if (!count) {
        message_ = "Record a clip first.";
        return false;
    }
    if (!volume_) {
        message_ = "Raise the volume to play.";
        return false;
    }
    if (!AudioCodec::start(AudioCodec::Direction::Playback, !headphones_)) {
        codecDetected_ = AudioCodec::detected();
        message_ = "Speaker setup failed.";
        Serial.println("Audio | Speaker setup failed");
        return false;
    }
    codecDetected_ = true;
    playback_ = samples;
    playbackCount_ = count;
    played_ = 0;
    lastTransfer_ = millis();
    state_ = requested;
    message_ = tone ? "Playing test tone..." : "Playing recording...";
    Serial.println(tone ? "Audio | Test tone started" : "Audio | Playback started");
    updatePlayback();
    return state_ == requested;
}

void AudioMenu::finish(const char* message)
{
    const bool stopped = state_ == State::RadioConnecting || AudioCodec::stop();
    if (radioActive()) {
        InternetRadio::stop();
        Serial.printf("Radio | %s | I2S frames: %u | PCM peak: %d\n",
                      Stations[playingStation_].name, played_, radioPeak_);
    } else if (state_ == State::Recording) {
        Serial.printf("Audio | Captured %u samples | PCM span: %d\n", recorded_, maximum_ - minimum_);
        savePending_ = recorded_ && CardRecordings::mounted();
    } else {
        Serial.printf("Audio | Sent %u samples\n", played_);
    }
    state_ = State::Idle;
    playback_ = nullptr;
    message_ = stopped ? message : "Audio shutdown failed.";
    Serial.printf("Audio | %s\n", message_);
    redraw_ = true;
}

void AudioMenu::saveRecording(bool retryMount)
{
    if (state_ != State::Idle) {
        return;
    }
    savePending_ = false;
    redraw_ = true;
    if (savedId_) {
        message_ = "Clip already saved.";
        return;
    }
    if (!recorded_) {
        message_ = "Record a clip first.";
        return;
    }
    if (retryMount && !CardRecordings::mounted()) {
        CardRecordings::mount();
    }
    const auto result = CardRecordings::save(recording_, recorded_, savedId_);
    if (result == CardRecordings::Result::Ok) {
        CardRecordings::Name name;
        CardRecordings::fileName(savedId_, name);
        message_ = "Recording saved to microSD.";
        Serial.printf("Audio | Saved %s | %u samples\n", name, recorded_);
    } else {
        message_ = cardError(result);
        Serial.printf("Audio | Save failed: %s\n", message_);
    }
}

void AudioMenu::updateStorage()
{
    // The e-paper callback consumes buffered audio but never touches the card.
    if (playingWav()) {
        fillWavBuffer();
        if (wav_.failed()) {
            finish("WAV read failed.");
        }
    }
    if (wavBuffer_ && !playingWav()) {
        wav_.close();
        free(wavBuffer_);
        wavBuffer_ = nullptr;
    }
    // Audio updates also run in the display's BUSY callback. SD must run
    // only from the main loop, outside the display's SPI operations.
    if (savePending_) {
        saveRecording(false);
    }
}

bool AudioMenu::startVideoAudio()
{
    if (state_ != State::Idle || !AudioCodec::start(AudioCodec::Direction::Playback, !headphones_)) return false;
    state_ = State::Video;
    played_ = 0;
    lastTransfer_ = millis();
    return true;
}

void AudioMenu::stopVideoAudio()
{
    if (state_ == State::Video) finish("Video audio stopped.");
}

int AudioMenu::writeVideoAudio(const int16_t* samples, size_t count)
{
    if (state_ != State::Video) return -1;
    AudioCodec::Frame frames[BlockSize];
    count = std::min<size_t>(count, BlockSize);
    for (size_t i = 0; i < count; ++i) {
        const auto value = static_cast<int16_t>(samples[i] * volume_ / 100);
        frames[i] = {value, value};
    }
    const int sent = AudioCodec::write(frames, count);
    if (sent < 0 || (!sent && millis() - lastTransfer_ >= TransferTimeoutMs)) return -1;
    if (sent) lastTransfer_ = millis();
    played_ += sent;
    return sent;
}

void AudioMenu::playWav(const char* path)
{
    if (state_ != State::Idle) {
        return;
    }
    updateStorage();
    redraw_ = true;
    if (!volume_) {
        message_ = "Raise the volume to play.";
        return;
    }
    const auto result = wav_.open(path);
    if (result != RecordingWav::Stream::Result::Ok) {
        message_ = result == RecordingWav::Stream::Result::InvalidWav ?
                   "Unsupported or incomplete WAV." : "Could not open WAV.";
        return;
    }
    wavBuffer_ = static_cast<AudioCodec::Frame*>(ps_malloc(WavBufferFrames * sizeof(*wavBuffer_)));
    if (!wavBuffer_) {
        wav_.close();
        message_ = "Not enough PSRAM to play WAV.";
        return;
    }
    wavRead_ = wavCount_ = 0;
    fillWavBuffer();
    if (wav_.failed() || !wavCount_) {
        message_ = "WAV read failed.";
    } else if (!AudioCodec::start(AudioCodec::Direction::Playback, !headphones_)) {
        codecDetected_ = AudioCodec::detected();
        message_ = "Audio output setup failed.";
    } else {
        codecDetected_ = true;
        state_ = State::Wav;
        played_ = 0;
        lastTransfer_ = millis();
        message_ = "Playing WAV...";
        Serial.println("Audio | WAV playback started");
        return;
    }
    updateStorage();
}

void AudioMenu::stopWav()
{
    if (playingWav()) {
        finish("WAV playback stopped.");
    }
    updateStorage();
}

void AudioMenu::fillWavBuffer()
{
    if (WavBufferFrames - wavCount_ < BlockSize * 2 || wav_.ended()) {
        return;
    }
    while (wavCount_ < WavBufferFrames) {
        const size_t write = (wavRead_ + wavCount_) % WavBufferFrames;
        const size_t capacity = std::min(WavBufferFrames - write, WavBufferFrames - wavCount_);
        const size_t count = wav_.read(wavBuffer_ + write, capacity);
        wavCount_ += count;
        if (count < capacity) {
            break;
        }
    }
}

void AudioMenu::updateWav()
{
    if (!wavCount_) {
        if (wav_.ended() && millis() - lastTransfer_ >= DrainTimeMs) {
            finish("WAV playback complete.");
        }
        return;
    }
    AudioCodec::Frame frames[BlockSize];
    for (int batch = 0; batch < 4 && wavCount_; ++batch) {
        const size_t count = std::min<size_t>(BlockSize, wavCount_);
        for (size_t i = 0; i < count; ++i) {
            const auto frame = wavBuffer_[(wavRead_ + i) % WavBufferFrames];
            frames[i] = {static_cast<int16_t>(frame.left * volume_ / 100),
                         static_cast<int16_t>(frame.right * volume_ / 100)};
        }
        const int sent = AudioCodec::write(frames, count);
        if (sent < 0 || (!sent && millis() - lastTransfer_ >= TransferTimeoutMs)) {
            finish("WAV audio interrupted.");
            return;
        }
        wavRead_ = (wavRead_ + sent) % WavBufferFrames;
        wavCount_ -= sent;
        played_ += sent;
        if (sent) {
            lastTransfer_ = millis();
        }
        if (static_cast<size_t>(sent) < count) {
            return;
        }
    }
}

void AudioMenu::loadPage(unsigned anchor, bool newer)
{
    const auto result = CardRecordings::list(page_, anchor, newer);
    selected_ = 0;
    message_ = result == CardRecordings::Result::Ok ? "" : cardError(result);
    redraw_ = true;
}

void AudioMenu::openLibrary(bool remount)
{
    if (state_ != State::Idle) {
        return;
    }
    updateStorage();
    view_ = View::Library;
    CardRecordings::mount(remount);
    loadPage(CardRecordings::AfterLast, false);
    CardRecordings::printStatus();
}

void AudioMenu::moveSelection(int step)
{
    if (state_ != State::Idle || !page_.count) {
        return;
    }
    if (step < 0 && selected_ == 0) {
        if (page_.newer) {
            loadPage(page_.ids[0], true);
            if (page_.count) {
                selected_ = page_.count - 1;
            }
        }
    } else if (step > 0 && selected_ + 1 == page_.count) {
        if (page_.older) {
            loadPage(page_.ids[page_.count - 1], false);
        }
    } else {
        if (step < 0) {
            --selected_;
        } else {
            ++selected_;
        }
        redraw_ = true;
    }
}

void AudioMenu::playCardRecording()
{
    if (state_ == State::Playing) {
        close();
        return;
    }
    if (state_ != State::Idle || selected_ >= page_.count) {
        return;
    }
    redraw_ = true;
    if (!cardRecording_) {
        cardRecording_ = static_cast<int16_t*>(ps_malloc(CaptureSamples * sizeof(int16_t)));
        if (!cardRecording_) {
            message_ = "Not enough PSRAM to play.";
            return;
        }
    }
    const unsigned id = page_.ids[selected_];
    size_t count = 0;
    const auto result = CardRecordings::load(id, cardRecording_, CaptureSamples, count);
    if (result != CardRecordings::Result::Ok) {
        message_ = cardError(result);
        return;
    }
    CardRecordings::Name name;
    CardRecordings::fileName(id, name);
    Serial.printf("Audio | Loaded %s | %u samples\n", name, static_cast<unsigned>(count));
    startPlayback(State::Playing, cardRecording_, count);
}

bool AudioMenu::radioActive() const
{
    return state_ == State::RadioConnecting || state_ == State::RadioPlaying;
}

void AudioMenu::playRadio(unsigned station)
{
    selectedStation_ = station;
    if (radioActive()) {
        finish("Radio stopped.");
        if (station == playingStation_) {
            return;
        }
    }
    redraw_ = true;
    if (WiFi.status() != WL_CONNECTED) {
        message_ = "Connect to Wi-Fi to play.";
        Serial.println("Radio | Wi-Fi disconnected");
        return;
    }
    playingStation_ = station;
    radioFramesRead_ = radioFramesSent_ = played_ = 0;
    radioPeak_ = 0;
    radioStarted_ = false;
    lastTransfer_ = millis();
    state_ = State::RadioConnecting;
    message_ = "Connecting...";
    Serial.printf("Radio | Connecting to %s\n", Stations[station].name);
}

void AudioMenu::updateRadio()
{
    if (!radioStarted_) {
        // A cancelled HTTPS read can still be unwinding after changing stations.
        if (millis() - lastTransfer_ >= RadioStartTimeoutMs) {
            finish("Radio connection timed out.");
        } else if (InternetRadio::result() != InternetRadio::Result::Running) {
            radioStarted_ = InternetRadio::start(Stations[playingStation_].url);
            if (!radioStarted_) {
                finish("Could not start radio.");
            }
        }
        return;
    }
    switch (InternetRadio::result()) {
    case InternetRadio::Result::Running: break;
    case InternetRadio::Result::ConnectionError:
        finish(WiFi.status() == WL_CONNECTED ? "Station connection failed." : "Wi-Fi disconnected.");
        return;
    case InternetRadio::Result::DecodeError:
        finish("Could not decode the station.");
        return;
    default:
        finish(WiFi.status() == WL_CONNECTED ? "Station stream interrupted." : "Wi-Fi disconnected.");
        return;
    }
    if (state_ == State::RadioConnecting) {
        if (InternetRadio::buffered() < RadioPrebufferFrames) {
            if (millis() - lastTransfer_ >= RadioStartTimeoutMs) {
                finish("Radio connection timed out.");
            }
            return;
        }
        if (!AudioCodec::start(AudioCodec::Direction::Playback, !headphones_)) {
            codecDetected_ = AudioCodec::detected();
            finish("Audio output setup failed.");
            return;
        }
        codecDetected_ = true;
        state_ = State::RadioPlaying;
        lastTransfer_ = millis();
        message_ = "Playing live";
        redraw_ = true;
        Serial.printf("Radio | Playing %s\n", Stations[playingStation_].name);
    }

    AudioCodec::Frame frames[BlockSize];
    for (unsigned batch = 0; batch < 4; ++batch) {
        if (radioFramesSent_ == radioFramesRead_) {
            radioFramesSent_ = 0;
            radioFramesRead_ = InternetRadio::read(radioFrames_, BlockSize);
            if (!radioFramesRead_) {
                if (millis() - lastTransfer_ >= RadioDataTimeoutMs) {
                    finish("Station stream interrupted.");
                }
                return;
            }
        }
        const size_t count = radioFramesRead_ - radioFramesSent_;
        for (size_t i = 0; i < count; ++i) {
            const auto& sample = radioFrames_[radioFramesSent_ + i];
            frames[i] = {static_cast<int16_t>(sample.left * volume_ / 100),
                         static_cast<int16_t>(sample.right * volume_ / 100)};
        }
        const int sent = AudioCodec::write(frames, count);
        if (sent < 0 || (!sent && millis() - lastTransfer_ >= TransferTimeoutMs)) {
            finish("Audio output interrupted.");
            return;
        }
        for (int i = 0; i < sent; ++i) {
            radioPeak_ = std::max({radioPeak_, abs(frames[i].left), abs(frames[i].right)});
        }
        if (sent) {
            played_ += sent;
            radioFramesSent_ += sent;
            lastTransfer_ = millis();
        }
        if (static_cast<size_t>(sent) < count) {
            return;
        }
    }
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
    const bool notification = notificationPlaying();
    const unsigned total = playbackCount_;
    if (played_ == total) {
        if (millis() - lastTransfer_ >= DrainTimeMs) {
            if (notification) finishNotification("complete");
            else finish(tone ? "Test tone complete." : "Playback complete.");
        }
        return;
    }

    AudioCodec::Frame frames[BlockSize];
    for (int batch = 0; batch < 4 && played_ < total; ++batch) {
        const unsigned count = std::min(BlockSize, total - played_);
        for (unsigned i = 0; i < count; ++i) {
            const unsigned position = played_ + i;
            const int sample = notification ? notificationSample(notificationSound_, position) :
                               tone ? toneSample(position) : playback_[position];
            const int16_t scaled = sample * volume_ / 100;
            frames[i] = {scaled, scaled};
        }
        const int sent = AudioCodec::write(frames, count);
        if (sent < 0 || (sent == 0 && millis() - lastTransfer_ >= TransferTimeoutMs)) {
            if (notification) finishNotification("stream interrupted");
            else finish("Speaker stream interrupted.");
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
    } else if (state_ == State::Tone || state_ == State::Playing || notificationPlaying()) {
        updatePlayback();
    } else if (playingWav()) {
        updateWav();
    } else if (radioActive()) {
        updateRadio();
    }
}

void AudioMenu::handleRadioKey(char key)
{
    switch (key) {
    case 'w':
        if (selectedStation_ > 0) {
            --selectedStation_;
            redraw_ = true;
        }
        break;
    case 's':
        if (selectedStation_ + 1 < StationCount) {
            ++selectedStation_;
            redraw_ = true;
        }
        break;
    case 'a': adjustVolume(-VolumeStep); break;
    case 'd': adjustVolume(VolumeStep); break;
    case Keypad::Enter: playRadio(selectedStation_); break;
    }
}

bool AudioMenu::handleKey(char key)
{
    if (key == Keypad::Delete || (key == 'l' && view_ == View::Library)) {
        if (radioActive()) {
            finish("Radio stopped.");
        } else if (state_ != State::Idle) {
            close();
        } else if (view_ == View::Library) {
            open(View::Recorder);
            redraw_ = true;
        } else {
            return true;
        }
        return false;
    }
    if (view_ == View::Radio) {
        handleRadioKey(key);
        return false;
    }
    if (view_ == View::Settings) {
        switch (key) {
        case 'a': adjustVolume(-VolumeStep); break;
        case 'd': adjustVolume(VolumeStep); break;
        case 'o': toggleOutput(); break;
        case 'e': startPlayback(State::Tone, nullptr, ToneSamples); break;
        }
        return false;
    }
    if (view_ == View::Library) {
        switch (key) {
        case 'w': moveSelection(-1); break;
        case 's': moveSelection(1); break;
        case 'r': openLibrary(true); break;
        case 'p':
        case Keypad::Enter: playCardRecording(); break;
        }
        return false;
    }
    switch (key) {
    case 'r': record(); break;
    case 'p': startPlayback(State::Playing, recording_, recorded_); break;
    case 's': saveRecording(true); break;
    case 'l': openLibrary(); break;
    }
    return false;
}

bool AudioMenu::handleTap(int x, int y)
{
    if (view_ == View::Library) {
        if (Back.contains(x, y)) {
            handleKey(Keypad::Delete);
        } else if (state_ == State::Idle && Newer.contains(x, y) && page_.newer) {
            loadPage(page_.ids[0], true);
        } else if (state_ == State::Idle && Older.contains(x, y) && page_.older) {
            loadPage(page_.ids[page_.count - 1], false);
        } else if (Rescan.contains(x, y)) {
            openLibrary(true);
        } else {
            for (unsigned i = 0; i < page_.count; ++i) {
                if (recordingRow(i).contains(x, y) && (state_ == State::Idle || i == selected_)) {
                    selected_ = i;
                    playCardRecording();
                    break;
                }
            }
        }
        return false;
    }
    if (view_ == View::Radio || view_ == View::Settings) {
        if (Down.contains(x, y)) {
            adjustVolume(-VolumeStep);
        } else if (Up.contains(x, y)) {
            adjustVolume(VolumeStep);
        } else if (view_ == View::Settings) {
            if (Output.contains(x, y)) {
                toggleOutput();
            } else if (Tone.contains(x, y)) {
                startPlayback(State::Tone, nullptr, ToneSamples);
            } else if (SettingsBack.contains(x, y)) {
                return true;
            }
        } else {
            for (unsigned i = 0; i < StationCount; ++i) {
                if (stationRow(i).contains(x, y)) {
                    playRadio(i);
                    break;
                }
            }
        }
        return false;
    }
    if (Record.contains(x, y)) {
        handleKey('r');
    } else if (Play.contains(x, y)) {
        handleKey('p');
    } else if (Save.contains(x, y)) {
        handleKey('s');
    } else if (Browse.contains(x, y)) {
        handleKey('l');
    }
    return false;
}

void AudioMenu::drawLibrary(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 49);
    display.print("Card recordings");
    for (unsigned i = 0; i < page_.count; ++i) {
        const auto row = recordingRow(i);
        CardRecordings::Name name;
        CardRecordings::fileName(page_.ids[i], name);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (i == selected_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        display.setCursor(row.x + 12, row.y + 9);
        display.print(name);
        display.setCursor(row.x + 179, row.y + 9);
        display.print(state_ == State::Playing && i == selected_ ? "Stop" : "Play");
    }
    Ui::button(display, Back, "Back");
    Ui::button(display, Rescan, "Rescan");
    if (page_.newer) {
        Ui::button(display, Newer, "Newer");
    }
    if (page_.older) {
        Ui::button(display, Older, "Older");
    }
    display.setCursor(12, 284);
    display.print(*message_ ? message_ : page_.count ? "" : "No recordings on card.");
    display.setCursor(12, 305);
    display.print("W/S Move  Enter Play  Del Back");
}

void AudioMenu::drawRadio(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 66);
    display.print("Volume");
    drawVolume(display);
    for (unsigned i = 0; i < StationCount; ++i) {
        const auto row = stationRow(i);
        const bool active = radioActive() && i == playingStation_;
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (i == selectedStation_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        display.setCursor(row.x + 12, row.y + 13);
        display.print(Stations[i].name);
        display.setCursor(row.x + 179, row.y + 13);
        display.print(active ? "Stop" : "Play");
    }
    display.setCursor(12, 270);
    display.print(message_);
    display.setCursor(12, 305);
    display.print("W/S Move   A/D Volume   Del Stop");
}

void AudioMenu::drawVolume(Adafruit_GFX& display) const
{
    Ui::button(display, Down, "-");
    Ui::button(display, Up, "+");
    display.setCursor(164, 66);
    display.printf("%u%%", static_cast<unsigned>(volume_));
}

void AudioMenu::drawSettings(Adafruit_GFX& display) const
{
    Ui::button(display, Output, headphones_ ? "Headphones" : "Speaker");
    drawVolume(display);
    Ui::button(display, Tone, state_ == State::Tone ? "Stop test tone" : "Test tone");
    Ui::button(display, SettingsBack, "Back");
    display.setCursor(12, 218);
    display.print(*message_ ? message_ : codecDetected_ ? "" : "ES8311 unavailable.");
    display.setCursor(12, 294);
    display.print("O Output   A/D Volume   E Tone");
    display.setCursor(12, 305);
    display.print("Del Back");
}

void AudioMenu::draw(Adafruit_GFX& display) const
{
    if (view_ == View::Library) {
        drawLibrary(display);
        return;
    }
    if (view_ == View::Radio) {
        drawRadio(display);
        return;
    }
    if (view_ == View::Settings) {
        drawSettings(display);
        return;
    }

    Ui::button(display, Record, state_ == State::Recording ? "Stop recording" : "Record (10 s max)");
    Ui::button(display, Play, state_ == State::Playing ? "Stop playback" : "Play recording");
    Ui::button(display, Save, savedId_ ? "Saved to SD" : "Save to SD");
    Ui::button(display, Browse, "Card recordings");

    display.setCursor(12, 248);
    if (*message_) {
        display.print(message_);
    } else if (!codecDetected_) {
        display.print("ES8311 unavailable.");
    }
    if (recorded_ && state_ != State::Recording) {
        display.setCursor(12, 263);
        if (savedId_) {
            CardRecordings::Name name;
            CardRecordings::fileName(savedId_, name);
            display.printf("%s  %.1f s", name, static_cast<double>(recorded_) / AudioCodec::SampleRate);
        } else {
            display.printf("Clip in RAM: %.1f s", static_cast<double>(recorded_) / AudioCodec::SampleRate);
        }
    }
    display.setCursor(12, 294);
    display.print("R Record   P Play   Del Stop");
    display.setCursor(12, 305);
    display.print("S Save   L Card recordings");
}

void AudioMenu::printStatus() const
{
    Serial.printf("Audio | ES8311 %s | %s %u%% | Clip: %u samples\n",
                  codecDetected_ ? "detected" : "unavailable",
                  headphones_ ? "Headphones" : "Speaker", static_cast<unsigned>(volume_), recorded_);
    if (view_ == View::Radio && (radioActive() || played_)) {
        Serial.printf("Radio | %s | %s | I2S frames: %u | PCM peak: %d\n",
                      Stations[playingStation_].name, message_, played_, radioPeak_);
    }
}

bool AudioMenu::takeRedraw()
{
    const bool changed = redraw_;
    redraw_ = false;
    return changed;
}
