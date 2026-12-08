#pragma once

#include <stdint.h>

enum class ChargeState { Unknown, Battery, External, Charging, Complete };

struct PowerStatus {
    int batteryPercent = -1;
    int remainingMah = -1;
    int averageCurrentMa = 0;
    bool currentKnown = false;
    ChargeState charge = ChargeState::Unknown;
    uint8_t chargerAddress = 0;
};

PowerStatus readPowerStatus();
