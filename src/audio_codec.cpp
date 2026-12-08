#include "audio_codec.h"

#include <Arduino.h>
#include <driver/i2s.h>

#include "board_io.h"
#include "board_pins.h"

namespace {
constexpr auto I2sPort = I2S_NUM_0;
constexpr uint8_t CodecId = 0xFD;
constexpr uint8_t Reset = 0x00;
constexpr uint8_t DacControl = 0x31;
bool i2sInstalled = false;
bool codecPowered = false;

struct Register {
    uint8_t address;
    uint8_t value;
};

bool writeRegister(uint8_t address, uint8_t value)
{
    return BoardIO::writeRegister(Board::AudioAddress, address, value);
}

bool startI2s(AudioCodec::Direction direction)
{
    const bool playback = direction == AudioCodec::Direction::Playback;
    i2s_config_t config{};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | (playback ? I2S_MODE_TX : I2S_MODE_RX));
    config.sample_rate = AudioCodec::SampleRate;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.bits_per_chan = I2S_BITS_PER_CHAN_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    config.dma_buf_count = 8;
    config.dma_buf_len = 256;
    config.tx_desc_auto_clear = true;
    if (i2s_driver_install(I2sPort, &config, 0, nullptr) != ESP_OK) {
        return false;
    }
    i2sInstalled = true;
    i2s_pin_config_t pins{};
    pins.mck_io_num = Board::AudioMclk;
    pins.bck_io_num = Board::AudioBclk;
    pins.ws_io_num = Board::AudioWs;
    pins.data_out_num = playback ? Board::AudioDataOut : I2S_PIN_NO_CHANGE;
    pins.data_in_num = playback ? I2S_PIN_NO_CHANGE : Board::AudioDataIn;
    return i2s_set_pin(I2sPort, &pins) == ESP_OK &&
           (!playback || i2s_zero_dma_buffer(I2sPort) == ESP_OK);
}

bool startCodec(AudioCodec::Direction direction)
{
    const bool playback = direction == AudioCodec::Direction::Playback;
    if (!writeRegister(Reset, 0x1F)) {
        return false;
    }
    codecPowered = true;
    delay(20);
    if (!writeRegister(Reset, 0x00) || !writeRegister(Reset, 0x80) ||
        !writeRegister(DacControl, 0x60)) {
        return false;
    }

    // ES8311 slave, 16-bit I2S. Clock coefficients follow Espressif's
    // ES8311 table for 4.096 MHz MCLK and 16 kHz LRCK.
    const Register common[] = {
        {0x01, 0x3F}, {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10},
        {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},
        {0x09, 0x0C}, {0x0A, 0x0C}, {0x0D, 0x01}, {0x44, 0x08},
    };
    for (const auto& reg : common) {
        if (!writeRegister(reg.address, reg.value)) {
            return false;
        }
    }

    if (playback) {
        return writeRegister(0x12, 0x00) && writeRegister(0x13, 0x10) &&
               writeRegister(0x32, 0xBF) && writeRegister(0x37, 0x08) &&
               writeRegister(DacControl, 0x00);
    }
    return writeRegister(0x12, 0x02) && writeRegister(0x14, 0x1A) &&
           writeRegister(0x16, 0x05) && writeRegister(0x17, 0xBF) &&
           writeRegister(0x1C, 0x6A) && writeRegister(0x0E, 0x02);
}
}

namespace AudioCodec {
bool begin()
{
    return BoardIO::setExpanderOutput(Board::AudioAmplifier, false) && detected();
}

bool detected()
{
    return BoardIO::readRegister(Board::AudioAddress, CodecId) == 0x83 &&
           BoardIO::readRegister(Board::AudioAddress, CodecId + 1) == 0x11;
}

bool start(Direction direction, bool speaker)
{
    if (i2sInstalled || !begin() ||
        !BoardIO::setExpanderOutput(Board::AudioRoute, false)) {
        return false;
    }
    if (!startI2s(direction) || !startCodec(direction) ||
        (direction == Direction::Playback && speaker &&
         !BoardIO::writeExpanderPin(Board::AudioAmplifier, true))) {
        stop();
        return false;
    }
    return true;
}

bool stop()
{
    bool ok = BoardIO::writeExpanderPin(Board::AudioAmplifier, false);
    if (codecPowered) {
        ok &= writeRegister(DacControl, 0x60);
        ok &= writeRegister(0x0E, 0xFF);
        ok &= writeRegister(0x12, 0x02);
        ok &= writeRegister(0x0D, 0xFA);
        ok &= writeRegister(0x01, 0x00);
        codecPowered = false;
    }
    if (i2sInstalled) {
        ok &= i2s_driver_uninstall(I2sPort) == ESP_OK;
        i2sInstalled = false;
    }
    return ok;
}

int read(Frame* frames, size_t count)
{
    size_t bytes = 0;
    const esp_err_t result = i2s_read(I2sPort, frames, count * sizeof(Frame), &bytes, 0);
    return result == ESP_OK || result == ESP_ERR_TIMEOUT ? static_cast<int>(bytes / sizeof(Frame)) : -1;
}

int write(const Frame* frames, size_t count)
{
    size_t bytes = 0;
    const esp_err_t result = i2s_write(I2sPort, frames, count * sizeof(Frame), &bytes, 0);
    return result == ESP_OK || result == ESP_ERR_TIMEOUT ? static_cast<int>(bytes / sizeof(Frame)) : -1;
}
}
