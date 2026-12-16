#pragma once

#include <algorithm>
#include <stdint.h>
#include <string.h>

namespace Ble {
struct Device {
    uint8_t address[6];
    uint8_t type;
    int rssi;
    char name[25];
    bool complete;

    // Advertising and scan response each contain length-prefixed AD fields.
    void readName(const uint8_t* data, size_t size)
    {
        while (size) {
            const size_t length = *data++;
            if (!length || length > --size) return;
            const bool full = data[0] == 0x09;
            if (length > 1 && (full || (data[0] == 0x08 && !complete))) {
                const size_t n = std::min(length - 1, sizeof(name) - 1);
                for (size_t i = 0; i < n; ++i) {
                    const uint8_t ch = data[i + 1];
                    name[i] = ch >= 32 && ch < 127 ? char(ch) : '?';
                }
                name[n] = 0;
                complete = full;
            }
            data += length;
            size -= length;
        }
    }
};

struct Results {
    static constexpr int Capacity = 30;
    Device devices[Capacity] = {};
    int count = 0;
    bool limited = false;

    void add(const uint8_t* address, uint8_t type, int rssi, const uint8_t* data, size_t adv, size_t response)
    {
        if (adv > 31 || response > 31 || rssi == 127) return;
        int i = 0;
        while (i < count && (devices[i].type != type || memcmp(devices[i].address, address, 6))) ++i;
        if (i == count) {
            if (count == Capacity) {
                limited = true;
                return;
            }
            devices[i] = {};
            memcpy(devices[i].address, address, 6);
            devices[i].type = type;
            ++count;
        }
        Device& device = devices[i];
        device.rssi = rssi;
        device.readName(data, adv);
        device.readName(data + adv, response);
    }

    void sort()
    {
        std::sort(devices, devices + count, [](const Device& a, const Device& b) { return a.rssi > b.rssi; });
    }
};
}
