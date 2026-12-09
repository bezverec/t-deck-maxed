#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "audio_codec.h"

namespace RecordingWav {
constexpr size_t HeaderSize = 44;
void makeHeader(uint8_t (&header)[HeaderSize], size_t samples);
bool read(FILE* file, int16_t* output, size_t capacity, size_t& samples);

class Stream {
public:
    enum class Result { Ok, IoError, InvalidWav };

    Result open(const char* path);
    void close();
    size_t read(AudioCodec::Frame* output, size_t capacity);
    bool ended() const { return ended_; }
    bool failed() const { return failed_; }

private:
    bool nextFrame();

    FILE* file_ = nullptr;
    unsigned rate_ = 0;
    unsigned channels_ = 0;
    size_t unreadFrames_ = 0;
    int16_t input_[512];
    size_t inputCount_ = 0;
    size_t inputPosition_ = 0;
    AudioCodec::Frame frame_{};
    unsigned frameTicks_ = 0;
    bool ended_ = false;
    bool failed_ = false;
};
}
