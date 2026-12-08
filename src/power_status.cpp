#include "power_status.h"

#include "board_io.h"
#include "board_pins.h"

namespace {
constexpr uint8_t BatteryVoltage = 0x08;
constexpr uint8_t RemainingCapacity = 0x10;
constexpr uint8_t AverageCurrent = 0x14;
constexpr uint8_t StateOfCharge = 0x2C;
constexpr uint8_t ChargerStatus = 0x0B;
constexpr uint8_t InputPowerGood = 1U << 2;
constexpr uint8_t OtgBusState = 7;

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
}

PowerStatus readPowerStatus()
{
    PowerStatus power;
    const int voltage = BoardIO::readRegister(Board::FuelGaugeAddress, BatteryVoltage, 2);
    const int percent = BoardIO::readRegister(Board::FuelGaugeAddress, StateOfCharge, 2);
    // Reject invalid cell measurements, including a zero reading from an unpowered pack.
    if (voltage >= 2500 && voltage <= 4600 && percent >= 0 && percent <= 100) {
        power.batteryPercent = percent;
        const int remaining = BoardIO::readRegister(Board::FuelGaugeAddress, RemainingCapacity, 2);
        const int current = BoardIO::readRegister(Board::FuelGaugeAddress, AverageCurrent, 2);
        if (remaining >= 0 && remaining < UINT16_MAX) {
            power.remainingMah = remaining;
        }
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
    return power;
}
