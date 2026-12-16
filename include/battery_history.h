#pragma once

#include <time.h>
#include "power_status.h"

namespace BatteryHistory {
constexpr int64_t IntervalUs = 300LL * 1000000;
constexpr unsigned PageSize = 6;
constexpr unsigned RowSize = 96;
constexpr unsigned MaxSamples = 30 * 24 * 12;
constexpr char Path[] = "/sd/battery.csv";
constexpr char BackupPath[] = "/sd/battery-v1.csv";

struct Page {
    char rows[PageSize][RowSize] = {};
    unsigned count = 0;
    long begin = 0;
    long end = 0;
    bool older = false;
    bool newer = false;
};

enum class Metric : uint8_t { Percent, Voltage, Current, Remaining, Count };
const char* unit(Metric metric);

struct Point {
    uint32_t ageSeconds;
    int value;
    bool battery;
    bool joinNewer;
};

struct Graph {
    // A full day needs 289 readings including both endpoints. Allow extra boot samples.
    static constexpr unsigned Capacity = 384;
    Point points[Capacity]; // Most recent first.
    unsigned count;
    unsigned hours;
    Metric metric;
    int low, high;
    int axisMin, step; // Four equal intervals.
    bool bootOnly;
    bool truncated;
    const char* error;
};

void loadGraph(unsigned hours, time_t utc, uint32_t uptime, Metric metric = Metric::Percent);
const Graph& graph();
void reportGraph();

enum class Direction { Latest, Older, Newer };
int64_t deadline();
void sample(int64_t nowUs, time_t utc, const PowerStatus& power, bool finalReading = false);
void load(Direction direction = Direction::Latest);
const Page& page();
const char* status();
void report();
}
