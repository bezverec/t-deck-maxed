#include "device_clock.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_sntp.h>
#include <esp_timer.h>
#include <lwip/apps/sntp.h>
#include <lwip/tcpip.h>
#include <atomic>
#include <stdlib.h>
#include <sys/time.h>

namespace {
using DeviceClock::Mode;
using DeviceClock::Source;
using DeviceClock::Server;
using DeviceClock::Servers;

constexpr int64_t NtpPriorityUs = 2LL * 60 * 60 * 1000000;
constexpr uint32_t NtpIntervalMs = 60UL * 60 * 1000;
constexpr int64_t NtpAttemptUs = 22LL * 1000000;
constexpr int64_t NtpRetryUs = 60LL * 1000000;
constexpr int64_t GpsResyncUs = 15LL * 60 * 1000000;
constexpr char ClockNamespace[] = "tdeck-clock";
constexpr char ServersKey[] = "ntp-v1";
Servers configuredServers{{{{"ntp.nic.cz"}}, {{"time.cloudflare.com"}}, {{"pool.ntp.org"}}, {{}}}};
Server requestedServer{};
Server activeServer{};
Mode mode = Mode::Auto;
Source source = Source::Unsynced;
int serverIndex = -1;
bool serversChanged = false;
std::atomic<bool> ntpConfigPending{false};
std::atomic<bool> ntpUpdated{false};
int64_t nextNtpAttempt = 0;
int64_t lastNtpSync = 0;
int64_t gpsSyncAt = 0;

bool setUtc(time_t utc)
{
    timeval value{};
    value.tv_sec = utc;
    return settimeofday(&value, nullptr) == 0;
}

bool validDate(const DeviceClock::LocalTime& value)
{
    if (value.year < 1 || value.month < 1 || value.month > 12 || value.day < 1 ||
        value.hour < 0 || value.hour > 23 || value.minute < 0 || value.minute > 59) {
        return false;
    }
    constexpr int monthLengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = value.year % 4 == 0 && (value.year % 100 != 0 || value.year % 400 == 0);
    return value.day <= monthLengths[value.month - 1] + (value.month == 2 && leap);
}

bool resolveLocal(const DeviceClock::LocalTime& value, int daylight, time_t& utc)
{
    tm local{};
    local.tm_year = value.year - 1900;
    local.tm_mon = value.month - 1;
    local.tm_mday = value.day;
    local.tm_hour = value.hour;
    local.tm_min = value.minute;
    local.tm_isdst = daylight;
    utc = mktime(&local);
    tm roundTrip{};
    return utc != static_cast<time_t>(-1) && localtime_r(&utc, &roundTrip) &&
           roundTrip.tm_year == value.year - 1900 && roundTrip.tm_mon == value.month - 1 &&
           roundTrip.tm_mday == value.day && roundTrip.tm_hour == value.hour &&
           roundTrip.tm_min == value.minute && roundTrip.tm_sec == 0 &&
           (daylight < 0 || (roundTrip.tm_isdst > 0) == (daylight > 0));
}

void onNtpSync(timeval*)
{
    ntpUpdated.store(true);
}

void configureNtp(void*)
{
    sntp_stop();
    activeServer = requestedServer;
    if (activeServer[0]) {
        sntp_set_time_sync_notification_cb(onNtpSync);
        sntp_set_sync_interval(NtpIntervalMs);
        sntp_setoperatingmode(SNTP_OPMODE_POLL);
        sntp_setservername(0, activeServer.data());
        sntp_init();
    }
    ntpConfigPending.store(false);
}

bool requestNtp(const Server& host)
{
    // Both the SNTP configuration and its active hostname belong to the TCP/IP task.
    if (ntpConfigPending.load()) {
        return false;
    }
    requestedServer = host;
    ntpConfigPending.store(true);
    if (tcpip_callback(configureNtp, nullptr) != ERR_OK) {
        ntpConfigPending.store(false);
        return false;
    }
    return true;
}

bool validServers(const Servers& list)
{
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& address = list[i];
        if (address.back() != '\0' ||
            ((!i || address[0]) && !DeviceClock::validServer(address.data()))) {
            return false;
        }
    }
    return true;
}
}

namespace DeviceClock {
void begin()
{
    Preferences storage;
    Servers saved{};
    if (storage.begin(ClockNamespace) && storage.isKey(ServersKey) &&
        storage.getBytes(ServersKey, &saved, sizeof(saved)) == sizeof(saved) && validServers(saved)) {
        configuredServers = saved;
    }
}

const Servers& servers()
{
    return configuredServers;
}

bool validServer(const char* host)
{
    const size_t length = strlen(host);
    if (length == 0 || length >= Server{}.size()) {
        return false;
    }
    size_t label = 0;
    for (size_t i = 0; i < length; ++i) {
        const char ch = host[i];
        if (ch == '.') {
            if (label == 0 || host[i - 1] == '-') {
                return false;
            }
            label = 0;
        } else if (++label > 63 ||
                   !((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     (ch >= '0' && ch <= '9') || (ch == '-' && label > 1))) {
            return false;
        }
    }
    return host[length - 1] != '-';
}

bool setServers(const Servers& next)
{
    if (next == configuredServers) {
        return true;
    }
    if (!validServers(next)) {
        return false;
    }
    Preferences storage;
    if (!storage.begin(ClockNamespace) ||
        storage.putBytes(ServersKey, &next, sizeof(next)) != sizeof(next)) {
        return false;
    }
    configuredServers = next;
    serversChanged = true;
    Serial.println("NTP servers saved.");
    return true;
}

void setMode(Mode next)
{
    mode = next;
    const char* rule = "CET-1CEST,M3.5.0/2,M10.5.0/3";
    if (mode == Mode::Winter) {
        rule = "CET-1";
    } else if (mode == Mode::Summer) {
        rule = "CEST-2";
    }
    setenv("TZ", rule, 1);
    tzset();
}

const char* modeLabel(Mode selection)
{
    switch (selection) {
    case Mode::Auto: return "Auto (CZ)";
    case Mode::Winter: return "Winter (CET)";
    case Mode::Summer: return "Summer (CEST)";
    case Mode::Count: break;
    }
    return "";
}

Mode currentMode()
{
    return mode;
}

const char* sourceLabel(Source selection)
{
    switch (selection) {
    case Source::Unsynced: return "Waiting for sync";
    case Source::Wifi: return "Wi-Fi (NTP)";
    case Source::Gps: return "GPS";
    case Source::Manual: return "Manual";
    case Source::Cellular: return "Cellular";
    }
    return "";
}

time_t utcNow()
{
    return source == Source::Unsynced ? 0 : time(nullptr);
}

SetResult localToUtc(const LocalTime& local, ClockChoice choice, time_t& utc)
{
    if (!validDate(local)) return SetResult::Invalid;

    // Validate both offsets against the entered wall time to catch DST gaps and repeats.
    time_t standardUtc = 0;
    time_t daylightUtc = 0;
    const bool standard = resolveLocal(local, mode == Mode::Auto ? 0 : -1, standardUtc);
    const bool daylight = mode == Mode::Auto && resolveLocal(local, 1, daylightUtc);
    if (!standard && !daylight) return SetResult::Nonexistent;
    if (standard && daylight && standardUtc != daylightUtc && choice == ClockChoice::Unspecified) {
        return SetResult::Ambiguous;
    }
    utc = daylight && (!standard || choice == ClockChoice::Daylight) ? daylightUtc : standardUtc;
    return SetResult::Ok;
}

SetResult setLocalTime(const LocalTime& local, ClockChoice choice)
{
    time_t utc = 0;
    const auto result = localToUtc(local, choice, utc);
    if (result != SetResult::Ok) return result;
    ntpUpdated.exchange(false);
    if (!setUtc(utc)) return SetResult::Failed;
    source = Source::Manual;
    return SetResult::Ok;
}

bool needsCellularTime()
{
    return source == Source::Unsynced;
}

bool setCellularUtc(time_t utc)
{
    if (utc <= 0 || (source != Source::Unsynced && source != Source::Cellular) || ntpUpdated.load() || !setUtc(utc)) return false;
    source = Source::Cellular;
    return true;
}

void update(bool wifiConnected, time_t gpsUtc)
{
    const int64_t now = esp_timer_get_time();
    if (ntpUpdated.exchange(false)) {
        source = Source::Wifi;
        lastNtpSync = now;
        nextNtpAttempt = now + static_cast<int64_t>(NtpIntervalMs) * 1000 + NtpAttemptUs;
    }

    if (!wifiConnected) {
        if (serverIndex >= 0 && requestNtp(Server{})) {
            serverIndex = -1;
        }
    } else if (serverIndex < 0 || serversChanged || now >= nextNtpAttempt) {
        int next = 0;
        if (serverIndex >= 0 && !serversChanged) {
            for (size_t i = serverIndex + 1; i < configuredServers.size(); ++i) {
                if (configuredServers[i][0]) {
                    next = i;
                    break;
                }
            }
        }
        if (next == serverIndex && !serversChanged) {
            nextNtpAttempt = now + NtpRetryUs;
        } else if (requestNtp(configuredServers[next])) {
            nextNtpAttempt = now + (next == 0 && serverIndex > 0 ? NtpRetryUs : NtpAttemptUs);
            serverIndex = next;
            serversChanged = false;
            Serial.printf("NTP | trying server %d\n", next + 1);
        }
    }
    const bool freshNtp = source == Source::Wifi && wifiConnected &&
                          now - lastNtpSync < NtpPriorityUs;
    if (!freshNtp && gpsUtc > 0 && (source != Source::Gps || now - gpsSyncAt >= GpsResyncUs) && setUtc(gpsUtc)) {
        source = Source::Gps;
        gpsSyncAt = now;
    }
}

Reading reading()
{
    Reading result{"--:--", "--.--.----", "---", "", source, 0};
    if (source == Source::Unsynced) {
        return result;
    }

    const time_t utc = time(nullptr);
    struct tm local;
    if (localtime_r(&utc, &local)) {
        result.second = local.tm_sec;
        strftime(result.time, sizeof(result.time), "%H:%M", &local);
        strftime(result.date, sizeof(result.date), "%d.%m.%Y", &local);
        strftime(result.weekday, sizeof(result.weekday), "%a", &local);
        strlcpy(result.zone, mode == Mode::Summer || local.tm_isdst > 0 ? "CEST" : "CET",
                sizeof(result.zone));
    }
    return result;
}

void formatWithSeconds(const Reading& clock, char (&text)[9])
{
    if (clock.source == Source::Unsynced) {
        strlcpy(text, "--:--:--", sizeof(text));
        return;
    }
    snprintf(text, sizeof(text), "%.5s:%02u", clock.time, static_cast<unsigned>(clock.second % 60));
}

void printStatus()
{
    const Reading clock = reading();
    Serial.printf("Time | %s %s %s | %s | %s\n", clock.date, clock.time, clock.zone,
                  modeLabel(mode), sourceLabel(clock.source));
    char precise[9];
    formatWithSeconds(clock, precise);
    Serial.printf("Clock | %s %s %s %s | %s\n", clock.weekday, clock.date, precise, clock.zone,
                  sourceLabel(clock.source));
    unsigned count = 0;
    for (const auto& server : configuredServers) {
        count += server[0] != '\0';
    }
    Serial.printf("NTP | %u configured\n", count);
    if (clock.source == Source::Unsynced && serverIndex >= 0) {
        Serial.printf("NTP | waiting for server %d\n", serverIndex + 1);
    }
}
}
