#pragma once

#include <stdint.h>

enum class ChargeState { Unknown, Battery, External, Charging, Complete };

struct PowerStatus {
    int batteryPercent = -1;
    ChargeState charge = ChargeState::Unknown;
    uint8_t chargerAddress = 0;
};

PowerStatus readPowerStatus();
