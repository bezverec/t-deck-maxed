#include "battery_history.h"

#include <Arduino.h>
#include <algorithm>
#include <string.h>
#include "battery_csv.h"
#include "card_recordings.h"

namespace BatteryHistory {
namespace {
int64_t nextUs = 0;
Page current;
Graph chart;
unsigned savedThisBoot = 0;
long savedEnd = 0;
const char* writeError = nullptr;
const char* readError = nullptr;

const char* source(ChargeState state)
{
    switch (state) {
    case ChargeState::Battery: return "Battery";
    case ChargeState::External: return "External";
    case ChargeState::Charging: return "Charging";
    case ChargeState::Complete: return "Charged";
    default: return "Unknown";
    }
}

const char* save(int64_t nowUs, time_t utc, const PowerStatus& power)
{
    if (!CardRecordings::mounted()) return nullptr;
    char values[6][12] = {};
    const auto value = [&](unsigned index, int number, bool known) {
        if (known) snprintf(values[index], sizeof(values[index]), "%d", number);
    };
    value(0, power.voltageMv, power.voltageMv >= 0);
    value(1, power.averageCurrentMa, power.currentKnown);
    value(2, power.remainingMah, power.remainingMah >= 0);
    value(3, power.batteryPercent, power.batteryPercent >= 0);
    value(4, power.gaugePercent, power.gaugePercent >= 0);
    value(5, power.fullReferenceMah, power.fullReferenceMah > 0);
    char row[RowSize];
    const int n = snprintf(row, sizeof(row), "%lld,%lld,%s,%s,%s,%s,%s,%s,%s",
                           static_cast<long long>(utc), static_cast<long long>(nowUs / 1000000),
                           source(power.charge), values[0], values[1], values[2], values[3], values[4], values[5]);
    if (n <= 0 || n >= static_cast<int>(sizeof(row))) return "Invalid battery sample";
    Csv log;
    if (const char* error = log.openLog(true)) return error;
    if (log.latest() != savedEnd) savedThisBoot = 0;
    if (!log.append(row)) return "SD write failed";
    savedEnd = log.latest();
    ++savedThisBoot;
    Serial.printf("Battery log | Saved | %s\n", row);
    return nullptr;
}

bool number(const char* field, uint32_t& result)
{
    if (!field || !*field) return false;
    result = 0;
    for (; *field; ++field) {
        const unsigned digit = *field - '0';
        if (digit > 9 || result > (UINT32_MAX - digit) / 10) return false;
        result = result * 10 + digit;
    }
    return true;
}

bool parseValue(const char* field, int& value)
{
    if (!field) return false;
    const bool negative = chart.metric == Metric::Current && *field == '-';
    uint32_t magnitude;
    if (!number(field + (negative ? 1 : 0), magnitude) || magnitude > UINT16_MAX) return false;
    value = negative ? -int(magnitude) : int(magnitude);
    switch (chart.metric) {
    case Metric::Percent: return value <= 100;
    case Metric::Voltage: return value >= 2500 && value <= 4600;
    case Metric::Current: return value >= INT16_MIN && value <= INT16_MAX;
    case Metric::Remaining: return value < UINT16_MAX;
    default: return false;
    }
}

bool parsePoint(char* row, time_t utc, uint32_t uptime, bool thisBoot, Point& point, uint32_t& bootSeconds)
{
    uint32_t timestamp;
    if (!number(strsep(&row, ","), timestamp) || !number(strsep(&row, ","), bootSeconds)) return false;
    const char* state = strsep(&row, ",");
    const char* voltage = strsep(&row, ",");
    const char* currentMa = strsep(&row, ",");
    const char* remaining = strsep(&row, ",");
    const char* percent = strsep(&row, ",");
    const char* fields[] = {percent, voltage, currentMa, remaining};
    int value;
    if (!state || !parseValue(fields[unsigned(chart.metric)], value)) return false;
    int64_t age;
    if (utc > 0 && timestamp) age = static_cast<int64_t>(utc) - timestamp;
    else if (thisBoot) age = static_cast<int64_t>(uptime) - bootSeconds;
    else return false;
    if (age < 0 || age > chart.hours * 3600) return false;
    point = {static_cast<uint32_t>(age), value, !strcmp(state, "Battery"), false};
    return true;
}

bool readGraph(const Csv& log, time_t utc, uint32_t uptime)
{
    long end = log.latest();
    const unsigned sessionRows = end == savedEnd ? savedThisBoot : 0;
    Page batch;
    unsigned scanned = 0;
    uint32_t previousUptime = 0;
    bool continuous = false;
    while (end >= log.oldest() && scanned < Graph::Capacity) {
        if (!log.readRows(Direction::Older, end, batch) || batch.begin >= end) return false;
        end = batch.begin;
        for (unsigned i = 0; i < batch.count && scanned < Graph::Capacity; ++i, ++scanned) {
            Point point;
            uint32_t bootSeconds;
            if (!parsePoint(batch.rows[i], utc, uptime, scanned < sessionRows, point, bootSeconds)) {
                continuous = false;
                continue;
            }
            if (continuous) {
                const Point& newer = chart.points[chart.count - 1];
                const int gap = int(point.ageSeconds) - int(newer.ageSeconds);
                // A restart, a missing sample or a clock correction breaks the trace.
                const int64_t elapsed = static_cast<int64_t>(previousUptime) - bootSeconds;
                point.joinNewer = gap > 0 && gap <= 450 && elapsed > 0 &&
                                  elapsed >= gap - 30 && elapsed <= gap + 30;
            }
            if (!chart.count) chart.low = chart.high = point.value;
            chart.points[chart.count++] = point;
            chart.low = std::min(chart.low, point.value);
            chart.high = std::max(chart.high, point.value);
            previousUptime = bootSeconds;
            continuous = true;
        }
    }
    chart.truncated = end >= log.oldest() && chart.count == Graph::Capacity;
    return true;
}

void setScale()
{
    if (chart.metric == Metric::Percent) {
        chart.axisMin = 0;
        chart.step = 25;
        return;
    }
    // Choose integral ticks on a 1/2/5 scale, rounding down even for negative current.
    for (int base = 1; ; base *= 10) {
        for (int factor : {1, 2, 5}) {
            const int step = base * factor;
            int bottom = (chart.low < 0 ? chart.low - step + 1 : chart.low) / step * step;
            const int spare = bottom + 4 * step - chart.high;
            if (spare < 0) continue;
            bottom -= (spare / (2 * step)) * step;
            if (chart.metric != Metric::Current) bottom = std::max(0, bottom);
            chart.axisMin = bottom;
            chart.step = step;
            return;
        }
    }
}
}

const Graph& graph() { return chart; }

const char* unit(Metric metric)
{
    switch (metric) {
    case Metric::Percent: return "%";
    case Metric::Voltage: return "mV";
    case Metric::Current: return "mA";
    case Metric::Remaining: return "mAh";
    default: return "";
    }
}

void loadGraph(unsigned hours, time_t utc, uint32_t uptime, Metric metric)
{
    chart.count = 0;
    chart.low = chart.high = 0;
    chart.metric = metric < Metric::Count ? metric : Metric::Percent;
    chart.hours = hours;
    chart.bootOnly = utc <= 0;
    chart.truncated = false;
    chart.error = nullptr;
    if (!CardRecordings::mounted()) {
        chart.error = "No microSD";
        return;
    }
    Csv log;
    chart.error = log.openLog(false);
    if (!chart.error && !log.latest()) chart.error = "No battery samples";
    if (!chart.error && !readGraph(log, utc, uptime)) chart.error = "SD read failed";
    if (chart.error) chart.count = 0;
    if (chart.count) setScale();
}

void reportGraph()
{
    const char* suffix = unit(chart.metric);
    Serial.printf("Battery graph | %uh | %u samples | %s | %s | %s\n", chart.hours, chart.count,
                  chart.bootOnly ? "Uptime" : "UTC", chart.error ? chart.error : "OK", suffix);
    if (chart.count) {
        unsigned battery = 0, lines = 0;
        for (unsigned i = 0; i < chart.count; ++i) {
            battery += chart.points[i].battery;
            lines += chart.points[i].joinNewer;
        }
        Serial.printf("Battery graph | Latest %d%s | Low %d%s | High %d%s | On battery %u | Segments %u | Age %u s\n",
                      chart.points[0].value, suffix, chart.low, suffix, chart.high, suffix, battery, lines,
                      unsigned(chart.points[0].ageSeconds));
    }
}

int64_t deadline() { return nextUs; }
const Page& page() { return current; }

void sample(int64_t nowUs, time_t utc, const PowerStatus& power, bool finalReading)
{
    if (!finalReading) {
        if (nowUs < nextUs) return;
        if (!nextUs) nextUs = nowUs;
        // Keep the cadence through light sleep and clock changes. Never invent missed samples.
        nextUs += ((nowUs - nextUs) / IntervalUs + 1) * IntervalUs;
    }
    writeError = save(nowUs, utc, power);
    if (writeError) Serial.printf("Battery log | %s\n", writeError);
}

void load(Direction direction)
{
    if ((direction == Direction::Older && !current.older) ||
        (direction == Direction::Newer && !current.newer)) return;
    const long anchor = direction == Direction::Older ? current.begin : current.end;
    current = {};
    readError = nullptr;
    if (!CardRecordings::mounted()) return;
    Csv log;
    readError = log.openLog(false);
    if (!readError && !log.readRows(direction, anchor, current)) {
        current = {};
        readError = "SD read failed";
    }
}

const char* status()
{
    if (!CardRecordings::mounted()) return "No microSD";
    if (readError) return readError;
    if (writeError) return writeError;
    return current.count ? "battery.csv" : "Waiting for sample";
}

void report()
{
    Serial.printf("Battery log | %s | Rows %u | Older %u | Newer %u\n", status(), current.count,
                  unsigned(current.older), unsigned(current.newer));
    for (unsigned i = 0; i < current.count; ++i)
        Serial.printf("Battery log | Row %u | %s\n", i + 1, current.rows[i]);
}
}
