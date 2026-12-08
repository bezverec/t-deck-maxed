#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace RecordingWav {
constexpr size_t HeaderSize = 44;
void makeHeader(uint8_t (&header)[HeaderSize], size_t samples);
bool read(FILE* file, int16_t* output, size_t capacity, size_t& samples);
}
