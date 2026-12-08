#include "recording_wav.h"

#include <string.h>

#include "audio_codec.h"

namespace {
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

bool read(FILE* file, int16_t* output, size_t capacity, size_t& samples)
{
    samples = 0;
    if (fseek(file, 0, SEEK_END) != 0) {
        return false;
    }
    const long length = ftell(file);
    uint8_t header[12];
    if (length < static_cast<long>(HeaderSize) || fseek(file, 0, SEEK_SET) != 0 ||
        fread(header, 1, sizeof(header), file) != sizeof(header) ||
        memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
        return false;
    }
    const uint32_t riffSize = read32(header + 4);
    if (riffSize > static_cast<uint32_t>(length - 8) || riffSize < HeaderSize - 8) {
        return false;
    }
    const uint32_t end = riffSize + 8;
    uint32_t position = sizeof(header);
    bool haveFormat = false;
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
            if (size < sizeof(format) || fread(format, 1, sizeof(format), file) != sizeof(format) ||
                read32(format) != 0x00010001 || read32(format + 4) != AudioCodec::SampleRate ||
                read32(format + 8) != AudioCodec::SampleRate * sizeof(int16_t) ||
                read32(format + 12) != 0x00100002) {
                return false;
            }
            haveFormat = true;
        } else if (memcmp(chunk, "data", 4) == 0) {
            const size_t count = size / sizeof(int16_t);
            if (!haveFormat || !count || (size % sizeof(int16_t)) || count > capacity ||
                fread(output, sizeof(int16_t), count, file) != count) {
                return false;
            }
            samples = count;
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
