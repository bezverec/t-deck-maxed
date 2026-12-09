#include "recording_wav.h"

#include <string.h>
#include <algorithm>

namespace {
struct Format {
    unsigned rate = 0;
    unsigned channels = 0;
    size_t frames = 0;
};

uint32_t read32(const uint8_t* bytes)
{
    return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

void write32(uint8_t* bytes, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        bytes[i] = static_cast<uint8_t>(value >> (i * 8));
    }
}
}

namespace RecordingWav {
void makeHeader(uint8_t (&header)[HeaderSize], size_t samples)
{
    const uint8_t pcm[] = {
        'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 16, 0,
        'd', 'a', 't', 'a', 0, 0, 0, 0,
    };
    memcpy(header, pcm, sizeof(header));
    const uint32_t bytes = samples * sizeof(int16_t);
    write32(header + 4, HeaderSize - 8 + bytes);
    write32(header + 24, AudioCodec::SampleRate);
    write32(header + 28, AudioCodec::SampleRate * sizeof(int16_t));
    write32(header + 40, bytes);
}

}

namespace {
bool findData(FILE* file, Format& info)
{
    if (fseek(file, 0, SEEK_END) != 0) {
        return false;
    }
    const long length = ftell(file);
    uint8_t header[12];
    if (length < static_cast<long>(RecordingWav::HeaderSize) || fseek(file, 0, SEEK_SET) != 0 ||
        fread(header, 1, sizeof(header), file) != sizeof(header) ||
        memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
        return false;
    }
    const uint32_t riffSize = read32(header + 4);
    if (riffSize > static_cast<uint32_t>(length - 8) || riffSize < RecordingWav::HeaderSize - 8) {
        return false;
    }
    const uint32_t end = riffSize + 8;
    uint32_t position = sizeof(header);
    while (end - position >= 8) {
        uint8_t chunk[8];
        if (fread(chunk, 1, sizeof(chunk), file) != sizeof(chunk)) {
            return false;
        }
        position += sizeof(chunk);
        const uint32_t size = read32(chunk + 4);
        if (size > end - position || (size & 1U) > end - position - size) {
            return false;
        }

        if (memcmp(chunk, "fmt ", 4) == 0) {
            uint8_t format[16];
            if (size < sizeof(format) || fread(format, 1, sizeof(format), file) != sizeof(format)) {
                return false;
            }
            const uint32_t type = read32(format);
            const unsigned channels = type >> 16;
            const unsigned rate = read32(format + 4);
            const unsigned frameSize = channels * sizeof(int16_t);
            if ((type & 0xFFFFU) != 1 || (channels != 1 && channels != 2) ||
                rate < 8000 || rate > 48000 || read32(format + 8) != rate * frameSize ||
                read32(format + 12) != (16U << 16 | frameSize)) {
                return false;
            }
            info.rate = rate;
            info.channels = channels;
        } else if (memcmp(chunk, "data", 4) == 0) {
            const size_t frameSize = info.channels * sizeof(int16_t);
            if (!frameSize || !size || size % frameSize) {
                return false;
            }
            info.frames = size / frameSize;
            return true;
        }

        position += size + (size & 1U);
        if (fseek(file, position, SEEK_SET) != 0) {
            return false;
        }
    }
    return false;
}
}

namespace RecordingWav {
bool read(FILE* file, int16_t* output, size_t capacity, size_t& samples)
{
    samples = 0;
    Format info;
    if (!findData(file, info) || info.rate != AudioCodec::SampleRate || info.channels != 1 ||
        info.frames > capacity || fread(output, sizeof(int16_t), info.frames, file) != info.frames) {
        return false;
    }
    samples = info.frames;
    return true;
}

Stream::Result Stream::open(const char* path)
{
    close();
    file_ = fopen(path, "rb");
    if (!file_) {
        return Result::IoError;
    }
    Format info;
    if (!findData(file_, info)) {
        const auto error = ferror(file_) ? Result::IoError : Result::InvalidWav;
        close();
        return error;
    }
    rate_ = info.rate;
    channels_ = info.channels;
    unreadFrames_ = info.frames;
    return Result::Ok;
}

void Stream::close()
{
    if (file_) {
        fclose(file_);
        file_ = nullptr;
    }
    inputCount_ = inputPosition_ = frameTicks_ = 0;
    ended_ = failed_ = false;
}

bool Stream::nextFrame()
{
    if (inputPosition_ == inputCount_) {
        const size_t count = std::min(unreadFrames_, sizeof(input_) / sizeof(input_[0]) / channels_);
        if (!count) {
            ended_ = true;
            return false;
        }
        if (fread(input_, channels_ * sizeof(int16_t), count, file_) != count) {
            failed_ = true;
            return false;
        }
        unreadFrames_ -= count;
        inputCount_ = count * channels_;
        inputPosition_ = 0;
    }
    frame_ = {input_[inputPosition_], input_[inputPosition_ + channels_ - 1]};
    inputPosition_ += channels_;
    frameTicks_ = AudioCodec::SampleRate;
    return true;
}

size_t Stream::read(AudioCodec::Frame* output, size_t capacity)
{
    if (!file_ || ended_ || failed_) {
        return 0;
    }
    size_t count = 0;
    while (count < capacity) {
        unsigned ticks = 0;
        int32_t left = 0;
        int32_t right = 0;
        // Average over one output frame, carrying fractional phase between reads.
        while (ticks < rate_) {
            if (!frameTicks_ && !nextFrame()) {
                break;
            }
            const unsigned weight = std::min(frameTicks_, rate_ - ticks);
            left += frame_.left * static_cast<int32_t>(weight);
            right += frame_.right * static_cast<int32_t>(weight);
            ticks += weight;
            frameTicks_ -= weight;
        }
        if (!ticks || failed_) {
            break;
        }
        output[count++] = {static_cast<int16_t>(left / static_cast<int32_t>(ticks)),
                           static_cast<int16_t>(right / static_cast<int32_t>(ticks))};
        if (ended_) {
            break;
        }
    }
    return count;
}
}
