#include "power_status.h"

#include <esp_timer.h>

#include "battery_calibration.h"
#include "battery_estimator.h"
#include "battery_store.h"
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

struct Meter {
    BatteryStore storage{"tdeck-power", "/cycles-v3.bin"};
    BatteryCalibration calibration{storage.load()};
    BatteryEstimator estimator;
    int64_t retryUs = 0;

    bool persist(int64_t now)
    {
        calibration.advanceRevision();
        retryUs = now + 60000000;
        return storage.save(calibration.record());
    }
};

Meter& meter()
{
    static Meter instance;
    return instance;
}

void applyBatteryCalibration(PowerStatus& power)
{
    auto& state = meter();
    auto& calibration = state.calibration;
    const auto& record = calibration.record();
    const int64_t now = esp_timer_get_time();
    if (calibration.update(power, now) || (!state.storage.saved() && now >= state.retryUs)) state.persist(now);

    power.dischargeSamples = record.dischargeCount;
    if (record.dischargeCount) power.lastDischargeMah = record.discharges[record.dischargeCount - 1];
    power.fullReferenceMah = record.referenceMah;
    power.lastFullMah = record.lastFullMah();
    power.calibrationSamples = record.count;
    power.calibrationPhase = record.phase == BatteryCalibration::Discharge ? "Discharge" :
                             record.phase == BatteryCalibration::Recharge ? "Recharge" : "Wait for full";
    power.calibrationSettled = calibration.settled();
    power.calibrationSaved = state.storage.saved();
    power.calibrationFallback = state.storage.fallback();
    power.dischargeTotal = record.total;
    power.lastResult = record.lastResult;
    state.estimator.update(power, now, power.calibrationSettled);
}

int readCapacity(uint8_t reg)
{
    const int value = BoardIO::readRegister(Board::FuelGaugeAddress, reg, 2);
    return value >= 0 && value < UINT16_MAX ? value : -1;
}
}

const char* cycleLabel(CycleResult result)
{
    switch (result) {
    case CycleResult::Legacy: return "Legacy";
    case CycleResult::Recorded: return "Recorded";
    case CycleResult::NoFull: return "No full";
    case CycleResult::MissingReading: return "Missing data";
    case CycleResult::Gap: return "Gap";
    case CycleResult::Reconnected: return "USB reconnected";
    case CycleResult::OutOfRange: return "Out of range";
    case CycleResult::Eligible: return "Eligible";
    }
    return "Unknown";
}

bool saveBatteryDischarge(const PowerStatus& sample)
{
    if (sample.charge != ChargeState::Battery || sample.calibrationSamples < 0) return false;
    auto& state = meter();
    state.calibration.finishDischarge(sample);
    return state.persist(esp_timer_get_time());
}

PowerStatus readPowerStatus(bool calibrate)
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
    if (!calibrate) return power;
    if (power.designMah == DefaultDesignMah) {
        applyBatteryCalibration(power);
    } else if (power.designMah < 0) {
        power.batteryPercent = -1;
    }

    // Both the raw gauge and the calibrated estimate can round up before charge termination.
    // Keep a confirmed full reading across unplugging, but never promote a lower reading.
    static bool fullConfirmed = false;
    if (power.charge == ChargeState::Complete &&
        (power.designMah != DefaultDesignMah || power.calibrationSettled)) fullConfirmed = true;
    else if (power.charge == ChargeState::Charging) fullConfirmed = false;
    if (!fullConfirmed && power.batteryPercent == 100) power.batteryPercent = 99;
    return power;
}
