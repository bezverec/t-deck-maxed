#include "battery_csv.h"

#include <algorithm>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace BatteryHistory {
namespace {
constexpr char Header[] = "utc_s,uptime_s,power,voltage_mV,current_mA,remaining_mAh,percent,gauge_percent,reference_mAh,sequence\n";
constexpr char OldHeader[] = "utc_s,uptime_s,power,voltage_mV,current_mA,remaining_mAh,percent,gauge_percent,reference_mAh\n";
constexpr char Temporary[] = "/sd/battery-v2.tmp";
constexpr long Start = sizeof(Header) - 1;
constexpr long Width = 80;
static_assert(Width < RowSize, "CSV record must fit a page row");

bool matches(int fd, const char* header)
{
    char data[Start];
    const long length = strlen(header);
    return lseek(fd, 0, SEEK_SET) == 0 && read(fd, data, length) == length && !memcmp(data, header, length);
}

long offset(long sequence)
{
    return Start + (sequence - 1) % MaxSamples * Width;
}

bool validRow(const char* row)
{
    const size_t n = strlen(row);
    return n && n + 12 <= Width && std::count(row, row + n, ',') == 8 &&
           strspn(row, "0123456789,-ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") == n;
}

bool writeRecord(int fd, long sequence, const char* row)
{
    // Pad the numeric sequence field so each update replaces exactly one CSV line.
    char record[Width + 1];
    const int digits = Width - strlen(row) - 2;
    return snprintf(record, sizeof(record), "%s,%*ld\n", row, digits, sequence) == Width &&
           lseek(fd, offset(sequence), SEEK_SET) == offset(sequence) && write(fd, record, Width) == Width;
}

long readRecord(int fd, long sequence, char* row)
{
    const auto pos = offset(sequence);
    if (lseek(fd, pos, SEEK_SET) != pos || read(fd, row, Width) != Width || row[Width - 1] != '\n') return 0;
    row[Width - 1] = 0;
    char* field = strrchr(row, ',');
    if (!field) return 0;
    *field++ = 0;
    char* end;
    const long id = strtol(field, &end, 10);
    return !*end && id > 0 && id < LONG_MAX && offset(id) == pos ? id : 0;
}

bool exists(const char* path)
{
    struct stat info{};
    return stat(path, &info) == 0 || errno != ENOENT;
}

// Keep the original file untouched in the backup. A restart during conversion can
// rebuild the working file from that backup before any new readings are appended.
const char* initialize()
{
    const bool migrate = exists(BackupPath);
    FILE* old = nullptr;
    if (migrate) {
        old = fopen(BackupPath, "rb");
        char header[sizeof(OldHeader)];
        if (!old || !fgets(header, sizeof(header), old) || strcmp(header, OldHeader)) {
            if (old) fclose(old);
            return "Check battery-v1.csv";
        }
    }
    int fd = open(Temporary, O_RDWR | O_CREAT | O_EXCL, 0644);
    if (fd < 0 && errno == EEXIST) {
        fd = open(Temporary, O_RDWR);
        if (fd >= 0) {
            const bool ours = matches(fd, Header);
            close(fd);
            fd = ours ? open(Temporary, O_RDWR | O_TRUNC) : -1;
        }
    }
    bool ok = fd >= 0 && write(fd, Header, Start) == Start;
    long rows = 0;
    if (old) {
        char row[RowSize];
        while (ok && fgets(row, sizeof(row), old)) {
            if (!strchr(row, '\n') && !feof(old)) {
                ok = false;
                break;
            }
            row[strcspn(row, "\r\n")] = 0;
            if (validRow(row)) ok = writeRecord(fd, ++rows, row);
        }
        if (ferror(old)) ok = false;
        fclose(old);
    }
    if (fd >= 0) {
        if (fsync(fd)) ok = false;
        if (close(fd)) ok = false;
    }
    if (!ok || rename(Temporary, Path) != 0) return "SD log setup failed";
    return nullptr;
}
}

Csv::~Csv()
{
    if (fd_ >= 0) close(fd_);
}

const char* Csv::openLog(bool writable)
{
    const int flags = writable ? O_RDWR : O_RDONLY;
    fd_ = open(Path, flags);
    if (fd_ < 0 && errno != ENOENT) return "SD open failed";
    if (fd_ >= 0 && !matches(fd_, Header)) {
        if (!writable || !matches(fd_, OldHeader)) return "Check battery.csv header";
        close(fd_);
        fd_ = -1;
        if (exists(BackupPath) || rename(Path, BackupPath) != 0) return "Check battery-v1.csv";
    }
    if (fd_ < 0) {
        if (!writable) return nullptr;
        if (const char* error = initialize()) return error;
        fd_ = open(Path, flags);
        if (fd_ < 0) return "SD open failed";
    }
    const long end = lseek(fd_, 0, SEEK_END);
    if (end < Start || end > Start + long(MaxSamples) * Width) return "Invalid battery log";
    // An interrupted short append is replaced on the next write.
    const long count = (end - Start) / Width;
    if (!count) return nullptr;
    char row[RowSize];
    last_ = readRecord(fd_, count, row);
    if (last_ < count) return "Invalid last sample";
    if (count < long(MaxSamples)) return last_ == count ? nullptr : "Short battery log";

    // The final physical slot is the most recent multiple of MaxSamples.
    // Find the end of the newer prefix in at most 14 probes, even after reboot.
    long lo = 0, hi = count;
    while (lo + 1 < hi) {
        const long mid = (lo + hi) / 2;
        const long id = readRecord(fd_, mid, row);
        if (!id) return "Invalid sample index";
        if (id > last_) lo = mid;
        else hi = mid;
    }
    if (last_ > LONG_MAX - lo - long(PageSize) - 1) return "Sample counter full";
    last_ += lo;
    return nullptr;
}

bool Csv::append(const char* row)
{
    if (!validRow(row) || !writeRecord(fd_, last_ + 1, row) || fsync(fd_)) return false;
    ++last_;
    return true;
}

bool Csv::readRows(Direction direction, long anchor, Page& result) const
{
    const long first = oldest() - 1;
    long end = last_;
    if (direction == Direction::Older) end = std::max(first, std::min(last_, anchor));
    if (direction == Direction::Newer) end = std::min(last_, std::max(first, anchor) + long(PageSize));
    result.begin = std::max(first, end - long(PageSize));
    result.end = end;
    result.count = end - result.begin;
    result.older = result.begin > first;
    result.newer = end < last_;
    for (unsigned i = 0; i < result.count; ++i) {
        char* row = result.rows[i];
        if (readRecord(fd_, end - i, row) != end - i) return false;
        if (!validRow(row)) row[0] = 0;
    }
    return true;
}
}
