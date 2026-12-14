#include "contacts.h"

#include <Arduino.h>
#include <Preferences.h>
#include <ctype.h>
#include <string.h>

namespace Contacts {
namespace {
constexpr char Namespace[] = "tdeck-contacts";
constexpr char BookKey[] = "book-v1";

struct Book {
    uint8_t count;
    Entry entries[Capacity];
};

Book book{};
bool available = false;

struct AccentLetter {
    char base;
    uint16_t lower;
    uint16_t upper;
    Accent mark;
};
constexpr AccentLetter Czech[] = {
    {'a', 0x00e1, 0x00c1, Accent::Acute}, {'c', 0x010d, 0x010c, Accent::Caron},
    {'d', 0x010f, 0x010e, Accent::Caron}, {'e', 0x00e9, 0x00c9, Accent::Acute},
    {'e', 0x011b, 0x011a, Accent::Caron}, {'i', 0x00ed, 0x00cd, Accent::Acute},
    {'n', 0x0148, 0x0147, Accent::Caron}, {'o', 0x00f3, 0x00d3, Accent::Acute},
    {'r', 0x0159, 0x0158, Accent::Caron}, {'s', 0x0161, 0x0160, Accent::Caron},
    {'t', 0x0165, 0x0164, Accent::Caron}, {'u', 0x00fa, 0x00da, Accent::Acute},
    {'u', 0x016f, 0x016e, Accent::Ring}, {'y', 0x00fd, 0x00dd, Accent::Acute},
    {'z', 0x017e, 0x017d, Accent::Caron},
};

size_t bookSize(size_t contacts)
{
    return offsetof(Book, entries) + contacts * sizeof(Entry);
}

bool persist()
{
    Preferences prefs;
    const size_t bytes = bookSize(book.count);
    return prefs.begin(Namespace, false) && prefs.putBytes(BookKey, &book, bytes) == bytes;
}

uint16_t readLetter(const char*& text)
{
    const uint8_t first = *text++;
    if (first < 0x80) {
        return first;
    }
    const uint8_t second = *text;
    if (first >= 0xc2 && first <= 0xdf && (second & 0xc0) == 0x80) {
        ++text;
        return ((first & 0x1f) << 6) | (second & 0x3f);
    }
    return 0;
}

Glyph glyph(uint16_t letter)
{
    if (letter >= ' ' && letter <= '~') {
        return {static_cast<char>(letter), Accent::None};
    }
    for (const auto& accented : Czech) {
        if (letter == accented.lower) {
            return {accented.base, accented.mark};
        }
        if (letter == accented.upper) {
            return {static_cast<char>(toupper(accented.base)), accented.mark};
        }
    }
    return {};
}

void foldName(const char* name, char (&output)[NameBytes])
{
    size_t i = 0;
    while (*name && i + 1 < sizeof(output)) {
        const char base = glyph(readLetter(name)).letter;
        output[i++] = base ? tolower(base) : '?';
    }
    output[i] = '\0';
}

void trim(char* text)
{
    const char* first = text;
    while (*first == ' ') {
        ++first;
    }
    size_t length = strlen(first);
    while (length && first[length - 1] == ' ') {
        --length;
    }
    memmove(text, first, length);
    text[length] = '\0';
}

bool phoneDigits(const char* text, char (&digits)[PhoneBytes])
{
    size_t length = 0;
    bool plus = false;
    while (*text == ' ') {
        ++text;
    }
    if (*text == '+') {
        plus = true;
        ++text;
    }
    for (; *text; ++text) {
        const char ch = *text;
        if (ch >= '0' && ch <= '9') {
            if (length + 1 >= sizeof(digits)) {
                return false;
            }
            digits[length++] = ch;
        } else if (ch != ' ' && ch != '-' && ch != '(' && ch != ')' && ch != '.') {
            return false;
        }
    }
    digits[length] = '\0';
    if (!plus && length > 2 && digits[0] == '0' && digits[1] == '0') {
        memmove(digits, digits + 2, length - 1);
    }
    return length != 0;
}

bool czechLocalNumber(const char* normalized, const char* international)
{
    return strlen(normalized) == 9 && strncmp(international, "420", 3) == 0 &&
           strcmp(normalized, international + 3) == 0;
}

bool sameNumber(const char* first, const char* second)
{
    return strcmp(first, second) == 0 || czechLocalNumber(first, second) || czechLocalNumber(second, first);
}

Result validate(const Entry& entry)
{
    if (!entry.name[0]) {
        return Result::NameRequired;
    }
    if (strnlen(entry.name, sizeof(entry.name)) == sizeof(entry.name)) {
        return Result::InvalidName;
    }
    for (const char* text = entry.name; *text;) {
        if (!glyph(readLetter(text)).letter) {
            return Result::InvalidName;
        }
    }
    char digits[PhoneBytes];
    if (strnlen(entry.phone, sizeof(entry.phone)) == sizeof(entry.phone) || !phoneDigits(entry.phone, digits)) {
        return Result::InvalidNumber;
    }
    return Result::Saved;
}
}

void begin()
{
    Preferences prefs;
    available = prefs.begin(Namespace, false);
    if (available && prefs.isKey(BookKey)) {
        const size_t bytes = prefs.getBytesLength(BookKey);
        available = bytes >= bookSize(0) && bytes <= sizeof(Book) &&
                    prefs.getBytes(BookKey, &book, bytes) == bytes &&
                    book.count <= Capacity && bookSize(book.count) == bytes;
        for (size_t i = 0; available && i < book.count; ++i) {
            available = validate(book.entries[i]) == Result::Saved;
        }
    }
    if (!available) {
        book.count = 0;
    }
    Serial.printf("Contacts | Loaded %u | Storage %s\n", book.count, available ? "ready" : "unavailable");
}

bool ready()
{
    return available;
}

size_t count()
{
    return book.count;
}

const Entry& at(size_t index)
{
    return book.entries[index];
}

Result save(size_t index, Entry entry)
{
    if (!available || index > book.count) {
        return Result::StorageError;
    }
    if (!memchr(entry.name, '\0', sizeof(entry.name))) {
        return Result::InvalidName;
    }
    if (!memchr(entry.phone, '\0', sizeof(entry.phone))) {
        return Result::InvalidNumber;
    }
    trim(entry.name);
    trim(entry.phone);
    const Result result = validate(entry);
    if (result != Result::Saved) {
        return result;
    }
    const uint8_t originalCount = book.count;
    const bool adding = index == originalCount;
    if (adding && originalCount == Capacity) {
        return Result::Full;
    }
    const Entry original = book.entries[index];
    book.entries[index] = entry;
    book.count += adding;
    if (persist()) {
        return Result::Saved;
    }
    book.entries[index] = original;
    book.count = originalCount;
    return Result::StorageError;
}

bool remove(size_t index)
{
    if (!available || index >= book.count) {
        return false;
    }
    const Entry removed = book.entries[index];
    const size_t tail = (--book.count - index) * sizeof(Entry);
    memmove(book.entries + index, book.entries + index + 1, tail);
    if (persist()) {
        book.entries[book.count] = {};
        return true;
    }
    memmove(book.entries + index + 1, book.entries + index, tail);
    book.entries[index] = removed;
    ++book.count;
    return false;
}

const Entry* findByNumber(const char* number, bool* shared)
{
    if (shared) *shared = false;
    char wanted[PhoneBytes];
    char stored[PhoneBytes];
    if (!phoneDigits(number, wanted)) {
        return nullptr;
    }
    const Entry* match = nullptr;
    for (size_t i = 0; i < book.count; ++i) {
        const Entry& entry = book.entries[i];
        if (phoneDigits(entry.phone, stored) && sameNumber(wanted, stored)) {
            if (match) {
                if (shared) *shared = true;
                return nullptr; // A shared number cannot identify one contact.
            }
            match = &entry;
        }
    }
    return match;
}

bool matches(const Entry& entry, const char* query)
{
    char name[NameBytes];
    char terms[NameBytes];
    foldName(entry.name, name);
    foldName(query, terms);
    if (strstr(name, terms)) {
        return true;
    }
    char number[PhoneBytes];
    char digits[PhoneBytes];
    return phoneDigits(query, digits) && phoneDigits(entry.phone, number) &&
           (strstr(number, digits) || sameNumber(digits, number));
}

int compareNames(const char* first, const char* second)
{
    char a[NameBytes];
    char b[NameBytes];
    foldName(first, a);
    foldName(second, b);
    return strcmp(a, b);
}

Glyph nextGlyph(const char*& text)
{
    return glyph(readLetter(text));
}

void eraseLast(char* text)
{
    size_t end = strlen(text);
    if (end) {
        do {
            --end;
        } while (end && (static_cast<uint8_t>(text[end]) & 0xc0) == 0x80);
        text[end] = '\0';
    }
}

bool accentLast(char* text, size_t capacity)
{
    char* last = text + strlen(text);
    if (last == text) {
        return false;
    }
    do {
        --last;
    } while (last > text && (static_cast<uint8_t>(*last) & 0xc0) == 0x80);
    const char* start = last;
    const uint16_t current = readLetter(start);
    const char base = glyph(current).letter;
    const bool upper = base >= 'A' && base <= 'Z';
    bool next = current == static_cast<uint16_t>(base);
    for (const auto& variant : Czech) {
        if (variant.base != tolower(base)) {
            continue;
        }
        const uint16_t code = upper ? variant.upper : variant.lower;
        if (next && static_cast<size_t>(last - text) + 2 < capacity) {
            last[0] = 0xc0 | (code >> 6);
            last[1] = 0x80 | (code & 0x3f);
            last[2] = '\0';
            return true;
        }
        next = current == code;
    }
    if (base && current != static_cast<uint16_t>(base)) {
        last[0] = base;
        last[1] = '\0';
        return true;
    }
    return false;
}
}
