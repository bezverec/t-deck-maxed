// Host test: c++ -std=c++17 -Iinclude tests/ble_results.cpp
#include "ble_results.h"

#include <cassert>

int main()
{
    Ble::Results list;
    uint8_t address[6]{};
    const uint8_t packet[] = {2, 1, 6, 3, 8, 'A', 'B', 5, 9, 'T', 'e', 's', 't'};
    list.add(address, 0, -70, packet, 7, 6);
    list.add(address, 0, -66, packet, 7, 0);
    assert(list.count == 1 && list.devices[0].rssi == -66);
    assert(!strcmp(list.devices[0].name, "Test"));
    list.add(address, 1, -40, packet, 7, 0);
    list.sort();
    assert(list.count == 2 && !strcmp(list.devices[0].name, "AB"));
    assert(list.devices[0].rssi == -40);
    const uint8_t malformed[] = {9, 9, 'X'};
    list.add(address, 2, -60, malformed, sizeof(malformed), 0);
    assert(!list.devices[2].name[0]);
    list.add(address, 2, -60, packet, 32, 0);
    assert(!list.devices[2].name[0]);
    const uint8_t controls[] = {4, 9, 'A', 10, 0};
    list.add(address, 2, -55, controls, sizeof(controls), 0);
    assert(!strcmp(list.devices[2].name, "A??"));
    uint8_t longest[31] = {30, 9};
    memset(longest + 2, 'x', 29);
    for (int i = 1; i < 80; ++i) {
        address[0] = i;
        list.add(address, 0, -60, longest, sizeof(longest), 0);
    }
    assert(list.count == Ble::Results::Capacity && list.limited);
    assert(strlen(list.devices[3].name) == 24);
    address[0] = 1;
    list.add(address, 0, -20, packet, 7, 6);
    list.sort();
    assert(!strcmp(list.devices[0].name, "Test"));
}
