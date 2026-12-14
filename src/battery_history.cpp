#include "battery_history.h"

#include <Arduino.h>
#include <algorithm>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include "card_recordings.h"

namespace BatteryHistory {
namespace {
constexpr char Path[] = "/sd/battery.csv";
constexpr char Header[] = "utc_s,uptime_s,power,voltage_mV,current_mA,remaining_mAh,percent,gauge_percent,reference_mAh\n";
constexpr long Start = sizeof(Header) - 1;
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

bool validHeader(int fd)
{
    char header[Start];
    return lseek(fd, 0, SEEK_SET) == 0 && read(fd, header, Start) == Start &&
           memcmp(header, Header, Start) == 0;
}

const char* appendRow(int fd, const char* row, size_t length)
{
    const long end = lseek(fd, 0, SEEK_END);
    if (end < 0) return "SD seek failed";
    if (!end) {
        if (write(fd, Header, Start) != Start) return "SD header write failed";
    } else {
        if (!validHeader(fd)) return "Check battery.csv header";
        char last;
        if (lseek(fd, end - 1, SEEK_SET) != end - 1 || read(fd, &last, 1) != 1)
            return "SD read failed";
        // Isolate an interrupted write without modifying any previous bytes.
        if (last != '\n' && write(fd, "\n", 1) != 1) return "SD write failed";
    }
    if (write(fd, row, length) != static_cast<ssize_t>(length) || fsync(fd) != 0)
        return "SD write failed";
    // Unsynchronised rows are only comparable within this boot and this file.
    if (end != savedEnd) savedThisBoot = 0;
    savedEnd = lseek(fd, 0, SEEK_CUR);
    ++savedThisBoot;
    return nullptr;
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
    const int n = snprintf(row, sizeof(row), "%lld,%lld,%s,%s,%s,%s,%s,%s,%s\n",
                           static_cast<long long>(utc), static_cast<long long>(nowUs / 1000000),
                           source(power.charge), values[0], values[1], values[2], values[3], values[4], values[5]);
    if (n <= 0 || n >= static_cast<int>(sizeof(row))) return "Invalid battery sample";
    const int fd = open(Path, O_RDWR | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return "SD open failed";
    const char* error = appendRow(fd, row, n);
    if (close(fd) != 0 && !error) error = "SD close failed";
    if (!error) Serial.printf("Battery log | Saved | %s", row);
    return error;
}

// Read only the window next to the requested page, even after months of logging.
bool readRows(int fd, Direction direction, long anchor, Page& result)
{
    const long size = lseek(fd, 0, SEEK_END);
    if (size < Start) return false;
    const bool forward = direction == Direction::Newer;
    if (direction == Direction::Latest || anchor > size) anchor = size;
    char buffer[PageSize * RowSize];
    const long start = forward ? anchor : std::max(Start, anchor - static_cast<long>(sizeof(buffer)));
    const long length = forward ? std::min(size - start, static_cast<long>(sizeof(buffer))) : anchor - start;
    if (start < Start || length < 0 || lseek(fd, start, SEEK_SET) != start ||
        read(fd, buffer, length) != length) return false;
    result.count = 0;
    result.begin = result.end = anchor;
    long pos = forward ? 0 : length;
    while (result.count < PageSize && (forward ? pos < length : pos > 0)) {
        long first = pos, last = pos;
        if (forward) {
            while (last < length && buffer[last] != '\n') ++last;
            if (last < length) ++last;
            pos = last;
            result.end = start + last;
        } else {
            --first;
            while (first > 0 && buffer[first - 1] != '\n') --first;
            pos = first;
            result.begin = start + first;
        }
        if (last > first && buffer[last - 1] == '\n') --last;
        if (last - first >= RowSize) return false;
        char* row = result.rows[result.count++];
        const size_t bytes = last - first;
        memcpy(row, buffer + first, bytes);
        row[bytes] = 0;
        if (std::count(row, row + bytes, ',') != 8 ||
            strspn(row, "0123456789,-ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") != bytes)
            row[0] = 0;
    }
    if (forward) std::reverse(result.rows, result.rows + result.count);
    result.older = result.begin > Start;
    result.newer = result.end < size;
    return true;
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

bool readGraph(int fd, time_t utc, uint32_t uptime)
{
    long end = lseek(fd, 0, SEEK_END);
    if (end < Start) return false;
    const unsigned sessionRows = end == savedEnd ? savedThisBoot : 0;
    Page batch;
    unsigned scanned = 0;
    uint32_t previousUptime = 0;
    bool continuous = false;
    while (end > Start && scanned < Graph::Capacity) {
        if (!readRows(fd, Direction::Older, end, batch) || batch.begin >= end) return false;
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
    chart.truncated = end > Start && chart.count == Graph::Capacity;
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
    const int fd = open(Path, O_RDONLY);
    if (fd < 0) {
        chart.error = errno == ENOENT ? "No battery.csv yet" : "SD read failed";
        return;
    }
    if (!validHeader(fd)) chart.error = "Check battery.csv header";
    else if (!readGraph(fd, utc, uptime)) chart.error = "SD read failed";
    close(fd);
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

void sample(int64_t nowUs, time_t utc, const PowerStatus& power)
{
    if (nowUs < nextUs) return;
    if (!nextUs) nextUs = nowUs;
    // Keep the cadence through light sleep and clock changes. Never invent missed samples.
    nextUs += ((nowUs - nextUs) / IntervalUs + 1) * IntervalUs;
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
    const int fd = open(Path, O_RDONLY);
    if (fd < 0) {
        if (errno != ENOENT) readError = "SD read failed";
        return;
    }
    if (!validHeader(fd)) readError = "Check battery.csv header";
    else if (!readRows(fd, direction, anchor, current)) {
        current = {};
        readError = "SD read failed";
    }
    close(fd);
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
