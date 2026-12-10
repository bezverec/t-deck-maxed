#pragma once

#include "reader_web.h"

namespace Gemini {
class Bookmarks {
public:
    static constexpr unsigned Capacity = 12;

    struct Entry {
        char title[80];
        char url[ReaderWeb::UrlBytes + 1];
    };

    enum class Result { Saved, AlreadySaved, Full, Error };

    void load();
    bool ready() const { return ready_; }
    unsigned count() const { return count_; }
    const Entry& at(unsigned index) const { return slots_[index].entry; }
    Result add(const char* url, const char* title);
    bool remove(unsigned index);

private:
    struct Slot {
        Entry entry;
        unsigned number;
    };

    void sortByTitle();

    Slot slots_[Capacity]{};
    unsigned count_ = 0;
    bool ready_ = false;
};
}
