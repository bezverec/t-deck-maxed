#pragma once

#include <stdint.h>
#include <time.h>

namespace Gps {
enum class State { Starting, NoData, Acquiring, Fixed, Off, Suspended, PowerFailed };

struct Reading {
    State state;
    uint8_t satellites;
    int32_t latitudeE5;
    int32_t longitudeE5;
};

void begin(bool enabled);
bool setEnabled(bool enabled);
bool suspend();
void resume();
void update();
Reading reading();
time_t utcNow();
const char* label(State state);
void printStatus();
}
