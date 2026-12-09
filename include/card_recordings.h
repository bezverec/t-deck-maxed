#pragma once

#include <stddef.h>
#include <stdint.h>

namespace CardRecordings {
constexpr char MountPath[] = "/sd";
constexpr unsigned PageSize = 6;
constexpr unsigned AfterLast = 100000;
using Name = char[13];

enum class Result { Ok, Unavailable, IoError, InvalidWav, NamesExhausted };

struct Page {
    unsigned ids[PageSize] = {};
    unsigned count = 0;
    bool newer = false;
    bool older = false;
};

bool mount(bool remount = false);
void unmount();
bool mounted();
void printStatus();
void fileName(unsigned id, Name& name);
Result list(Page& page, unsigned anchor = AfterLast, bool newer = false);
Result save(const int16_t* samples, size_t count, unsigned& id);
Result load(unsigned id, int16_t* samples, size_t capacity, size_t& count);
}
