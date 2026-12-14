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
bool readRows(int fd, Direction direction, long anchor)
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
    current.begin = current.end = anchor;
    long pos = forward ? 0 : length;
    while (current.count < PageSize && (forward ? pos < length : pos > 0)) {
        long first = pos, last = pos;
        if (forward) {
            while (last < length && buffer[last] != '\n') ++last;
            if (last < length) ++last;
            pos = last;
            current.end = start + last;
        } else {
            --first;
            while (first > 0 && buffer[first - 1] != '\n') --first;
            pos = first;
            current.begin = start + first;
        }
        if (last > first && buffer[last - 1] == '\n') --last;
        if (last - first >= RowSize) return false;
        char* row = current.rows[current.count++];
        const size_t bytes = last - first;
        memcpy(row, buffer + first, bytes);
        row[bytes] = 0;
        if (std::count(row, row + bytes, ',') != 8 ||
            strspn(row, "0123456789,-ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") != bytes)
            row[0] = 0;
    }
    if (forward) std::reverse(current.rows, current.rows + current.count);
    current.older = current.begin > Start;
    current.newer = current.end < size;
    return true;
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
    else if (!readRows(fd, direction, anchor)) {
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
