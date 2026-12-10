#include "organizer_store.h"

#include <LittleFS.h>
#include <Arduino.h>
#include <esp_partition.h>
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
}
