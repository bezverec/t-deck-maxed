#pragma once

#include <time.h>
#include "power_status.h"

namespace BatteryHistory {
constexpr int64_t IntervalUs = 300LL * 1000000;
constexpr unsigned PageSize = 6;
constexpr unsigned RowSize = 96;

struct Page {
    char rows[PageSize][RowSize] = {};
    unsigned count = 0;
    long begin = 0;
    long end = 0;
    bool older = false;
    bool newer = false;
};

enum class Direction { Latest, Older, Newer };
int64_t deadline();
void sample(int64_t nowUs, time_t utc, const PowerStatus& power);
void load(Direction direction = Direction::Latest);
const Page& page();
const char* status();
void report();
}
