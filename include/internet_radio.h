#pragma once

#include "audio_codec.h"

namespace InternetRadio {
enum class Result { Stopped, Running, ConnectionError, StreamError, DecodeError };

bool start(const char* url);
void stop();
Result result();
size_t buffered();
size_t read(AudioCodec::Frame* frames, size_t count);
}
