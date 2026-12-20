#pragma once

#include "power_status.h"

class BatteryCalibration {
public:
    static constexpr int DefaultMah = 1310;
    static constexpr int Window = 5;
    enum Phase : uint8_t { Discharge, Recharge, WaitForFull };
    // Stored atomically under a versioned NVS key. Partial legs stay in RAM.
    struct Record {
        uint16_t referenceMah = DefaultMah;
        uint16_t samples[Window] = {};
        uint8_t count = 0;
        Phase phase = Discharge;

        // cycles-v1 ends here. Its raw gauge observations stay diagnostic only.
        uint16_t dischargeCount = 0;
        uint16_t discharges[Window] = {};

        int lastFullMah() const { return count ? samples[count - 1] : -1; }
    };

    explicit BatteryCalibration(const Record& saved) : record_(saved) {}
    static bool valid(const Record& saved);
    const Record& record() const { return record_; }
    bool settled() const { return settled_; }
    // Returns true only when the persistent record has changed.
    bool update(const PowerStatus& sample, int64_t nowUs);

    bool learnDischarge(int mah);

private:
    Record record_;
    double progressMah_ = 0;
    int64_t lastUs_ = -1;
    int previousMa_ = 0;
    ChargeState previousState_ = ChargeState::Unknown;
    int64_t completeSinceUs_ = -1;
    bool settled_ = false;
};
