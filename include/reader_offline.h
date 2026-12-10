#pragma once

#include "reader_web.h"

namespace ReaderOffline {
constexpr unsigned Slots = 16;
using Title = decltype(ReaderWeb::Page::title);
using Text = decltype(ReaderWeb::Page::text);

enum class Kind { Web, Gemini };
enum class Result { Ok, NoCard, Error, Full };

struct Entry {
    Title title;
    unsigned slot;
};

struct List {
    Entry entries[Slots];
    unsigned count = 0;
};

Result list(Kind kind, List& pages, bool remount = false);
Result save(Kind kind, const char* title, const char* text);
Result load(Kind kind, unsigned slot, Title& title, Text& text);
Result erase(Kind kind, unsigned slot);
}
