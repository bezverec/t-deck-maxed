#include "organizer_store.h"

#include <LittleFS.h>
#include <Arduino.h>
#include <esp_partition.h>
#include <esp_crc.h>
#include <cerrno>
#include <cstring>
#include <algorithm>
#include <stdio.h>

namespace OrganizerStore {
namespace {
constexpr char Partition[] = "organizer";
constexpr char MountPoint[] = "/littlefs";
constexpr char Temporary[] = "/organizer.tmp";
constexpr char TemporaryFile[] = "/littlefs/organizer.tmp";
bool mounted = false;

bool blankPartition()
{
    const auto* partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS,
                                                     Partition);
    if (!partition) return false;
    uint8_t bytes[512];
    for (size_t offset = 0; offset < partition->size; offset += sizeof(bytes)) {
        const size_t count = std::min(sizeof(bytes), partition->size - offset);
        if (esp_partition_read(partition, offset, bytes, count) != ESP_OK ||
            std::any_of(bytes, bytes + count, [](uint8_t byte) { return byte != 0xff; })) return false;
    }
    return true;
}
}

void begin()
{
    mounted = LittleFS.begin(false, MountPoint, 4, Partition);
    // Initialize erased flash only, including after an upgrade from the older partition table.
    if (!mounted && blankPartition() && LittleFS.format()) {
        mounted = LittleFS.begin(false, MountPoint, 4, Partition);
    }
    Serial.printf("Organizer storage | Internal flash: %s\n", mounted ? "ready" : "unavailable");
}

bool ready() { return mounted; }

size_t read(const char* path, void* data, size_t capacity)
{
    if (!mounted) return 0;
    File file = LittleFS.open(path, FILE_READ);
    const size_t bytes = file ? file.size() : 0;
    if (!bytes || bytes > capacity) return 0;
    return file.read(static_cast<uint8_t*>(data), bytes) == bytes ? bytes : 0;
}

bool write(const char* path, const void* data, size_t size)
{
    if (!mounted) return false;
    FILE* file = fopen(TemporaryFile, "wb");
    if (!file) return false;
    const size_t written = fwrite(data, 1, size, file);
    const int closeResult = fclose(file);
    return written == size && closeResult == 0 && LittleFS.rename(Temporary, path);
}

bool remove(const char* path)
{
    return mounted && LittleFS.remove(path);
}

// Versioned paths, fixed-size payload and trailing CRC. Compare in chunks so
// verifying the complete peer book does not require a second copy on the stack.
static Load checkRecord(const char* path, void* dest, const void* expected, size_t size)
{
    if (!mounted) return Load::Error;
    char name[64];
    if (snprintf(name, sizeof(name), "%s%s", MountPoint, path) >= int(sizeof(name))) return Load::Error;
    FILE* file = fopen(name, "rb");
    if (!file) return errno == ENOENT ? Load::Missing : Load::Error;
    uint32_t crc = 0, stored = 0;
    size_t pos = 0;
    uint8_t bytes[128];
    while (pos < size) {
        const size_t n = std::min(size - pos, sizeof(bytes));
        if (fread(bytes, 1, n, file) != n ||
            (expected && memcmp(bytes, static_cast<const uint8_t*>(expected) + pos, n))) break;
        if (dest) memcpy(static_cast<uint8_t*>(dest) + pos, bytes, n);
        crc = esp_crc32_le(crc, bytes, n);
        pos += n;
    }
    const bool valid = pos == size && fread(&stored, sizeof(stored), 1, file) == 1 &&
                       stored == crc && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return valid ? Load::Valid : Load::Error;
}

Load readRecord(const char* path, void* data, size_t size)
{
    return checkRecord(path, data, nullptr, size);
}

bool writeRecord(const char* path, const void* data, size_t size)
{
    if (!mounted) return false;
    FILE* file = fopen(TemporaryFile, "wb");
    if (!file) return false;
    const uint32_t crc = esp_crc32_le(0, static_cast<const uint8_t*>(data), size);
    const bool written = fwrite(data, 1, size, file) == size && fwrite(&crc, sizeof(crc), 1, file) == 1;
    const int closed = fclose(file);
    if (!written || closed || checkRecord(Temporary, nullptr, data, size) != Load::Valid ||
        !LittleFS.rename(Temporary, path)) {
        LittleFS.remove(Temporary);
        return false;
    }
    return checkRecord(path, nullptr, data, size) == Load::Valid;
}
}
