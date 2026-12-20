#include "power_status.h"

#include <Preferences.h>
#include <esp_timer.h>
#include <cstring>
#include <cstddef>

#include "battery_calibration.h"
#include "battery_estimator.h"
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
constexpr char PowerNamespace[] = "tdeck-power";
constexpr char CalibrationKey[] = "cycles-v2";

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

BatteryCalibration::Record loadCalibration(bool& savedToFlash)
{
    Preferences storage;
    if (!storage.begin(PowerNamespace, true)) return {};
    BatteryCalibration::Record saved;
    if (storage.getBytesLength(CalibrationKey) == sizeof(saved) &&
        storage.getBytes(CalibrationKey, &saved, sizeof(saved)) == sizeof(saved) &&
        BatteryCalibration::valid(saved)) {
        savedToFlash = true;
        return saved;
    }

    // Migrate only the verified original prefix, retaining the USB history and phase.
    constexpr auto legacySize = offsetof(BatteryCalibration::Record, dischargeCount);
    static_assert(legacySize == 14, "cycles-v1 layout");
    BatteryCalibration::Record legacy;
    if (storage.getBytesLength("cycles-v1") == legacySize &&
        storage.getBytes("cycles-v1", &legacy, legacySize) == legacySize &&
        BatteryCalibration::valid(legacy)) {
        legacy.referenceMah = BatteryCalibration::DefaultMah;
        return legacy;
    }
    return {};
}

struct Meter {
    bool saved = false;
    BatteryCalibration calibration{loadCalibration(saved)};
    BatteryEstimator estimator;
    int64_t retryUs = 0;

    void persist(int64_t now)
    {
        const auto& record = calibration.record();
        Preferences storage;
        BatteryCalibration::Record check;
        saved = storage.begin(PowerNamespace) &&
                storage.putBytes(CalibrationKey, &record, sizeof(record)) == sizeof(record) &&
                storage.getBytes(CalibrationKey, &check, sizeof(check)) == sizeof(check) &&
                std::memcmp(&check, &record, sizeof(record)) == 0;
        retryUs = saved ? 0 : now + 60000000;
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
    if (calibration.update(power, now)) state.saved = false;
    if (!state.saved && now >= state.retryUs) state.persist(now);

    power.dischargeSamples = record.dischargeCount;
    if (record.dischargeCount) power.lastDischargeMah = record.discharges[record.dischargeCount - 1];
    power.fullReferenceMah = record.referenceMah;
    power.lastFullMah = record.lastFullMah();
    power.calibrationSamples = record.count;
    power.calibrationPhase = record.phase == BatteryCalibration::Discharge ? "Discharge" :
                             record.phase == BatteryCalibration::Recharge ? "Recharge" : "Wait for full";
    power.calibrationSettled = calibration.settled();
    power.calibrationSaved = state.saved;
    state.estimator.update(power, now, power.calibrationSettled);
}

int readCapacity(uint8_t reg)
{
    const int value = BoardIO::readRegister(Board::FuelGaugeAddress, reg, 2);
    return value >= 0 && value < UINT16_MAX ? value : -1;
}
}

void saveBatteryDischarge(const PowerStatus& sample)
{
    if (sample.charge != ChargeState::Battery || sample.dischargeMah < 0) return;
    auto& state = meter();
    if (state.calibration.learnDischarge(sample.dischargeMah)) state.persist(esp_timer_get_time());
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
