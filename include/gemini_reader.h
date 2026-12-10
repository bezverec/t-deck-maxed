#pragma once

#include <stdint.h>

#include "reader_web.h"

namespace Gemini {
constexpr size_t HostBytes = 128;
constexpr size_t PinBytes = 32;

struct Capsule {
    char host[HostBytes]{};
    uint8_t pin[PinBytes]{};
};

bool normalizeHost(const char* input, char (&host)[HostBytes]);
bool parsePin(const char* input, uint8_t (&pin)[PinBytes]);
void load(Capsule& capsule);
bool save(const Capsule& capsule);
bool clear();
const char* fetch(const ReaderWeb::Address& address, const Capsule& capsule, const std::atomic<bool>& cancelled,
                  ReaderWeb::Page& page);
}
