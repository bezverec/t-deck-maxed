#include "board_io.h"

#include <Wire.h>

#include "board_pins.h"

namespace BoardIO {
int readRegister(uint8_t address, uint8_t reg, uint8_t length)
{
    Wire.beginTransmission(address);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(address, length) != length) {
        return -1;
    }

    int value = 0;
    for (uint8_t byte = 0; byte < length; ++byte) {
        value |= Wire.read() << (8 * byte);
    }
    return value;
}

bool writeRegister(uint8_t address, uint8_t reg, uint8_t value)
{
    Wire.beginTransmission(address);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

static bool updateExpanderRegister(uint8_t reg, uint8_t mask, bool high)
{
    const int value = readRegister(Board::ExpanderAddress, reg);
    return value >= 0 && writeRegister(Board::ExpanderAddress, reg,
                                        high ? (value | mask) : (value & ~mask));
}

bool writeExpanderPin(uint8_t pin, bool high)
{
    constexpr uint8_t outputRegister = 0x02;
    return updateExpanderRegister(outputRegister + pin / 8, 1U << (pin % 8), high);
}

bool setExpanderOutput(uint8_t pin, bool high)
{
    constexpr uint8_t configRegister = 0x06;
    // Load the output latch before enabling the output to avoid a power glitch.
    return writeExpanderPin(pin, high) &&
           updateExpanderRegister(configRegister + pin / 8, 1U << (pin % 8), false);
}
}
