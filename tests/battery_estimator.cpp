// Host test: c++ -std=c++17 -Iinclude tests/battery_estimator.cpp src/battery_estimator.cpp
#include "battery_estimator.h"

#include <cassert>

namespace {
PowerStatus sample(int mv, int ma, int mah)
{
    PowerStatus s;
    s.charge = ma > 0 ? ChargeState::Charging : ChargeState::Battery;
    s.fullReferenceMah = 1309;
    s.remainingMah = mah;
    s.currentKnown = true;
    s.averageCurrentMa = ma;
    s.voltageMv = mv;
    return s;
}

int discharge(int interval, int mv, int ma, int seconds)
{
    BatteryEstimator meter;
    auto s = sample(3633, ma, 612);
    meter.update(s, 0);
    for (int t = interval; t <= seconds; t += interval) {
        s = sample(mv, ma, 201);
        meter.update(s, t * 1000000LL);
    }
    return s.estimatedMah;
}
}

int main()
{
    BatteryEstimator meter;
    auto s = sample(3633, -119, 612);
    meter.update(s, 0);
    assert(s.batteryPercent == 47);
    s = sample(3627, -121, 201);
    meter.update(s, 300000000);
    assert(s.remainingMah == 201 && s.estimatedMah == 598 && s.batteryPercent == 46);
    meter.update(s, 300000000);
    assert(s.estimatedMah == 598);

    // Same total time and current at different refresh rates.
    assert(discharge(300, 3627, -120, 300) == discharge(5, 3627, -120, 300));
    assert(discharge(5, 3627, -240, 300) == 588);
    assert(discharge(5, 3300, -120, 5) == 612);
    assert(discharge(5, 3300, -120, 300) == -1);
    assert(discharge(5, 3450, -120, 300) < discharge(5, 3627, -120, 300));

    s = sample(3700, 460, 7);
    meter.update(s, 600000000);
    assert(s.estimatedMah > 598);
    const int chargingMah = s.estimatedMah;
    s.currentKnown = false;
    meter.update(s, 605000000);
    assert(s.estimatedMah == chargingMah);
    s.remainingMah = -1;
    meter.update(s, 610000000);
    assert(s.batteryPercent == -1 && s.estimatedMah == -1);
    s = sample(3712, 460, 46);
    meter.update(s, 1500000000);
    assert(s.estimatedMah == 46);
    // Completing a charge and changing reference must not force 100%.
    s = sample(4120, 0, 951);
    s.charge = ChargeState::Complete;
    s.fullReferenceMah = 1283;
    meter.update(s, 1505000000, true);
    assert(s.batteryPercent == 4);
    meter.update(s, 1505000000, true);
    assert(s.batteryPercent == 4);
    meter.update(s, 1805000000, true);
    assert(s.batteryPercent == 6);
    s.fullReferenceMah = 0;
    meter.update(s, 1510000000);
    assert(s.batteryPercent == -1);
}
