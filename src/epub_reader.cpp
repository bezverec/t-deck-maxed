#include "epub_reader.h"

#include <Arduino.h>

#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr Ui::Rect Back{12, 267, 66, 30};
constexpr Ui::Rect Previous{87, 267, 66, 30};
constexpr Ui::Rect Next{162, 267, 66, 30};
}

Epub::Result EpubReader::open(const char* path)
{
    close();
    auto result = book_.open(path);
    if (result == Epub::Result::Ok) result = seekChapter(0, 1);
    if (result != Epub::Result::Ok) close();
    return result;
}

void EpubReader::close()
{
    pages_.reset("");
    book_.close();
    chapter_ = 0;
    notice_ = "";
}

Epub::Result EpubReader::seekChapter(int index, int direction)
{
    for (; index >= 0 && static_cast<unsigned>(index) < book_.chapters(); index += direction) {
        const auto result = book_.loadChapter(index);
        if (result == Epub::Result::NoText) continue;
        if (result != Epub::Result::Ok) return result;
        chapter_ = index;
        pages_.reset(book_.text());
        if (direction < 0) pages_.goTo(pages_.count() - 1);
        return Epub::Result::Ok;
    }
    return Epub::Result::NoText;
}

void EpubReader::turn(int direction)
{
    notice_ = "";
    const int next = static_cast<int>(pages_.page()) + direction;
    if (next >= 0 && pages_.goTo(next)) return;
    const int target = chapter_ + direction;
    if (target < 0 || static_cast<unsigned>(target) >= book_.chapters()) return;
    const auto result = seekChapter(target, direction);
    if (result == Epub::Result::NoText) {
        notice_ = direction < 0 ? "Beginning of book." : "End of book.";
    } else {
        notice_ = Epub::message(result);
    }
}

void EpubReader::handleKey(char key)
{
    if (key == 'q') turn(-1);
    if (key == 'p' || key == Keypad::Enter) turn(1);
}

bool EpubReader::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return true;
    if (Previous.contains(x, y)) turn(-1);
    if (Next.contains(x, y)) turn(1);
    return false;
}

void EpubReader::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 49);
    const char* title = book_.title();
    const size_t length = strlen(title);
    const size_t shown = length > Reader::Pages::Columns ? Reader::Pages::Columns - 3 : length;
    for (size_t i = 0; i < shown; ++i) display.write(title[i] == '\n' ? ' ' : title[i]);
    if (shown != length) display.print("...");

    Reader::Pages::Lines lines;
    const unsigned count = pages_.read(lines);
    for (unsigned i = 0; i < count; ++i) {
        display.setCursor(12, 74 + static_cast<int>(i) * 10);
        display.print(lines[i]);
    }
    char position[36];
    snprintf(position, sizeof(position), "Chapter %d/%u   Page %u/%u", chapter_ + 1, book_.chapters(),
             pages_.page() + 1, pages_.count());
    display.setCursor(12, 236);
    display.print(position);
    display.setCursor(12, 251);
    display.print(notice_);
    Ui::button(display, Back, "Back");
    if (chapter_ || pages_.page()) Ui::button(display, Previous, "Prev");
    if (static_cast<unsigned>(chapter_ + 1) < book_.chapters() || pages_.page() + 1 < pages_.count()) {
        Ui::button(display, Next, "Next");
    }
    display.setCursor(12, 305);
    display.print("Q/P Pages  Enter Next  Del Back");
}

void EpubReader::printStatus() const
{
    Serial.printf("EPUB | Chapter: %d/%u | Page: %u/%u\n", chapter_ + 1, book_.chapters(),
                  pages_.page() + 1, pages_.count());
}
