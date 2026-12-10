#pragma once

#include <atomic>
#include <stddef.h>

namespace Wiki {
constexpr size_t TitleBytes = 160;
constexpr size_t TextBytes = 1601;
constexpr unsigned MaxLinks = 6;
constexpr size_t QueryBytes = 72;
constexpr char Host[] = "cs.wikipedia.org";
constexpr char EnglishHost[] = "en.wikipedia.org";
enum class Language { Czech, English };

struct Article {
    char title[TitleBytes]{};
    char text[TextBytes]{};
    char links[MaxLinks][TitleBytes]{};
    unsigned linkCount = 0;
};

struct SearchResults {
    char titles[MaxLinks][TitleBytes]{};
    unsigned count = 0;
};

// Fetch one plain-text article excerpt. A null result means success.
const char* fetch(const char* title, const std::atomic<bool>& cancelled, Article& article,
                  Language language = Language::Czech);
const char* search(const char* query, const std::atomic<bool>& cancelled, SearchResults& results);
}
