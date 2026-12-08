#pragma once

#include <stdint.h>

namespace BoardIO {
int readRegister(uint8_t address, uint8_t reg, uint8_t length = 1);
bool writeRegister(uint8_t address, uint8_t reg, uint8_t value);
bool writeExpanderPin(uint8_t pin, bool high);
bool setExpanderOutput(uint8_t pin, bool high);
}
