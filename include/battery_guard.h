#pragma once

#include "power_status.h"

// Firmware power saving only. The charger and cell protection are independent.
class BatteryGuard {
public:
    static constexpr int LowMv = 3400;
    static constexpr int UrgentMv = 3200;
    static constexpr int64_t LowUs = 15000000;
    static constexpr int64_t UrgentUs = 1000000;

    static bool low(const PowerStatus& sample)
    {
        return sample.charge == ChargeState::Battery && sample.voltageMv >= 2500 &&
               sample.voltageMv <= LowMv && (!sample.currentKnown || sample.averageCurrentMa <= 0);
    }

    void observe(const PowerStatus& sample, int64_t nowUs)
    {
        // Never bridge sleep, stalled I/O or a missing measurement with a timer.
        if (!low(sample) || nowUs < lastUs_ || nowUs - lastUs_ > 7500000) {
            sinceUs_ = urgentSinceUs_ = -1;
        }
        lastUs_ = nowUs;
        if (!low(sample)) return;
        if (sinceUs_ < 0) sinceUs_ = nowUs;
        if (sample.voltageMv > UrgentMv) urgentSinceUs_ = -1;
        else if (urgentSinceUs_ < 0) urgentSinceUs_ = nowUs;
    }

    bool pending() const { return sinceUs_ >= 0; }
    bool due() const
    {
        return (pending() && lastUs_ - sinceUs_ >= LowUs) ||
               (urgentSinceUs_ >= 0 && lastUs_ - urgentSinceUs_ >= UrgentUs);
    }

private:
    int64_t lastUs_ = -1;
    int64_t sinceUs_ = -1;
    int64_t urgentSinceUs_ = -1;
};
