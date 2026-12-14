#include "power_status.h"

#include <Preferences.h>
#include <algorithm>

#include "board_io.h"
#include "board_pins.h"

namespace {
constexpr uint8_t BatteryVoltage = 0x08;
constexpr uint8_t RemainingCapacity = 0x10;
constexpr uint8_t FullChargeCapacity = 0x12;
constexpr uint8_t AverageCurrent = 0x14;
constexpr uint8_t StateOfCharge = 0x2C;
constexpr uint8_t DesignCapacity = 0x3C;
constexpr uint8_t ChargerStatus = 0x0B;
constexpr uint8_t InputPowerGood = 1U << 2;
constexpr uint8_t OtgBusState = 7;
constexpr int DefaultDesignMah = 3000;
constexpr int MinimumReferenceMah = 500;
constexpr int MinimumFullVoltageMv = 4000;
constexpr int FullCurrentLimitMa = 30;
constexpr char PowerNamespace[] = "tdeck-power";
constexpr char FullReferenceKey[] = "full-mah";

ChargeState decodeChargeStatus(uint8_t status)
{
    // Both chargers use this register layout. OTG sources power instead of receiving it.
    if ((status & InputPowerGood) == 0 || (status >> 5) == OtgBusState) {
        return ChargeState::Battery;
    }

    switch ((status >> 3) & 0x03) {
    case 0: return ChargeState::External;
    case 3: return ChargeState::Complete;
    default: return ChargeState::Charging;  // Pre-charge or fast charge.
    }
}

bool validFullReference(int capacityMah)
{
    return capacityMah >= MinimumReferenceMah && capacityMah <= DefaultDesignMah;
}

int loadFullReference()
{
    Preferences storage;
    if (!storage.begin(PowerNamespace, true)) return 0;

    const int capacityMah = storage.getUShort(FullReferenceKey, 0);
    return validFullReference(capacityMah) ? capacityMah : 0;
}

void applyBatteryCalibration(PowerStatus& power)
{
    static int fullReferenceMah = loadFullReference();
    static bool sampledFull = false;

    // A default BQ27220 profile can report about 55% after the charger has finished.
    if (power.charge != ChargeState::Complete) sampledFull = false;
    if (!sampledFull && power.charge == ChargeState::Complete && power.voltageMv >= MinimumFullVoltageMv &&
        power.currentKnown && power.averageCurrentMa >= -FullCurrentLimitMa &&
        power.averageCurrentMa <= FullCurrentLimitMa && validFullReference(power.remainingMah)) {
        sampledFull = true;
        if (fullReferenceMah != power.remainingMah) {
            fullReferenceMah = power.remainingMah;
            Preferences storage;
            if (storage.begin(PowerNamespace)) {
                storage.putUShort(FullReferenceKey, static_cast<uint16_t>(fullReferenceMah));
            }
        }
    }

    power.fullReferenceMah = fullReferenceMah;
    power.batteryPercent = -1;
    if (fullReferenceMah > 0 && power.remainingMah >= 0) {
        const int percent = (100 * power.remainingMah + fullReferenceMah / 2) / fullReferenceMah;
        // A small positive reserve must not round down to empty.
        power.batteryPercent = power.remainingMah == 0 ? 0 : std::max(1, std::min(percent, 100));
    }
}

int readCapacity(uint8_t reg)
{
    const int value = BoardIO::readRegister(Board::FuelGaugeAddress, reg, 2);
    return value >= 0 && value < UINT16_MAX ? value : -1;
}
}

PowerStatus readPowerStatus()
{
    PowerStatus power;
    const int voltage = BoardIO::readRegister(Board::FuelGaugeAddress, BatteryVoltage, 2);
    // Keep valid cell measurements visible even if a separate register read fails.
    if (voltage >= 2500 && voltage <= 4600) {
        power.voltageMv = voltage;
        const int percent = BoardIO::readRegister(Board::FuelGaugeAddress, StateOfCharge, 2);
        if (percent >= 0 && percent <= 100) {
            power.gaugePercent = percent;
            power.batteryPercent = percent;
        }
        power.remainingMah = readCapacity(RemainingCapacity);
        power.fullChargeMah = readCapacity(FullChargeCapacity);
        power.designMah = readCapacity(DesignCapacity);
        const int current = BoardIO::readRegister(Board::FuelGaugeAddress, AverageCurrent, 2);
        if (current >= 0) {
            power.averageCurrentMa = static_cast<int16_t>(current);
            power.currentKnown = true;
        }
    }

    const uint8_t chargerAddresses[] = {Board::Sy6970Address, Board::Bq25896Address};
    for (const uint8_t address : chargerAddresses) {
        const int status = BoardIO::readRegister(address, ChargerStatus);
        if (status >= 0) {
            power.chargerAddress = address;
            power.charge = decodeChargeStatus(static_cast<uint8_t>(status));
            break;
        }
    }
    if (power.designMah == DefaultDesignMah) {
        applyBatteryCalibration(power);
    }

    // Both the raw gauge and the calibrated ratio can round up before charge termination.
    // Keep a confirmed full reading across unplugging, but never promote a lower reading.
    static bool fullConfirmed = false;
    if (power.charge == ChargeState::Complete) fullConfirmed = true;
    else if (power.charge == ChargeState::Charging) fullConfirmed = false;
    if (!fullConfirmed && power.batteryPercent == 100) power.batteryPercent = 99;
    return power;
}
