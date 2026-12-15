#pragma once

#include "power_status.h"

// Volatile state for the default gauge profile with a learned full reference.
class BatteryEstimator {
public:
    void update(PowerStatus& sample, int64_t nowUs, bool settledFull = false);

private:
    int64_t lastUs_ = -1;
    int referenceMah_ = 0;
    double chargeMah_ = 0;
    double voltageMv_ = 0;
    int previousMa_ = 0;
    bool previousKnown_ = false;
    bool reachedFull_ = false;
};
