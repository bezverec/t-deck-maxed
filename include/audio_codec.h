#pragma once

#include <stddef.h>
#include <stdint.h>

namespace AudioCodec {
constexpr unsigned SampleRate = 16000;

struct Frame {
    int16_t left;
    int16_t right;
};

enum class Direction { Playback, Capture };

bool begin();
bool detected();
bool start(Direction direction, bool speaker = true);
bool stop();
int read(Frame* frames, size_t count);
int write(const Frame* frames, size_t count);
}
