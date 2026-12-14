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
static_assert(Rate == 16000, "TMV requires 16 kHz audio");
constexpr unsigned DmaMs = 128; // Eight 256-sample buffers.
constexpr int ControlsHeight = 112;
constexpr int SeekTop = 16;
constexpr int VolumeTop = 43;
constexpr int PlaybackTop = 78;
constexpr int Margin = 10;

unsigned read16(const uint8_t* p) { return p[0] | (p[1] << 8); }
unsigned read32(const uint8_t* p) { return read16(p) | (read16(p + 2) << 16); }
}

const char* VideoPlayer::open(const char* path)
{
    close();
    file_ = fopen(path, "rb");
    if (!file_) return "Could not open video.";
    uint8_t h[Header];
    if (fread(h, 1, Header, file_) != Header ||
        (memcmp(h, "TMV1", 4) != 0 && memcmp(h, "TMV2", 4) != 0)) {
        close();
        return "Invalid TMV header.";
    }
    fps_ = h[3] == '2' ? 2 : 1;
    frameMs_ = 1000 / fps_;
    samplesPerFrame_ = Rate / fps_;
    width_ = read16(h + 4);
    height_ = read16(h + 6);
    count_ = read32(h + 8);
    const unsigned rate = read32(h + 12);
    stride_ = BitmapBytes + (rate ? samplesPerFrame_ * 2 : 0);
    // Bound the offset arithmetic to signed 32-bit fseek on the ESP32.
    if (!((width_ == 320 && height_ == 240) || (width_ == 240 && height_ == 320)) ||
        (rate && rate != Rate) || !count_ || count_ > 43200 * fps_ ||
        count_ > (INT32_MAX - Header) / stride_ ||
        fseek(file_, 0, SEEK_END) || ftell(file_) != static_cast<long>(Header + count_ * stride_)) {
        close();
        return "Unsupported or incomplete TMV.";
    }
    buffer_ = static_cast<uint8_t*>(ps_malloc(slots() * stride_));
    if (!buffer_) {
        close();
        return "Not enough PSRAM for video.";
    }
    shown_ = skipped_ = playedMs_ = 0;
    showVolume_ = false;
    reset_ = true;
    sound_ = rate && !audio_.muted();
    reposition(0, false);
    return "";
}

void VideoPlayer::close()
{
    if (file_) {
        if (buffer_ && shown_) {
            if (!paused_ && !reset_) playedMs_ += millis() - started_;
            Serial.printf("Video | Presented %u | Frames in file %u | Skipped %u | Playback %lu ms | %.2f fps\n",
                          shown_, count_, skipped_, static_cast<unsigned long>(playedMs_),
                          playedMs_ ? shown_ * 1000.0 / playedMs_ : 0.0);
        }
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
    if (!paused_ && !reset_) playedMs_ += millis() - started_;
    audio_.stopVideoAudio();
    offsetMs_ = std::min(ms, durationMs() - 1);
    samples_ = offsetMs_ * SamplesPerMs;
    frame_ = nextRead_ = offsetMs_ / frameMs_;
    paused_ = paused;
    failed_ = false;
    reset_ = dirty_ = true;
    printStatus();
}

void VideoPlayer::handleKey(char key)
{
    const unsigned ms = positionMs();
    if ((key == 'a' || key == 'd') && stride_ > BitmapBytes) {
        audio_.stepVolume(key == 'd');
        if (!sound_ && !audio_.muted()) {
            sound_ = true;
            reposition(ms, paused_);
        }
        // During playback put the indicator on the next scheduled frame.
        // A separate refresh just for the level would delay the video.
        showVolume_ = !paused_;
        if (paused_) dirty_ = true;
        return;
    }
    if (key == Keypad::Enter) reposition(ms, !paused_);
    if (key == 'q') reposition(ms > 5000 ? ms - 5000 : 0, paused_);
    if (key == 'p' && ms / frameMs_ + 1 < count_)
        reposition(std::min(ms + 5000, (count_ - 1) * frameMs_), paused_);
}

void VideoPlayer::handleTap(int x, int y)
{
    if (!paused_) {
        handleKey(Keypad::Enter);
        return;
    }
    // Touch coordinates stay in physical portrait rotation during playback.
    const int horizontal = landscape() ? y : x;
    const int vertical = landscape() ? static_cast<int>(height_) - 1 - x : y;
    const int row = vertical - (static_cast<int>(height_) - ControlsHeight);
    const int w = width_ / 3;
    if (row >= SeekTop && row < VolumeTop) {
        const int length = width_ - 2 * Margin;
        const unsigned pos = std::max(0, std::min(length, horizontal - Margin));
        reposition(std::min(count_ - 1, pos * count_ / length) * frameMs_, true);
    } else if (row >= VolumeTop && row < PlaybackTop) {
        if (horizontal < w) handleKey('a');
        else if (horizontal >= 2 * w) handleKey('d');
    } else if (row < 0 || row >= PlaybackTop) {
        handleKey(horizontal < w ? 'q' : horizontal >= 2 * w ? 'p' : Keypad::Enter);
    }
}

void VideoPlayer::printStatus() const
{
    Serial.printf("Video | %s | %ux%u | Frame %u/%u | %s | Samples %u | Source %u fps | Skipped %u\n",
                  paused_ ? "Paused" : "Playing", width_, height_, frame_ + 1, count_,
                  sound_ ? "PCM" : "Silent", samples_, fps_, skipped_);
}

void VideoPlayer::pumpAudio()
{
    if (!active() || reset_ || paused_ || !sound_ || failed_) return;
    for (unsigned batch = 0; batch < 4 && samples_ / samplesPerFrame_ < nextRead_; ++batch) {
        const auto* pcm = reinterpret_cast<const int16_t*>(record(samples_ / samplesPerFrame_) + BitmapBytes);
        const unsigned offset = samples_ % samplesPerFrame_;
        const int sent = audio_.writeVideoAudio(pcm + offset, samplesPerFrame_ - offset);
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
    while (nextRead_ < count_ && nextRead_ < first + slots()) {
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
    if (!reset_ && sound_ && samples_ == count_ * samplesPerFrame_ && millis() - lastSample_ >= DmaMs + 22)
        return "Video complete.";
    const unsigned ms = positionMs();
    if (ms >= durationMs()) return "Video complete.";
    if (!fill(ms / frameMs_)) return "Video read failed.";
    if (!reset_) {
        // Pick the frame expected when this refresh finishes. Never skip PCM.
        // Compensate for measured e-paper lag with 2 fps PCM playback.
        const unsigned leadMs = (fullRefresh() ? 1200U : 500U) + (sound_ && fps_ == 2 ? 400U : 0U);
        const unsigned target = std::min(count_ - 1, (ms + leadMs) / frameMs_);
        if (target > frame_) {
            skipped_ += target - frame_ - 1;
            frame_ = target;
            dirty_ = true;
        }
    }
    return nullptr;
}

void VideoPlayer::draw(Adafruit_GFX& display) const
{
    display.drawBitmap(0, 0, record(frame_), width_, height_, GxEPD_BLACK);
    if (!paused_) {
        if (showVolume_) {
            display.fillRect(5, 5, 62, 18, GxEPD_WHITE);
            display.drawRect(5, 5, 62, 18, GxEPD_BLACK);
            display.setTextSize(1);
            display.setCursor(11, 10);
            display.printf("Vol %3u%%", audio_.volume());
        }
        return;
    }
    const int y = height_ - ControlsHeight;
    display.fillRect(0, y, width_, ControlsHeight, GxEPD_WHITE);
    display.setTextSize(1);
    display.setCursor(8, y + 3);
    const unsigned seconds = (durationMs() + 999) / 1000;
    display.printf("Paused %u:%02u/%u:%02u  %u fps  Del Back",
                   offsetMs_ / 60000, offsetMs_ / 1000 % 60, seconds / 60, seconds % 60, fps_);
    const int length = width_ - 2 * Margin;
    const int cursor = Margin + static_cast<uint64_t>(length) * offsetMs_ / durationMs();
    display.drawRect(Margin, y + SeekTop + 9, length, 8, GxEPD_BLACK);
    display.fillRect(Margin, y + SeekTop + 9, cursor - Margin, 8, GxEPD_BLACK);
    display.fillRect(cursor - 3, y + SeekTop + 4, 6, 18, GxEPD_BLACK);
    const int w = width_ / 3;
    if (stride_ > BitmapBytes) {
        Ui::button(display, {1, y + VolumeTop, w - 2, 31}, "A Vol -");
        Ui::button(display, {2 * w + 1, y + VolumeTop, w - 2, 31}, "D Vol +");
        display.setCursor(w + (w - 48) / 2, y + VolumeTop + 11);
        display.printf("Vol %3u%%", audio_.volume());
    } else {
        display.setCursor((width_ - 84) / 2, y + VolumeTop + 11);
        display.print("No audio track");
    }
    Ui::button(display, {1, y + PlaybackTop, w - 2, 31}, "Q -5s");
    Ui::button(display, {w + 1, y + PlaybackTop, w - 2, 31}, "Enter Play");
    Ui::button(display, {2 * w + 1, y + PlaybackTop, w - 2, 31}, "P +5s");
}

void VideoPlayer::presented()
{
    showVolume_ = false;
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
