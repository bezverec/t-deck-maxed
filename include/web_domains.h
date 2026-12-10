#pragma once

#include <stdint.h>

#include "reader_web.h"

class WebDomains {
public:
    static constexpr unsigned Capacity = 8;
    void load();
    bool approved(const char* host) const;
    bool add(const char* host);
    bool remove(unsigned index);
    unsigned count() const { return saved_.count; }
    const char* name(unsigned index) const { return saved_.names[index]; }

private:
    struct Saved {
        char names[Capacity][ReaderWeb::HostBytes]{};
        uint8_t count = 0;
    };
    bool store(const Saved& next);
    Saved saved_;
};
