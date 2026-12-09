#pragma once

#include <stddef.h>

namespace Reader {
char nextCharacter(const char*& text);
void displayText(const char* source, char* output, size_t capacity);

class Pages {
public:
    static constexpr unsigned Columns = 35;
    static constexpr unsigned Rows = 16;
    using Lines = char[Rows][Columns + 1];

    void reset(const char* text, unsigned limit = 0);
    bool goTo(unsigned page);
    unsigned page() const { return page_; }
    unsigned count() const { return (lines_ + Rows - 1) / Rows; }
    unsigned read(Lines& output) const;

private:
    const char* text_ = "";
    const char* start_ = "";
    unsigned lines_ = 0;
    unsigned page_ = 0;
    bool truncated_ = false;
};
}
