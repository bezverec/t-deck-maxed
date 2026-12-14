#pragma once

#include "battery_history.h"

namespace BatteryHistory {
// Logical sample numbers start at 1 and keep increasing when the CSV wraps.
class Csv {
public:
    Csv() = default;
    Csv(const Csv&) = delete;
    Csv& operator=(const Csv&) = delete;
    ~Csv();
    const char* openLog(bool writable);
    long latest() const { return last_; }
    long oldest() const { return last_ > long(MaxSamples) ? last_ - MaxSamples + 1 : 1; }
    bool append(const char* row);
    bool readRows(Direction direction, long anchor, Page& result) const;

private:
    int fd_ = -1;
    long last_ = 0;
};
}
