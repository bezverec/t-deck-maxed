#include "gemini_bookmarks.h"

#include <Preferences.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
constexpr char Storage[] = "tdeck-gemini-bm";

void bookmarkKey(unsigned number, char (&key)[16])
{
    snprintf(key, sizeof(key), "page-v1-%u", number);
}
}

namespace Gemini {
void Bookmarks::load()
{
    Preferences storage;
    count_ = 0;
    ready_ = storage.begin(Storage);
    if (!ready_) return;
    for (unsigned number = 0; number < Capacity; ++number) {
        char key[16];
        bookmarkKey(number, key);
        if (!storage.isKey(key)) continue;
        const size_t size = storage.getBytesLength(key);
        // Each record contains the title and URL as consecutive NUL-terminated strings.
        char record[sizeof(Entry)];
        if (!size || size > sizeof(record) || storage.getBytes(key, record, size) != size) continue;
        Entry entry{};
        const size_t titleLength = strnlen(record, size);
        if (!titleLength || titleLength >= sizeof(entry.title) || titleLength + 1 >= size) continue;
        const char* url = record + titleLength + 1;
        const size_t urlBytes = size - titleLength - 1;
        if (strnlen(url, urlBytes) != urlBytes - 1) continue;
        ReaderWeb::Address address;
        if (ReaderWeb::parseGeminiAddress(url, address)) continue;
        memcpy(entry.title, record, titleLength + 1);
        strcpy(entry.url, address.url);
        slots_[count_++] = {entry, number};
    }
    sortByTitle();
}

Bookmarks::Result Bookmarks::add(const char* url, const char* title)
{
    ReaderWeb::Address address;
    if (!ready_ || ReaderWeb::parseGeminiAddress(url, address)) return Result::Error;
    bool occupied[Capacity]{};
    for (unsigned i = 0; i < count_; ++i) {
        if (strcmp(slots_[i].entry.url, address.url) == 0) return Result::AlreadySaved;
        occupied[slots_[i].number] = true;
    }
    if (count_ == Capacity) return Result::Full;

    unsigned number = 0;
    while (occupied[number]) ++number;
    char key[16];
    bookmarkKey(number, key);
    Entry entry{};
    strcpy(entry.url, address.url);
    snprintf(entry.title, sizeof(entry.title), "%s", *title ? title : address.host);
    char record[sizeof(entry)];
    const size_t titleBytes = strlen(entry.title) + 1;
    const size_t urlBytes = strlen(entry.url) + 1;
    memcpy(record, entry.title, titleBytes);
    memcpy(record + titleBytes, entry.url, urlBytes);
    Preferences storage;
    if (!storage.begin(Storage) ||
        storage.putBytes(key, record, titleBytes + urlBytes) != titleBytes + urlBytes) return Result::Error;
    slots_[count_++] = {entry, number};
    sortByTitle();
    return Result::Saved;
}

bool Bookmarks::remove(unsigned index)
{
    if (!ready_ || index >= count_) return false;
    char key[16];
    bookmarkKey(slots_[index].number, key);
    Preferences storage;
    if (!storage.begin(Storage) || !storage.remove(key)) return false;
    std::move(slots_ + index + 1, slots_ + count_, slots_ + index);
    --count_;
    return true;
}

void Bookmarks::sortByTitle()
{
    std::sort(slots_, slots_ + count_, [](const Slot& left, const Slot& right) {
        const int difference = strcmp(left.entry.title, right.entry.title);
        return difference ? difference < 0 : strcmp(left.entry.url, right.entry.url) < 0;
    });
}
}
