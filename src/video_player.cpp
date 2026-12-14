#include "video_player.h"

#include <Arduino.h>
#include <algorithm>

#include "audio_menu.h"
#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr unsigned Header = 16;
constexpr unsigned Rate = AudioCodec::SampleRate;
constexpr unsigned SamplesPerMs = Rate / 1000;
static_assert(Rate == 16000, "TMV1 requires 16 kHz audio");
constexpr unsigned DmaMs = 128; // Eight 256-sample buffers.

unsigned read16(const uint8_t* p) { return p[0] | (p[1] << 8); }
unsigned read32(const uint8_t* p) { return read16(p) | (read16(p + 2) << 16); }
}

const char* VideoPlayer::open(const char* path)
{
    close();
    file_ = fopen(path, "rb");
    if (!file_) return "Could not open video.";
    uint8_t h[Header];
    if (fread(h, 1, Header, file_) != Header || memcmp(h, "TMV1", 4) != 0) {
        close();
        return "Invalid TMV header.";
    }
    width_ = read16(h + 4);
    height_ = read16(h + 6);
    count_ = read32(h + 8);
    const unsigned rate = read32(h + 12);
    stride_ = BitmapBytes + (rate ? Rate * 2 : 0);
    // Bound the offset arithmetic to signed 32-bit fseek on the ESP32.
    if (!((width_ == 320 && height_ == 240) || (width_ == 240 && height_ == 320)) ||
        (rate && rate != Rate) || !count_ || count_ > 43200 ||
        fseek(file_, 0, SEEK_END) || ftell(file_) != static_cast<long>(Header + count_ * stride_)) {
        close();
        return "Unsupported or incomplete TMV.";
    }
    buffer_ = static_cast<uint8_t*>(ps_malloc(Slots * stride_));
    if (!buffer_) {
        close();
        return "Not enough PSRAM for video.";
    }
    shown_ = 0;
    sound_ = rate && !audio_.muted();
    reposition(0, false);
    return "";
}

void VideoPlayer::close()
{
    if (file_) {
        if (buffer_ && shown_) Serial.printf("Video | Presented %u | Frames in file %u\n", shown_, count_);
        audio_.stopVideoAudio();
        fclose(file_);
        file_ = nullptr;
    }
    free(buffer_);
    buffer_ = nullptr;
}

unsigned VideoPlayer::positionMs() const
{
    if (paused_ || reset_) return offsetMs_;
    if (!sound_) return offsetMs_ + (millis() - started_);
    const unsigned queued = samples_ / SamplesPerMs;
    const unsigned buffered = queued - offsetMs_;
    return queued - std::min(buffered, DmaMs);
}

void VideoPlayer::reposition(unsigned ms, bool paused)
{
    audio_.stopVideoAudio();
    offsetMs_ = std::min(ms, count_ * 1000 - 1);
    samples_ = offsetMs_ * SamplesPerMs;
    frame_ = nextRead_ = offsetMs_ / 1000;
    paused_ = paused;
    failed_ = false;
    reset_ = dirty_ = true;
    printStatus();
}

void VideoPlayer::handleKey(char key)
{
    const unsigned ms = positionMs();
    if (key == Keypad::Enter) reposition(ms, !paused_);
    if (key == 'q') reposition(ms > 5000 ? ms - 5000 : 0, paused_);
    if (key == 'p' && ms / 1000 + 1 < count_)
        reposition(std::min(ms + 5000, (count_ - 1) * 1000), paused_);
}

void VideoPlayer::handleTap(int x, int y)
{
    const int horizontal = landscape() ? y : x;
    if (paused_ && horizontal < static_cast<int>(width_ / 3)) handleKey('q');
    else if (paused_ && horizontal >= static_cast<int>(width_ * 2 / 3)) handleKey('p');
    else handleKey(Keypad::Enter);
}

void VideoPlayer::printStatus() const
{
    Serial.printf("Video | %s | %ux%u | Frame %u/%u | %s | Samples %u\n",
                  paused_ ? "Paused" : "Playing", width_, height_, frame_ + 1, count_,
                  sound_ ? "PCM" : "Silent", samples_);
}

void VideoPlayer::pumpAudio()
{
    if (!active() || reset_ || paused_ || !sound_ || failed_) return;
    for (unsigned batch = 0; batch < 4 && samples_ / Rate < nextRead_; ++batch) {
        const auto* pcm = reinterpret_cast<const int16_t*>(record(samples_ / Rate) + BitmapBytes);
        const unsigned offset = samples_ % Rate;
        const int sent = audio_.writeVideoAudio(pcm + offset, Rate - offset);
        if (sent < 0) failed_ = true;
        if (sent <= 0) break;
        samples_ += sent;
        lastSample_ = millis();
    }
}

bool VideoPlayer::fill(unsigned first)
{
    if (reset_ || nextRead_ < first) {
        nextRead_ = first;
        if (fseek(file_, Header + first * stride_, SEEK_SET)) return false;
    }
    while (nextRead_ < count_ && nextRead_ < first + Slots) {
        uint8_t* dest = record(nextRead_);
        for (unsigned i = 0; i < stride_; i += 4096) {
            const unsigned bytes = std::min(4096U, stride_ - i);
            if (fread(dest + i, 1, bytes, file_) != bytes) return false;
            pumpAudio();
        }
        ++nextRead_;
    }
    return true;
}

const char* VideoPlayer::update()
{
    if (paused_ && !reset_) return nullptr;
    pumpAudio();
    if (failed_) return "Video audio interrupted.";
    if (!reset_ && sound_ && samples_ == count_ * Rate && millis() - lastSample_ >= DmaMs + 22)
        return "Video complete.";
    const unsigned ms = positionMs();
    if (ms >= count_ * 1000) return "Video complete.";
    if (!fill(ms / 1000)) return "Video read failed.";
    if (!reset_) {
        // Start the e-paper transition before the target second. The audio
        // clock keeps moving while the panel is busy, even on a full refresh.
        const unsigned target = std::min(count_ - 1, (ms + (fullRefresh() ? 1200 : 500)) / 1000);
        if (target > frame_) {
            frame_ = target;
            dirty_ = true;
        }
    }
    return nullptr;
}

void VideoPlayer::draw(Adafruit_GFX& display) const
{
    display.drawBitmap(0, 0, record(frame_), width_, height_, GxEPD_BLACK);
    if (!paused_) return;
    const int y = height_ - 44;
    display.fillRect(0, y, width_, 44, GxEPD_WHITE);
    display.setTextSize(1);
    display.setCursor(8, y + 3);
    display.printf("Paused  %u:%02u / %u:%02u   Del Back",
                   offsetMs_ / 60000, offsetMs_ / 1000 % 60, count_ / 60, count_ % 60);
    const int w = width_ / 3;
    Ui::button(display, {1, y + 15, w - 2, 28}, "Q -5s");
    Ui::button(display, {w + 1, y + 15, w - 2, 28}, "Enter Play");
    Ui::button(display, {2 * w + 1, y + 15, w - 2, 28}, "P +5s");
}

void VideoPlayer::presented()
{
    if (!paused_) ++shown_;
    partials_ = fullRefresh() ? 0 : partials_ + 1;
    dirty_ = false;
    if (reset_) {
        if (!paused_ && sound_ && !audio_.startVideoAudio()) failed_ = true;
        started_ = millis();
        reset_ = false;
    }
    pumpAudio();
}
