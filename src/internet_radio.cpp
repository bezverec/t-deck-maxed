#include "internet_radio.h"

#include <Arduino.h>
#include <algorithm>
#include <atomic>
#include <esp_http_client.h>
#include <freertos/stream_buffer.h>
#include <memory>

// minimp3 (CC0), upstream revision 6f07938df2190ea8b16962af5fae8bdea3a2d5f3.
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include <minimp3.h>

extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace {
using InternetRadio::Result;
using AudioCodec::Frame;

constexpr size_t PcmBytes = AudioCodec::SampleRate * sizeof(Frame);
constexpr int StreamTimeoutMs = 4500;
constexpr int ReadBytes = 1024;
constexpr int RefillThreshold = 2048;
constexpr int FrameTail = 1536;
constexpr int DecodeLimit = 32 * 1024;
constexpr size_t OutputFrames = 256;

StaticStreamBuffer_t bufferStorage;
StreamBufferHandle_t pcmBuffer = nullptr;
std::atomic<Result> streamResult{Result::Stopped};
std::atomic<bool> cancelled{false};

struct Decoder {
    mp3dec_t decoder;
    uint8_t input[RefillThreshold + ReadBytes];
    mp3d_sample_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
    Frame output[OutputFrames];
    size_t outputCount = 0;
    int rate = 0;
    int ticks = 0;
    int sumLeft = 0;
    int sumRight = 0;

    bool flush()
    {
        const auto* data = reinterpret_cast<const uint8_t*>(output);
        const size_t bytes = outputCount * sizeof(Frame);
        for (size_t sent = 0; sent < bytes;) {
            if (cancelled.load()) {
                return false;
            }
            const size_t room = xStreamBufferSpacesAvailable(pcmBuffer) / sizeof(Frame) * sizeof(Frame);
            if (room) {
                sent += xStreamBufferSend(pcmBuffer, data + sent, std::min(room, bytes - sent), 0);
            } else {
                vTaskDelay(1);
            }
        }
        outputCount = 0;
        return true;
    }

    bool convert(int count, const mp3dec_frame_info_t& info)
    {
        // Average over each 16 kHz output interval, preserving fractional
        // phase across MP3 frames and reducing aliasing when downsampling.
        if (rate != info.hz) {
            rate = info.hz;
            ticks = sumLeft = sumRight = 0;
        }
        for (int i = 0; i < count; ++i) {
            const int left = samples[i * info.channels];
            const int right = samples[i * info.channels + info.channels - 1];
            for (int remaining = AudioCodec::SampleRate; remaining > 0;) {
                const int weight = std::min(remaining, rate - ticks);
                sumLeft += left * weight;
                sumRight += right * weight;
                remaining -= weight;
                ticks += weight;
                if (ticks == rate) {
                    output[outputCount++] = {static_cast<int16_t>(sumLeft / rate),
                                             static_cast<int16_t>(sumRight / rate)};
                    ticks = sumLeft = sumRight = 0;
                    if (outputCount == OutputFrames && !flush()) {
                        return false;
                    }
                }
            }
        }
        return true;
    }
};

Result decode(esp_http_client_handle_t client)
{
    std::unique_ptr<Decoder> decoder(new (std::nothrow) Decoder);
    if (!decoder) {
        return Result::DecodeError;
    }
    mp3dec_init(&decoder->decoder);
    int available = 0;
    int consumed = 0;
    int withoutAudio = 0;
    while (!cancelled.load()) {
        if (available - consumed < RefillThreshold) {
            available -= consumed;
            memmove(decoder->input, decoder->input + consumed, available);
            consumed = 0;
            const int bytes = esp_http_client_read(client, reinterpret_cast<char*>(decoder->input) + available,
                                                   ReadBytes);
            if (bytes <= 0) {
                Serial.printf("Radio | Stream read ended (%d)\n", bytes);
                return Result::StreamError;
            }
            available += bytes;
            if (available < RefillThreshold) {
                continue;
            }
        }
        mp3dec_frame_info_t info{};
        const int count = mp3dec_decode_frame(&decoder->decoder, decoder->input + consumed,
                                               available - consumed, decoder->samples, &info);
        if (info.frame_bytes <= 0) {
            return Result::DecodeError;
        }
        // A sync word near the end can start an incomplete MP3 frame.
        const int used = info.hz ? info.frame_bytes : std::min(info.frame_bytes, available - consumed - FrameTail);
        consumed += used;
        if (count > 0 && info.hz > 0 && (info.channels == 1 || info.channels == 2)) {
            withoutAudio = 0;
            if (!decoder->convert(count, info) || !decoder->flush()) {
                return Result::Stopped;
            }
        } else {
            withoutAudio += used;
            if (withoutAudio >= DecodeLimit) {
                return Result::DecodeError;
            }
        }
    }
    return Result::Stopped;
}

void streamTask(void* arg)
{
    esp_http_client_config_t config{};
    config.url = static_cast<const char*>(arg);
    config.timeout_ms = StreamTimeoutMs;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.buffer_size = 2048;
    auto client = esp_http_client_init(&config);
    Result outcome = Result::ConnectionError;
    if (client) {
        esp_http_client_set_header(client, "Icy-MetaData", "0");
        const esp_err_t opened = esp_http_client_open(client, 0);
        if (opened == ESP_OK && !cancelled.load()) {
            esp_http_client_fetch_headers(client);
            const int status = esp_http_client_get_status_code(client);
            if (status == 200) {
                outcome = decode(client);
            } else {
                Serial.printf("Radio | HTTP %d\n", status);
            }
        } else if (opened != ESP_OK) {
            Serial.printf("Radio | HTTPS open failed (%s)\n", esp_err_to_name(opened));
        }
        esp_http_client_cleanup(client);
    }
    streamResult.store(cancelled.load() ? Result::Stopped : outcome);
    vTaskDelete(nullptr);
}
}

namespace InternetRadio {
bool start(const char* url)
{
    if (result() == Result::Running) {
        return false;
    }
    if (!pcmBuffer) {
        auto* storage = static_cast<uint8_t*>(ps_malloc(PcmBytes + 1));
        if (!storage) {
            return false;
        }
        pcmBuffer = xStreamBufferCreateStatic(PcmBytes + 1, sizeof(Frame), storage, &bufferStorage);
    }
    xStreamBufferReset(pcmBuffer);
    cancelled.store(false);
    streamResult.store(Result::Running);
    if (xTaskCreate(streamTask, "internet-radio", 18432, const_cast<char*>(url), 1, nullptr) != pdPASS) {
        streamResult.store(Result::Stopped);
        return false;
    }
    return true;
}

void stop()
{
    cancelled.store(true);
}

Result result()
{
    return streamResult.load();
}

size_t buffered()
{
    return xStreamBufferBytesAvailable(pcmBuffer) / sizeof(Frame);
}

size_t read(Frame* frames, size_t count)
{
    return xStreamBufferReceive(pcmBuffer, frames, count * sizeof(Frame), 0) / sizeof(Frame);
}
}
