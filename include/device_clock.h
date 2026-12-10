#pragma once

#include <stdint.h>
#include <time.h>
#include <array>

namespace DeviceClock {
enum class Mode : uint8_t { Auto, Winter, Summer, Count };
enum class Source { Unsynced, Wifi, Gps, Manual, Cellular };
enum class ClockChoice { Unspecified, Standard, Daylight };
enum class SetResult { Ok, Invalid, Nonexistent, Ambiguous, Failed };

struct LocalTime {
    int year;
    int month;
    int day;
    int hour;
    int minute;
};
constexpr size_t ServerCount = 4;
using Server = std::array<char, 254>;
using Servers = std::array<Server, ServerCount>;

struct Reading {
    char time[6];
    char date[11];
    char weekday[4];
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
Mode currentMode();
const char* sourceLabel(Source source);
time_t utcNow();
SetResult localToUtc(const LocalTime& local, ClockChoice choice, time_t& utc);
SetResult setLocalTime(const LocalTime& local, ClockChoice choice);
bool needsCellularTime();
bool setCellularUtc(time_t utc);
void update(bool wifiConnected, time_t gpsUtc);
Reading reading();
void formatWithSeconds(const Reading& clock, char (&text)[9]);
void printStatus();
}
