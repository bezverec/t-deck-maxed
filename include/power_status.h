#pragma once

#include <stdint.h>

enum class ChargeState { Unknown, Battery, External, Charging, Complete };
enum class CycleResult : uint8_t { Legacy, Recorded, NoFull, Gap, MissingReading, Reconnected, OutOfRange, Eligible };
const char* cycleLabel(CycleResult result);

struct PowerStatus {
    int voltageMv = -1;
    int batteryPercent = -1;
    int gaugePercent = -1;
    int remainingMah = -1;
    int estimatedMah = -1;
    bool fromFull = false;
    int dischargeMah = -1;
    int dischargeSamples = 0;
    int lastDischargeMah = -1;
    uint32_t dischargeTotal = 0;
    CycleResult lastResult = CycleResult::Legacy;
    CycleResult cycleIssue = CycleResult::NoFull;
    bool calibrationFallback = false;
    int fullChargeMah = -1;
    int designMah = -1;
    int fullReferenceMah = 0;
    int lastFullMah = -1;
    int calibrationSamples = -1;
    const char* calibrationPhase = "--";
    bool calibrationSettled = false;
    bool calibrationSaved = false;
    int averageCurrentMa = 0;
    bool currentKnown = false;
    ChargeState charge = ChargeState::Unknown;
    uint8_t chargerAddress = 0;
};

PowerStatus readPowerStatus(bool calibrate = true);
bool saveBatteryDischarge(const PowerStatus& sample);
