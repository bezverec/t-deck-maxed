// Host test: c++ -std=c++17 -Iinclude tests/battery_estimator.cpp src/battery_estimator.cpp
#include "battery_estimator.h"

#include <cassert>
#include <initializer_list>

namespace {
constexpr int64_t Second = 1000000;

PowerStatus sample(int mv, int ma, int mah)
{
    PowerStatus s;
    s.charge = ma > 0 ? ChargeState::Charging : ChargeState::Battery;
    s.fullReferenceMah = 1310;
    s.remainingMah = mah;
    s.currentKnown = true;
    s.averageCurrentMa = ma;
    s.voltageMv = mv;
    return s;
}

void full(BatteryEstimator& meter)
{
    auto s = sample(4133, 0, 913);
    s.charge = ChargeState::Complete;
    meter.update(s, 0, true);
    assert(s.batteryPercent == 100 && s.estimatedMah == 1310 && s.fromFull);
}

PowerStatus discharge(int interval, int ma, int seconds)
{
    BatteryEstimator meter;
    full(meter);
    auto s = sample(3800, ma, 0);
    for (int t = 0; t <= seconds; t += interval) {
        meter.update(s, t * Second);
    }
    return s;
}
}

int main()
{
    BatteryEstimator meter;
    auto s = sample(3633, -119, 612);
    meter.update(s, 0);
    assert(s.batteryPercent == 47 && !s.fromFull);
    s = sample(3627, -121, 201);
    meter.update(s, 300 * Second);
    assert(s.remainingMah == 201 && s.estimatedMah == 602 && s.batteryPercent == 46);
    meter.update(s, 300 * Second);
    assert(s.estimatedMah == 602 && s.dischargeMah == -1);

    // Time and signed current, independent of display refreshes and a zero gauge.
    for (int dt : {5, 60, 300}) {
        auto result = discharge(dt, -78, 41400);
        assert(result.estimatedMah == 413 && result.batteryPercent == 32);
        assert(result.dischargeMah == 897 && result.fromFull);
    }
    auto empty = discharge(300, -100, 50400);
    assert(empty.estimatedMah == 0 && empty.dischargeMah == 1400);

    // The charger can resume maintenance while still plugged in hours after
    // completion. Only a supply change after starting on battery is a reconnect.
    BatteryEstimator topup;
    full(topup);
    auto tick = sample(4140, 360, 1372);
    topup.update(tick, 120 * Second);
    assert(tick.batteryPercent == 99 && tick.fromFull);
    tick = sample(4090, -72, 1396);
    topup.update(tick, 130 * Second);
    topup.update(tick, 430 * Second);
    assert(tick.dischargeMah == 6);
    tick.currentKnown = false;
    topup.update(tick, 435 * Second);
    assert(tick.dischargeMah == -1);
    tick.currentKnown = true;
    topup.update(tick, 440 * Second);
    assert(tick.dischargeMah == 6 && tick.cycleIssue == CycleResult::Eligible);
    auto broken = topup;
    tick.currentKnown = false;
    broken.update(tick, 445 * Second);
    tick.currentKnown = true;
    broken.update(tick, 460 * Second);
    assert(tick.dischargeMah == -1 && tick.cycleIssue == CycleResult::MissingReading);
    tick.charge = ChargeState::External;
    tick.currentKnown = false;
    topup.update(tick, 445 * Second);
    tick = sample(4000, -72, 1200);
    topup.update(tick, 450 * Second);
    assert(tick.cycleIssue == CycleResult::Reconnected && tick.dischargeMah < 0);

    meter = BatteryEstimator{};
    full(meter);
    s = sample(4100, -120, 0);
    meter.update(s, 0);
    s.remainingMah = -1;
    meter.update(s, 300 * Second);
    assert(s.estimatedMah == 1300 && s.fromFull);
    s.currentKnown = false;
    meter.update(s, 305 * Second);
    assert(s.estimatedMah == 1300 && s.dischargeMah == -1);
    s = sample(3712, 460, 46);
    meter.update(s, 1500 * Second);
    assert(s.estimatedMah == 46 && !s.fromFull);

    // Stable completion anchors immediately. A partial top-up never learns a cycle.
    s = sample(4130, 0, 913);
    s.charge = ChargeState::Complete;
    meter.update(s, 1510 * Second, true);
    assert(s.estimatedMah == 1310 && s.batteryPercent == 100);
    meter.update(s, 1810 * Second, true);
    assert(s.estimatedMah == 1310);
    s = sample(3800, -120, 0);
    meter.update(s, 1810 * Second);
    meter.update(s, 2110 * Second);
    assert(s.dischargeMah == 10);
    s = sample(3900, 240, 0);
    meter.update(s, 2110 * Second);
    meter.update(s, 2410 * Second);
    assert(s.batteryPercent == 99 && s.estimatedMah == 1310);
    s = sample(3850, -100, 0);
    meter.update(s, 2410 * Second);
    assert(s.dischargeMah == -1 && s.fromFull && s.cycleIssue == CycleResult::Reconnected);
    s.voltageMv = 3200;
    meter.update(s, 2710 * Second);
    assert(s.batteryPercent == -1);
    s.fullReferenceMah = 0;
    meter.update(s, 2720 * Second);
    assert(s.batteryPercent == -1);
}
