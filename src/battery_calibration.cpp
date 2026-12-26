#include "battery_calibration.h"

#include <algorithm>

namespace {
constexpr int64_t SettleUs = 60LL * 1000000;
constexpr int64_t MaxGapUs = 600LL * 1000000;

void append(uint16_t* values, unsigned count, int mah)
{
    if (count == BatteryCalibration::Window) {
        std::move(values + 1, values + count, values);
        --count;
    }
    values[count] = mah;
}

bool validMah(int mah)
{
    return mah >= 500 && mah <= 3000;
}
}

bool BatteryCalibration::valid(const Record& saved)
{
    if (!validMah(saved.referenceMah) || saved.count > Window || saved.phase > WaitForFull) return false;
    for (int i = 0; i < saved.count; ++i) {
        if (!validMah(saved.samples[i])) return false;
    }
    if (saved.dischargeCount > Window || saved.lastResult > CycleResult::OutOfRange ||
        saved.dischargeCount != std::min<uint32_t>(Window, saved.total)) return false;
    for (unsigned i = 0; i < saved.dischargeCount; ++i) {
        if (!validMah(saved.discharges[i])) return false;
    }
    return true;
}

bool BatteryCalibration::learnDischarge(int mah)
{
    if (!validMah(mah)) return false;
    append(record_.discharges, record_.dischargeCount, mah);
    if (record_.total < UINT32_MAX) ++record_.total;
    record_.lastResult = CycleResult::Recorded;
    if (record_.dischargeCount < Window) ++record_.dischargeCount;
    if (record_.dischargeCount < 3) return true;

    // One bad endpoint cannot dominate the target. Approach the median by
    // at most 2% per cycle, even if the gauge changes its internal scale.
    int sorted[Window];
    const int n = record_.dischargeCount;
    std::copy_n(record_.discharges, n, sorted);
    std::sort(sorted, sorted + n);
    const int median = (sorted[(n - 1) / 2] + sorted[n / 2]) / 2;
    const int ref = record_.referenceMah;
    const int step = ref / 50;
    record_.referenceMah = std::max(ref - step, std::min(ref + step, median));
    return true;
}

void BatteryCalibration::finishDischarge(const PowerStatus& sample)
{
    if (sample.dischargeMah < 0) record_.lastResult = sample.cycleIssue;
    else if (!learnDischarge(sample.dischargeMah)) record_.lastResult = CycleResult::OutOfRange;
}

bool BatteryCalibration::update(const PowerStatus& sample, int64_t nowUs)
{
    const int64_t gap = nowUs - lastUs_;
    const bool continuous = lastUs_ >= 0 && gap >= 0 && gap <= MaxGapUs;
    const bool measured = sample.currentKnown && sample.voltageMv >= 0;
    const auto state = measured ? sample.charge : ChargeState::Unknown;
    bool changed = record_.dischargeCount < 3 && record_.referenceMah != DefaultMah;
    if (changed) record_.referenceMah = DefaultMah;
    if (continuous && state == previousState_ && record_.phase != WaitForFull &&
        (state == ChargeState::Battery || state == ChargeState::Charging)) {
        // Count net charge only across known intervals on the same supply.
        // A brief top-up cannot stand in for a discharge and a recharge.
        const double measuredMah = (previousMa_ + sample.averageCurrentMa) * 0.5 * gap / 3600000000.0;
        // Current may lag a supply switch. Never qualify discharge on USB
        // or credit a recharge with no external supply.
        const double mah = state == ChargeState::Battery ? std::min(0.0, measuredMah) : std::max(0.0, measuredMah);
        const double delta = record_.phase == Discharge ? -mah : mah;
        progressMah_ = std::max(0.0, progressMah_ + delta);
        if (progressMah_ >= 0.20 * record_.referenceMah) {
            record_.phase = record_.phase == Discharge ? Recharge : WaitForFull;
            progressMah_ = 0;
            changed = true;
        }
    }
    lastUs_ = nowUs;
    previousState_ = state;
    previousMa_ = sample.averageCurrentMa;

    const bool complete = state == ChargeState::Complete && sample.voltageMv >= 4000 &&
                          sample.averageCurrentMa >= -60 && sample.averageCurrentMa <= 60;
    if (!complete || !continuous) {
        completeSinceUs_ = -1;
        settled_ = false;
    }
    if (!complete) return changed;
    if (completeSinceUs_ < 0) completeSinceUs_ = nowUs;
    if (settled_ || nowUs - completeSinceUs_ < SettleUs) return changed;

    settled_ = true;
    progressMah_ = 0;
    if (record_.phase != Discharge) {
        if (record_.phase == WaitForFull && validMah(sample.remainingMah)) {
            append(record_.samples, record_.count, sample.remainingMah);
            if (record_.count < Window) ++record_.count;
        }
        record_.phase = Discharge;
        changed = true;
    }
    return changed;
}
