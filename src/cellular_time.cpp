#include "cellular_time.h"

#include <stdint.h>
#include <ctype.h>
#include <limits>
#include <string.h>

namespace {
int number(const char* value)
{
    if (value[0] < '0' || value[0] > '9' || value[1] < '0' || value[1] > '9') return -1;
    return (value[0] - '0') * 10 + value[1] - '0';
}

bool leapYear(int year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

int monthLength(int year, int month)
{
    constexpr int Lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return Lengths[month - 1] + (month == 2 && leapYear(year));
}

int64_t secondsSinceEpoch(int year, int month, int day, int hour, int minute, int second)
{
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > monthLength(year, month) ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return -1;
    int days = day - 1;
    for (int previous = 1970; previous < year; ++previous) days += 365 + leapYear(previous);
    for (int previous = 1; previous < month; ++previous) days += monthLength(year, previous);
    return static_cast<int64_t>(days) * 86400 + hour * 3600 + minute * 60 + second;
}

int64_t parseDateTime(const char* date)
{
    if (strlen(date) < 17 || date[2] != '/' || date[5] != '/' || date[8] != ',' ||
        date[11] != ':' || date[14] != ':') return -1;
    const int year = number(date);
    return year < 0 ? -1 : secondsSinceEpoch((year >= 70 ? 1900 : 2000) + year, number(date + 3), number(date + 6),
                                             number(date + 9), number(date + 12), number(date + 15));
}

time_t toTime(int64_t value)
{
    return value > 0 && value <= std::numeric_limits<time_t>::max() ? static_cast<time_t>(value) : 0;
}

const char* skipSpace(const char* value)
{
    while (isspace(static_cast<unsigned char>(*value))) ++value;
    return value;
}

int64_t buildDateFloor()
{
    constexpr char Date[] = __DATE__;
    constexpr char Months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int month = 1;
    while (month <= 12 && memcmp(Date, Months + 3 * (month - 1), 3) != 0) ++month;
    const int day = Date[4] == ' ' ? Date[5] - '0' : number(Date + 4);
    const int year = number(Date + 7) * 100 + number(Date + 9);
    // Allow a build made around midnight in a different time zone.
    return secondsSinceEpoch(year, month, day, 0, 0, 0) - 86400;
}
}

namespace CellularTime {
time_t parseNetworkReport(const char* line)
{
    if (strncmp(line, "+CTZV:", 6) != 0) return 0;
    const char* comma = strchr(line + 6, ',');
    if (!comma) return 0; // Some networks announce only the UTC offset.
    const char* date = skipSpace(comma + 1);
    const bool quoted = *date == '"';
    if (quoted) ++date;
    const int64_t utc = parseDateTime(date);
    if (utc < 0) return 0;
    const char* end = date + 17;
    if (quoted && *end++ != '"') return 0;
    end = skipSpace(end);
    if (*end && *end != ',') return 0;
    return toTime(utc); // The NITZ report contains UTC, regardless of its separate offset field.
}

time_t parseModemClock(const char* response)
{
    const char* date = skipSpace(response);
    if (strlen(date) != 22 || date[0] != '"' || date[21] != '"' || (date[18] != '+' && date[18] != '-')) return 0;
    const int64_t local = parseDateTime(date + 1);
    const int offsetQuarters = number(date + 19);
    if (local < 0 || offsetQuarters < 0 || offsetQuarters > 96) return 0;
    return toTime(local - (date[18] == '+' ? offsetQuarters : -offsetQuarters) * 900);
}

bool plausible(time_t utc)
{
    static const int64_t floor = buildDateFloor();
    return utc > 0 && static_cast<int64_t>(utc) >= floor;
}
}
