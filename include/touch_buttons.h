#pragma once

#include <stdint.h>

namespace TouchInput {
struct Events {
    uint8_t buttons = 0;
    int16_t x = -1;
    int16_t y = -1;
};

void begin();
Events read();
}
