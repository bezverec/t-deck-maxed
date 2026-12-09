#include "gps_status.h"

#include <Arduino.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "board_io.h"
#include "board_pins.h"

namespace {
constexpr uint32_t DefaultBaud = 38400;
constexpr uint32_t AlternateBaud = 9600;
constexpr uint32_t ReportTimeoutMs = 5000;
uint32_t baud = DefaultBaud;
uint32_t lastReport = 0;
uint32_t lastUtcReport = 0;
time_t gpsUtc = 0;
Gps::Reading current{Gps::State::Starting, 0, 0, 0};
char sentence[128];
size_t length = 0;

int hexDigit(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    return -1;
}

bool validChecksum(const char* body, const char* star)
{
    if (strlen(star + 1) != 2) {
        return false;
    }
    const int high = hexDigit(star[1]);
    const int low = hexDigit(star[2]);
    if (high < 0 || low < 0) {
        return false;
    }
    uint8_t checksum = 0;
    for (const char* byte = body; byte != star; ++byte) {
        checksum ^= static_cast<uint8_t>(*byte);
    }
    return checksum == (high * 16 + low);
}

bool decimalCoordinate(const char* field, const char* hemisphere, char positive,
                       char negative, int maxDegrees, int32_t& result)
{
    if ((hemisphere[0] != positive && hemisphere[0] != negative) || hemisphere[1] != '\0') {
        return false;
    }
    const int digitsBeforePoint = maxDegrees == 90 ? 4 : 5;
    for (int i = 0; i < digitsBeforePoint; ++i) {
        if (field[i] < '0' || field[i] > '9') {
            return false;
        }
    }
    const char* fraction = field + digitsBeforePoint;
    if (*fraction == '.') {
        ++fraction;
        while (*fraction >= '0' && *fraction <= '9') {
            ++fraction;
        }
    }
    if (*fraction != '\0') {
        return false;
    }
    const double degreesMinutes = strtod(field, nullptr);
    const int degrees = static_cast<int>(degreesMinutes) / 100;
    const double minutes = degreesMinutes - degrees * 100;
    const double decimal = degrees + minutes / 60;
    if (minutes >= 60 || decimal > maxDegrees) {
        return false;
    }
    result = lround(decimal * 100000) * (hemisphere[0] == negative ? -1 : 1);
    return true;
}

bool splitFields(char* field, char** fields, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        char* comma = strchr(field, ',');
        if (!comma) {
            return false;
        }
        *comma = '\0';
        fields[i] = field;
        field = comma + 1;
    }
    return true;
}

// GGA contains fix quality, satellites used, and position from one navigation epoch.
bool parseGga(char* data, Gps::Reading& reading)
{
    char* fields[7];
    if (!splitFields(data, fields, sizeof(fields) / sizeof(fields[0]))) {
        return false;
    }
    const char quality = fields[5][0];
    if (quality < '0' || quality > '8' || fields[5][1] != '\0') {
        return false;
    }
    const char* count = fields[6];
    const size_t countLength = strlen(count);
    if (countLength == 0 || countLength > 2 || strspn(count, "0123456789") != countLength) {
        return false;
    }
    reading = {Gps::State::Acquiring, static_cast<uint8_t>(atoi(count)), 0, 0};
    if (quality >= '1' && quality <= '5') {
        if (!decimalCoordinate(fields[1], fields[2], 'N', 'S', 90, reading.latitudeE5) ||
            !decimalCoordinate(fields[3], fields[4], 'E', 'W', 180, reading.longitudeE5)) {
            return false;
        }
        reading.state = Gps::State::Fixed;
    }
    return true;
}

bool leapYear(int year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

int digitPair(const char* digits)
{
    return (digits[0] - '0') * 10 + digits[1] - '0';
}

time_t parseRmcUtc(char* data)
{
    char* fields[9];
    if (!splitFields(data, fields, sizeof(fields) / sizeof(fields[0])) ||
        strcmp(fields[1], "A") != 0 || strlen(fields[8]) != 6 ||
        strspn(fields[8], "0123456789") != 6 || strspn(fields[0], "0123456789") != 6) {
        return 0;
    }
    const char* fraction = fields[0] + 6;
    if (*fraction && (*fraction != '.' || fraction[1] == '\0' ||
                     fraction[1 + strspn(fraction + 1, "0123456789")] != '\0')) {
        return 0;
    }

    const int day = digitPair(fields[8]);
    const int month = digitPair(fields[8] + 2);
    const int year = 2000 + digitPair(fields[8] + 4);
    const int hour = digitPair(fields[0]);
    const int minute = digitPair(fields[0] + 2);
    const int second = digitPair(fields[0] + 4);
    if (year < 2024 || month < 1 || month > 12 || day < 1 ||
        hour > 23 || minute > 59 || second > 59) {
        return 0;
    }

    const int monthDays[] = {31, leapYear(year) ? 29 : 28, 31, 30, 31, 30,
                             31, 31, 30, 31, 30, 31};
    if (day > monthDays[month - 1]) {
        return 0;
    }

    int days = day - 1;
    for (int previous = 1970; previous < year; ++previous) {
        days += leapYear(previous) ? 366 : 365;
    }
    for (int previous = 0; previous < month - 1; ++previous) {
        days += monthDays[previous];
    }
    const int64_t seconds = ((days * 24LL + hour) * 60 + minute) * 60 + second;
    const time_t utc = static_cast<time_t>(seconds);
    return utc == seconds ? utc : 0;
}

void processReport(char* body)
{
    if (strlen(body) < 6) {
        return;
    }
    const bool gga = strncmp(body + 2, "GGA,", 4) == 0;
    const bool rmc = strncmp(body + 2, "RMC,", 4) == 0;
    if (!gga && !rmc) {
        return;
    }
    char* star = strchr(body, '*');
    if (!star || !validChecksum(body, star)) {
        return;
    }
    *star = '\0';
    if (gga) {
        Gps::Reading candidate;
        if (parseGga(body + 6, candidate)) {
            current = candidate;
            lastReport = millis();
        }
    } else {
        gpsUtc = parseRmcUtc(body + 6);
        lastUtcReport = millis();
    }
}

void receive(char byte)
{
    if (byte == '$') {
        sentence[0] = byte;
        length = 1;
    } else if (length && byte == '\n') {
        sentence[length] = '\0';
        processReport(sentence + 1);
        length = 0;
    } else if (length && byte != '\r') {
        if (length < sizeof(sentence) - 1 && byte >= ' ' && byte <= '~') {
            sentence[length++] = byte;
        } else {
            length = 0;
        }
    }
}
}

namespace {
bool powerOn()
{
    if (!BoardIO::setExpanderOutput(Board::GpsPower, true)) {
        current.state = Gps::State::PowerFailed;
        return false;
    }
    // Keep incoming reports queued during e-paper refreshes.
    Serial2.end();
    Serial2.setRxBufferSize(4096);
    Serial2.begin(baud, SERIAL_8N1, Board::GpsRx, Board::GpsTx);
    current = {Gps::State::Starting, 0, 0, 0};
    lastReport = millis();
    return true;
}

bool powerOff(Gps::State state)
{
    if (current.state == state) {
        return true;
    }
    if (!BoardIO::setExpanderOutput(Board::GpsPower, false)) {
        current = {Gps::State::PowerFailed, 0, 0, 0};
        gpsUtc = 0;
        return false;
    }
    Serial2.end();
    pinMode(Board::GpsRx, INPUT);
    pinMode(Board::GpsTx, INPUT);
    length = 0;
    gpsUtc = 0;
    current = {state, 0, 0, 0};
    return true;
}
}

namespace Gps {
void begin(bool enabled)
{
    if (enabled) {
        powerOn();
    } else {
        powerOff(State::Off);
    }
}

bool setEnabled(bool enabled)
{
    if (!enabled) {
        return powerOff(State::Off);
    }
    if (current.state == State::Off || current.state == State::PowerFailed || current.state == State::Suspended) {
        return powerOn();
    }
    return true;
}

bool suspend()
{
    return current.state != State::Off && powerOff(State::Suspended);
}

void resume()
{
    if (current.state == State::Suspended) {
        powerOn();
    }
}

void update()
{
    if (current.state == State::PowerFailed || current.state == State::Off || current.state == State::Suspended) {
        return;
    }
    for (int pending = Serial2.available(); pending > 0; --pending) {
        const int byte = Serial2.read();
        if (byte >= 0) {
            receive(static_cast<char>(byte));
        }
    }
    if (millis() - lastReport >= ReportTimeoutMs) {
        current = {State::NoData, 0, 0, 0};
        // Check both receiver defaults without changing its configuration.
        baud = baud == DefaultBaud ? AlternateBaud : DefaultBaud;
        Serial2.updateBaudRate(baud);
        length = 0;
        gpsUtc = 0;
        lastReport = millis();
    }
}

Reading reading()
{
    return current;
}

time_t utcNow()
{
    const uint32_t age = millis() - lastUtcReport;
    return gpsUtc > 0 && age < ReportTimeoutMs ? gpsUtc + age / 1000 : 0;
}

const char* label(State state)
{
    switch (state) {
    case State::Starting: return "Waiting for data";
    case State::NoData: return "No GPS data";
    case State::Acquiring: return "Acquiring fix";
    case State::Fixed: return "Fix acquired";
    case State::Off: return "Off";
    case State::Suspended: return "Paused while locked";
    case State::PowerFailed: return "Power control failed";
    }
    return "";
}

void printStatus()
{
    Serial.printf("GPS | %s", label(current.state));
    if (current.state == State::Acquiring || current.state == State::Fixed) {
        Serial.printf(" | Satellites used: %u | UART: %lu baud",
                      static_cast<unsigned>(current.satellites), static_cast<unsigned long>(baud));
    }
    Serial.println();
}
}
