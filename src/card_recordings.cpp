#include "card_recordings.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <algorithm>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <functional>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board_pins.h"
#include "recording_wav.h"

namespace {
constexpr char Folder[] = "/sd/recordings";
constexpr uint32_t SdClockHz = 4000000;
using CardRecordings::Result;
bool ready = false;

unsigned fileId(const char* name)
{
    if (strlen(name) != 12 || strncasecmp(name, "REC", 3) != 0 || strcasecmp(name + 8, ".WAV") != 0) {
        return 0;
    }
    unsigned id = 0;
    for (int digit = 3; digit < 8; ++digit) {
        if (name[digit] < '0' || name[digit] > '9') {
            return 0;
        }
        id = id * 10 + (name[digit] - '0');
    }
    return id;
}

bool writeAll(int fd, const uint8_t* data, size_t bytes)
{
    while (bytes) {
        const ssize_t written = write(fd, data, bytes);
        if (written <= 0) {
            return false;
        }
        data += written;
        bytes -= written;
    }
    return true;
}
}

namespace CardRecordings {
bool mount(bool remount)
{
    if (remount) unmount();
    if (!ready) {
        // The SD library inherits the already-configured shared SPI bus.
        ready = SD.begin(Board::SdCs, SPI, SdClockHz, MountPath, 4, false);
    }
    return ready;
}

void unmount()
{
    if (ready) {
        SD.end();
        ready = false;
    }
}

bool mounted()
{
    return ready;
}

void printStatus()
{
    if (ready) {
        Serial.printf("microSD | Mounted | %llu MiB\n", SD.cardSize() / (1024ULL * 1024));
    } else {
        Serial.println("microSD | Card unavailable");
    }
}

void fileName(unsigned id, Name& name)
{
    snprintf(name, sizeof(name), "REC%05u.WAV", id);
}

Result list(Page& page, unsigned anchor, bool newer)
{
    page = {};
    if (!ready) {
        return Result::Unavailable;
    }
    DIR* dir = opendir(Folder);
    if (!dir) {
        return errno == ENOENT ? Result::Ok : Result::IoError;
    }
    unsigned minimum = AfterLast;
    unsigned maximum = 0;
    int error = 0;
    for (;;) {
        errno = 0;
        const dirent* entry = readdir(dir);
        if (!entry) {
            error = errno;
            break;
        }
        const unsigned id = entry->d_type == DT_DIR ? 0 : fileId(entry->d_name);
        if (!id) {
            continue;
        }
        minimum = std::min(minimum, id);
        maximum = std::max(maximum, id);
        if (newer ? id <= anchor : id >= anchor) {
            continue;
        }
        if (page.count < PageSize) {
            page.ids[page.count++] = id;
        } else {
            auto worst = newer ? std::max_element(page.ids, page.ids + page.count) :
                                 std::min_element(page.ids, page.ids + page.count);
            if (newer ? id < *worst : id > *worst) {
                *worst = id;
            }
        }
    }
    closedir(dir);
    if (error) {
        page = {};
        return Result::IoError;
    }
    if (page.count) {
        std::sort(page.ids, page.ids + page.count, std::greater<unsigned>());
        page.newer = maximum > page.ids[0];
        page.older = minimum < page.ids[page.count - 1];
    }
    return Result::Ok;
}

Result save(const int16_t* samples, size_t count, unsigned& id)
{
    id = 0;
    if (!ready) {
        return Result::Unavailable;
    }
    if (mkdir(Folder, 0777) != 0 && errno != EEXIST) {
        return Result::IoError;
    }
    Page latest;
    if (list(latest) != Result::Ok) {
        return Result::IoError;
    }
    unsigned candidate = latest.count ? latest.ids[0] : 0;
    for (unsigned tried = 0; tried < AfterLast - 1; ++tried) {
        candidate = candidate % (AfterLast - 1) + 1;
        char path[40];
        char temp[40];
        snprintf(path, sizeof(path), "%s/REC%05u.WAV", Folder, candidate);
        snprintf(temp, sizeof(temp), "%s/REC%05u.TMP", Folder, candidate);
        struct stat info;
        if (stat(path, &info) == 0) {
            continue;
        }
        if (errno != ENOENT) {
            return Result::IoError;
        }
        const int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0 && errno == EEXIST) {
            continue;
        }
        if (fd < 0) {
            return Result::IoError;
        }

        // Keep incomplete writes out of the recording list, including after a reset.
        uint8_t header[RecordingWav::HeaderSize];
        RecordingWav::makeHeader(header, count);
        const bool synced = writeAll(fd, header, sizeof(header)) &&
                            writeAll(fd, reinterpret_cast<const uint8_t*>(samples), count * sizeof(int16_t)) &&
                            fsync(fd) == 0;
        const bool closed = close(fd) == 0;
        if (!synced || !closed || rename(temp, path) != 0) {
            unlink(temp);
            return Result::IoError;
        }
        id = candidate;
        return Result::Ok;
    }
    return Result::NamesExhausted;
}

Result load(unsigned id, int16_t* samples, size_t capacity, size_t& count)
{
    count = 0;
    if (!ready) {
        return Result::Unavailable;
    }
    char path[40];
    snprintf(path, sizeof(path), "%s/REC%05u.WAV", Folder, id);
    FILE* file = fopen(path, "rb");
    if (!file) {
        return Result::IoError;
    }
    const bool valid = RecordingWav::read(file, samples, capacity, count);
    const bool readError = ferror(file);
    fclose(file);
    return valid ? Result::Ok : readError ? Result::IoError : Result::InvalidWav;
}
}
