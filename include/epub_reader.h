#pragma once

#include <Adafruit_GFX.h>

#include "epub_book.h"
#include "reader_pages.h"

class EpubReader {
public:
    Epub::Result open(const char* path);
    void close();
    bool active() const { return pages_.count() != 0; }
    void handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;

private:
    Epub::Result seekChapter(int index, int direction);
    void turn(int direction);

    Epub::Book book_;
    Reader::Pages pages_;
    int chapter_ = 0;
    const char* notice_ = "";
};
