#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Contacts {
constexpr size_t Capacity = 48;
constexpr size_t NameBytes = 65;
constexpr size_t PhoneBytes = 30;

struct Entry {
    char name[NameBytes];
    char phone[PhoneBytes];
};

enum class Result { Saved, NameRequired, InvalidName, InvalidNumber, Full, StorageError };
enum class Accent { None, Acute, Caron, Ring };
struct Glyph {
    char letter;
    Accent accent;
};

void begin();
bool ready();
size_t count();
const Entry& at(size_t index);
Result save(size_t index, Entry entry);
bool remove(size_t index);

const Entry* findByNumber(const char* number, bool* shared = nullptr);
bool matches(const Entry& entry, const char* query);
int compareNames(const char* first, const char* second);

Glyph nextGlyph(const char*& text);
bool accentLast(char* text, size_t capacity);
void eraseLast(char* text);
}
