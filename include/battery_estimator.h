#pragma once

#include "power_status.h"

class BatteryEstimator {
public:
    void update(PowerStatus& sample, int64_t nowUs, bool settledFull = false);

private:
    int64_t lastUs_ = -1;
    double chargeMah_ = 0;
    double voltageMv_ = 0;
    int previousMa_ = 0;
    bool missed_ = false;
    bool anchored_ = false;
    bool started_ = false;
    CycleResult issue_ = CycleResult::NoFull;
};
