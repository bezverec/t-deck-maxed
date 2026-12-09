#pragma once

#include "epub_archive.h"

namespace Epub {
class Book {
public:
    Result open(const char* path);
    void close();
    Result loadChapter(unsigned index);
    unsigned chapters() const { return chapterCount_; }
    const char* title() const { return title_; }
    const char* text() const { return text_ ? text_.get() : ""; }

private:
    Result readPackage();

    static constexpr unsigned MaxChapters = 512;
    Archive archive_;
    uint32_t chapters_[MaxChapters];
    unsigned chapterCount_ = 0;
    char title_[160];
    std::unique_ptr<char[]> text_;
};

const char* message(Result result);
}
