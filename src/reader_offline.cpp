#include "reader_offline.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "card_recordings.h"

namespace ReaderOffline {
namespace {
constexpr char Directory[] = "/sd/offline";
constexpr char Magic[] = "TDREAD1";
using Path = char[32];

struct Header {
    char magic[sizeof(Magic)];
    Title title;
    uint8_t bytes[2];
};

void pathFor(Path& path, Kind kind, unsigned slot, const char* extension = "PAG")
{
    snprintf(path, sizeof(path), "%s/%c%02u.%s", Directory, kind == Kind::Web ? 'W' : 'G', slot, extension);
}

size_t textLength(const Header& header)
{
    return header.bytes[0] | (static_cast<size_t>(header.bytes[1]) << 8);
}

bool readHeader(FILE* file, Header& header)
{
    if (fread(&header, sizeof(header), 1, file) != 1 ||
        memcmp(header.magic, Magic, sizeof(Magic)) != 0 ||
        !header.title[0] || header.title[sizeof(Title) - 1] ||
        !textLength(header) || textLength(header) >= sizeof(Text)) return false;
    struct stat status;
    return fstat(fileno(file), &status) == 0 &&
           status.st_size == static_cast<off_t>(sizeof(header) + textLength(header));
}
}

Result list(Kind kind, List& pages, bool remount)
{
    pages.count = 0;
    if (!CardRecordings::mount(remount)) return Result::NoCard;
    for (unsigned slot = 0; slot < Slots; ++slot) {
        Path path;
        pathFor(path, kind, slot);
        FILE* file = fopen(path, "rb");
        if (!file) {
            if (errno == ENOENT) continue;
            pages.count = 0;
            return Result::Error;
        }
        Header header{};
        const bool valid = readHeader(file, header);
        fclose(file);
        if (!valid) continue;
        auto& entry = pages.entries[pages.count++];
        memcpy(entry.title, header.title, sizeof(entry.title));
        entry.slot = slot;
    }
    return Result::Ok;
}

Result save(Kind kind, const char* title, const char* text)
{
    const size_t length = strnlen(text, sizeof(Text));
    if (!length || length >= sizeof(Text)) return Result::Error;
    if (!CardRecordings::mount()) return Result::NoCard;
    if (mkdir(Directory, 0777) != 0 && errno != EEXIST) return Result::Error;

    Path path;
    unsigned slot = 0;
    for (; slot < Slots; ++slot) {
        pathFor(path, kind, slot);
        struct stat status;
        if (stat(path, &status) == 0) continue;
        if (errno != ENOENT) return Result::Error;
        break;
    }
    if (slot == Slots) return Result::Full;

    Header header{};
    memcpy(header.magic, Magic, sizeof(Magic));
    snprintf(header.title, sizeof(header.title), "%s", *title ? title : "Saved page");
    header.bytes[0] = length & 0xFF;
    header.bytes[1] = length >> 8;
    Path temp;
    pathFor(temp, kind, slot, "TMP");
    // Recover an interrupted write in this slot before trying again.
    if (unlink(temp) != 0 && errno != ENOENT) return Result::Error;
    FILE* file = fopen(temp, "wbx");
    if (!file) return Result::Error;
    const bool written = fwrite(&header, sizeof(header), 1, file) == 1 &&
                         fwrite(text, length, 1, file) == 1 &&
                         fflush(file) == 0 && fsync(fileno(file)) == 0;
    const bool closed = fclose(file) == 0;
    if (written && closed && rename(temp, path) == 0) return Result::Ok;
    unlink(temp);
    return Result::Error;
}

Result load(Kind kind, unsigned slot, Title& title, Text& text)
{
    if (slot >= Slots) return Result::Error;
    if (!CardRecordings::mount()) return Result::NoCard;
    Path path;
    pathFor(path, kind, slot);
    FILE* file = fopen(path, "rb");
    if (!file) return Result::Error;
    Header header{};
    const bool valid = readHeader(file, header) && fread(text, textLength(header), 1, file) == 1;
    fclose(file);
    if (!valid) return Result::Error;
    text[textLength(header)] = '\0';
    memcpy(title, header.title, sizeof(title));
    return Result::Ok;
}

Result erase(Kind kind, unsigned slot)
{
    if (slot >= Slots) return Result::Error;
    if (!CardRecordings::mount()) return Result::NoCard;
    Path path;
    pathFor(path, kind, slot);
    FILE* file = fopen(path, "rb");
    if (!file) return Result::Error;
    Header header{};
    const bool valid = readHeader(file, header);
    fclose(file);
    return valid && unlink(path) == 0 ? Result::Ok : Result::Error;
}
}
