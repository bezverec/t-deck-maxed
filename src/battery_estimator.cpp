#include "battery_estimator.h"

#include <algorithm>

namespace {
constexpr int64_t MaxGapUs = 600LL * 1000000;
constexpr double VoltageFilterSeconds = 60;
constexpr double GaugeFilterSeconds = 180;
constexpr double MaxTrimPerHour = 0.04;

double limit(double value, double lower, double upper)
{
    return std::max(lower, std::min(value, upper));
}
}

void BatteryEstimator::update(PowerStatus& sample, int64_t nowUs, bool confirmedFull)
{
    sample.batteryPercent = -1;
    sample.estimatedMah = -1;
    const int full = sample.fullReferenceMah;
    if (full <= 0 || sample.voltageMv < 0 || sample.remainingMah < 0) return;

    const double raw = std::min(full, sample.remainingMah);
    const int64_t gapUs = nowUs - lastUs_;
    if (confirmedFull || lastUs_ < 0 || referenceMah_ != full || gapUs < 0 || gapUs > MaxGapUs) {
        // Do not extrapolate the last current through a restart or long outage.
        chargeMah_ = confirmedFull ? full : raw;
        voltageMv_ = sample.voltageMv;
    } else if (gapUs > 0) {
        const double seconds = gapUs / 1e6;
        const double hours = seconds / 3600;
        voltageMv_ += (sample.voltageMv - voltageMv_) * seconds / (VoltageFilterSeconds + seconds);

        // Integrate signed average current between samples, including light sleep.
        const bool integrate = previousKnown_ && sample.currentKnown;
        const double current = integrate ? (previousMa_ + sample.averageCurrentMa) * 0.5 : 0;
        const double predicted = chargeMah_ + current * hours;
        const bool discharging = sample.charge == ChargeState::Battery || current < 0;

        // The gauge can suddenly subtract hundreds of mAh. Limit its influence
        // by elapsed time, so extra UI refreshes cannot accelerate convergence.
        double target = raw;
        double trim = full * hours * (integrate ? MaxTrimPerHour : 0.25);
        if (discharging) {
            // Heuristic for sustained low voltage under load. Gradually give
            // more weight to a low reading and bound any optimistic reserve.
            const double low = limit((3600 - voltageMv_) / 200, 0, 1);
            target = std::min(target, full * limit((voltageMv_ - 3400) / 500, 0, 1));
            trim += full * hours * low * 0.6;
        }
        double next = predicted + limit((target - predicted) * seconds / (GaugeFilterSeconds + seconds), -trim, trim);
        if (discharging) next = std::min(next, chargeMah_);
        else if (current > 0 || sample.charge == ChargeState::Charging) next = std::max(next, chargeMah_);
        chargeMah_ = limit(next, 0, full);
    }

    referenceMah_ = full;
    lastUs_ = nowUs;
    previousKnown_ = sample.currentKnown;
    previousMa_ = sample.averageCurrentMa;
    // At sustained low voltage show volts instead of an uncertain reserve.
    // This affects the display only, never the charger or gauge registers.
    if (sample.charge == ChargeState::Battery && voltageMv_ <= 3400) return;
    sample.estimatedMah = static_cast<int>(chargeMah_ + 0.5);
    sample.batteryPercent = chargeMah_ < 0.5 ? 0 : std::max(1, static_cast<int>(100 * chargeMah_ / full + 0.5));
}
