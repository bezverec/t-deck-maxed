#pragma once

#include <atomic>
#include <stddef.h>

namespace Wiki {
constexpr size_t TitleBytes = 160;
constexpr size_t TextBytes = 1601;
constexpr unsigned MaxLinks = 6;
constexpr char Host[] = "cs.wikipedia.org";

struct Article {
    char title[TitleBytes]{};
    char text[TextBytes]{};
    char links[MaxLinks][TitleBytes]{};
    unsigned linkCount = 0;
};

// Fetch one plain-text article excerpt. A null result means success.
const char* fetch(const char* title, const std::atomic<bool>& cancelled, Article& article);
void displayText(const char* source, char* output, size_t capacity);
}
