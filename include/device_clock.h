#pragma once

#include <stdint.h>
#include <time.h>
#include <array>

namespace DeviceClock {
enum class Mode : uint8_t { Auto, Winter, Summer, Count };
enum class Source { Unsynced, Wifi, Gps };
constexpr size_t ServerCount = 4;
using Server = std::array<char, 254>;
using Servers = std::array<Server, ServerCount>;

struct Reading {
    char time[6];
    char date[11];
    char zone[5];
    Source source;
    uint8_t second;
};

void setMode(Mode mode);
void begin();
const Servers& servers();
bool validServer(const char* host);
bool setServers(const Servers& next);
const char* modeLabel(Mode mode);
const char* sourceLabel(Source source);
void update(bool wifiConnected, time_t gpsUtc);
Reading reading();
void printStatus();
}
