#include "battery_estimator.h"

#include <algorithm>

namespace {
constexpr int64_t MaxGapUs = 600LL * 1000000;
constexpr double VoltageFilterSeconds = 60;
}

void BatteryEstimator::update(PowerStatus& sample, int64_t nowUs, bool settledFull)
{
    sample.batteryPercent = sample.estimatedMah = sample.dischargeMah = -1;
    sample.fromFull = false;
    const int full = sample.fullReferenceMah;
    if (full <= 0 || sample.voltageMv < 0) return;

    const int64_t gap = nowUs - lastUs_;
    const bool reset = lastUs_ < 0 || gap < 0 || gap > MaxGapUs;
    const bool battery = sample.charge == ChargeState::Battery;
    const bool confirmed = settledFull && sample.charge == ChargeState::Complete;
    if (reset) {
        anchored_ = uninterrupted_ = onBattery_ = false;
        voltageMv_ = sample.voltageMv;
        if (!confirmed && sample.remainingMah < 0) return;
        // Only a provisional seed until the charger supplies an absolute reference.
        chargeMah_ = std::min(full, sample.remainingMah);
    } else {
        const double seconds = gap / 1e6;
        voltageMv_ += (sample.voltageMv - voltageMv_) * seconds / (VoltageFilterSeconds + seconds);
    }

    if (confirmed) {
        chargeMah_ = full;
        anchored_ = uninterrupted_ = true;
        onBattery_ = false;
    } else if (!reset) {
        // USB top-ups still contribute to the estimate but disqualify a capacity test.
        if (!battery && (onBattery_ || sample.charge != ChargeState::Complete)) uninterrupted_ = false;
        if (sample.currentKnown && previousKnown_) {
            double ma = (previousMa_ + sample.averageCurrentMa) * 0.5;
            if (battery) ma = std::min(0.0, ma);
            // Keep the negative tail for capacity learning beyond the previous reference.
            chargeMah_ = std::min<double>(full, chargeMah_ + ma * gap / 3600000000.0);
            if (!uninterrupted_) chargeMah_ = std::max(0.0, chargeMah_);
        } else {
            uninterrupted_ = false;
        }
    }
    onBattery_ = battery;
    lastUs_ = nowUs;
    previousMa_ = sample.averageCurrentMa;
    previousKnown_ = sample.currentKnown;
    sample.fromFull = anchored_;
    if (battery && uninterrupted_) sample.dischargeMah = int(full - chargeMah_ + 0.5);

    // Low-voltage indication is independent of coulomb counting and shutdown.
    if (battery && voltageMv_ <= 3400) return;
    const double remaining = std::max(0.0, chargeMah_);
    sample.estimatedMah = int(remaining + 0.5);
    sample.batteryPercent = remaining < 0.5 ? 0 : std::max(1, int(100 * remaining / full + 0.5));
    if (!anchored_ || sample.charge == ChargeState::Charging)
        sample.batteryPercent = std::min(99, sample.batteryPercent);
}
