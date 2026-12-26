#include "battery_estimator.h"

#include <algorithm>

namespace {
constexpr int64_t MaxGapUs = 600LL * 1000000;
constexpr int64_t BridgeUs = 15LL * 1000000;
constexpr double VoltageFilterSeconds = 60;
}

void BatteryEstimator::update(PowerStatus& sample, int64_t nowUs, bool settledFull)
{
    sample.batteryPercent = sample.estimatedMah = sample.dischargeMah = -1;
    sample.fromFull = false;
    sample.cycleIssue = issue_;
    const int full = sample.fullReferenceMah;
    if (full <= 0) return;

    const int64_t gap = nowUs - lastUs_;
    const bool reset = lastUs_ < 0 || gap < 0 || gap > MaxGapUs;
    const bool battery = sample.charge == ChargeState::Battery;
    const bool confirmed = settledFull && sample.charge == ChargeState::Complete;
    // A confirmed USB supply after discharge started invalidates this run even
    // when the gauge failed on the same tick. Charger maintenance before the
    // first unplug is still part of the original full charge.
    if (started_ && !battery && sample.charge != ChargeState::Unknown)
        issue_ = CycleResult::Reconnected;
    if (!sample.currentKnown || sample.voltageMv < 0 || sample.charge == ChargeState::Unknown) {
        if (battery) started_ = true;
        missed_ = true;
        if (issue_ == CycleResult::Eligible && gap > BridgeUs) issue_ = CycleResult::MissingReading;
        sample.cycleIssue = issue_ == CycleResult::Eligible ? CycleResult::MissingReading : issue_;
        sample.fromFull = anchored_;
        if (anchored_ && !reset) sample.estimatedMah = int(std::max(0.0, chargeMah_) + 0.5);
        return;
    }
    if (missed_ && gap > BridgeUs && issue_ == CycleResult::Eligible) issue_ = CycleResult::MissingReading;
    missed_ = false;
    if (reset) {
        anchored_ = started_ = false;
        issue_ = lastUs_ < 0 ? CycleResult::NoFull : CycleResult::Gap;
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
        anchored_ = true;
        issue_ = CycleResult::Eligible;
        started_ = false;
    } else if (!reset) {
        double ma = (previousMa_ + sample.averageCurrentMa) * 0.5;
        if (battery) ma = std::min(0.0, ma);
        // Keep the negative tail for capacity learning beyond the previous reference.
        chargeMah_ = std::min<double>(full, chargeMah_ + ma * gap / 3600000000.0);
        if (issue_ != CycleResult::Eligible) chargeMah_ = std::max(0.0, chargeMah_);
    }
    started_ |= battery;
    lastUs_ = nowUs;
    previousMa_ = sample.averageCurrentMa;
    sample.fromFull = anchored_;
    sample.cycleIssue = issue_;
    if (battery && issue_ == CycleResult::Eligible) sample.dischargeMah = int(full - chargeMah_ + 0.5);

    // Low-voltage indication is independent of coulomb counting and shutdown.
    if (battery && voltageMv_ <= 3400) return;
    const double remaining = std::max(0.0, chargeMah_);
    sample.estimatedMah = int(remaining + 0.5);
    sample.batteryPercent = remaining < 0.5 ? 0 : std::max(1, int(100 * remaining / full + 0.5));
    if (!anchored_ || sample.charge == ChargeState::Charging)
        sample.batteryPercent = std::min(99, sample.batteryPercent);
}
