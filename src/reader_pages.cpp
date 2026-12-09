#include "reader_pages.h"

#include <string.h>

#include "contacts.h"

namespace {
unsigned advance(const char*& cursor)
{
    unsigned width = 0;
    while (width < Reader::Pages::Columns && cursor[width] && cursor[width] != '\n') ++width;
    if (width == Reader::Pages::Columns && cursor[width] && cursor[width] != '\n' && cursor[width] != ' ') {
        unsigned split = width;
        while (split && cursor[split] != ' ') --split;
        if (split) width = split;
    }
    cursor += width;
    while (*cursor == ' ') ++cursor;
    if (*cursor == '\n') ++cursor;
    return width;
}
}

namespace Reader {
char nextCharacter(const char*& text)
{
    if (*text == '\n' || *text == '\r' || *text == '\t') {
        return *text++;
    }
    const auto glyph = Contacts::nextGlyph(text);
    while ((static_cast<unsigned char>(*text) & 0xC0) == 0x80) ++text;
    return glyph.letter ? glyph.letter : '?';
}

void displayText(const char* source, char* output, size_t capacity)
{
    size_t count = 0;
    while (*source && count + 1 < capacity) {
        const char ch = nextCharacter(source);
        if (ch != '\r') output[count++] = ch == '\t' ? ' ' : ch;
    }
    output[count] = '\0';
}

void Pages::reset(const char* text, unsigned limit)
{
    text_ = start_ = text;
    lines_ = page_ = 0;
    while (*text && (!limit || lines_ < limit)) {
        advance(text);
        ++lines_;
    }
    truncated_ = *text != '\0';
}

bool Pages::goTo(unsigned page)
{
    if (page >= count()) return false;
    if (page < page_) {
        start_ = text_;
        page_ = 0;
    }
    while (page_ < page) {
        for (unsigned row = 0; row < Rows; ++row) advance(start_);
        ++page_;
    }
    return true;
}

unsigned Pages::read(Lines& output) const
{
    const char* cursor = start_;
    unsigned row = 0;
    for (unsigned line = page_ * Rows; line < lines_ && row < Rows; ++line, ++row) {
        const char* begin = cursor;
        const unsigned width = advance(cursor);
        if (truncated_ && line + 1 == lines_) {
            memcpy(output[row], "...", 4);
        } else {
            memcpy(output[row], begin, width);
            output[row][width] = '\0';
        }
    }
    return row;
}
}
