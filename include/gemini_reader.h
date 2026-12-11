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
class TrustStore {
public:
    static constexpr unsigned Capacity = 12;

    bool load();
    const Capsule* find(const char* host) const;
    const Capsule* first() const;
    const Capsule* at(unsigned index) const;
    unsigned count() const;
    bool full() const;
    bool save(const Capsule& capsule);
    bool remove(const char* host);

private:
    Capsule capsules_[Capacity]{};
};

const char* probe(const char* host, const std::atomic<bool>& cancelled, Capsule& candidate);
const char* fetch(const ReaderWeb::Address& address, const Capsule& capsule, const std::atomic<bool>& cancelled,
                  ReaderWeb::Page& page, bool& certificateChanged);
}
