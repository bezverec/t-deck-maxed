// Host test: c++ -std=c++17 -Iinclude tests/battery_calibration.cpp src/battery_calibration.cpp src/battery_estimator.cpp
#include "battery_calibration.h"
#include "battery_estimator.h"

#include <cassert>

namespace {
using Calibration = BatteryCalibration;
using State = ChargeState;
int64_t now = 0;

PowerStatus sample(State state, int ma, int mah, int mv = 4100)
{
    PowerStatus s;
    s.charge = state;
    s.currentKnown = true;
    s.averageCurrentMa = ma;
    s.remainingMah = mah;
    s.voltageMv = mv;
    return s;
}

bool read(Calibration& cal, PowerStatus s, int seconds = 5)
{
    now += seconds * 1000000LL;
    return cal.update(s, now);
}

void complete(Calibration& cal, int mah)
{
    auto s = sample(State::Complete, -35, mah);
    read(cal, s);
    read(cal, s, 60);
    assert(cal.settled());
    assert(!read(cal, s));
}

void cycle(Calibration& cal, int endpoint)
{
    for (int i = 0; i <= 12; ++i) read(cal, sample(State::Battery, -300, 600, 3750), 300);
    assert(cal.record().phase == Calibration::Recharge);
    for (int i = 0; i <= 12; ++i) read(cal, sample(State::Charging, 300, 900), 300);
    assert(cal.record().phase == Calibration::WaitForFull);
    // Restore after a restart. No intervening current may be inferred.
    cal = Calibration(cal.record());
    complete(cal, endpoint);
    assert(cal.record().phase == Calibration::Discharge);
}
}

int main()
{
    static_assert(sizeof(Calibration::Record) == 14, "Preserve cycles-v1 storage layout");
    Calibration::Record saved;
    saved.referenceMah = 967;
    saved.count = 1;
    saved.samples[0] = 1562;
    Calibration migrated(saved);
    auto full = sample(State::Complete, 0, 1562);
    assert(read(migrated, full));
    assert(migrated.record().referenceMah == 1500 && migrated.record().count == 1);
    assert(migrated.record().lastFullMah() == 1562 && migrated.record().phase == Calibration::Discharge);
    migrated = Calibration(migrated.record());
    assert(!read(migrated, full));
    complete(migrated, 1560);
    assert(migrated.record().count == 1 && migrated.record().lastFullMah() == 1562);
    cycle(migrated, 1549);
    assert(migrated.record().count == 2 && migrated.record().referenceMah == 1500);
    cycle(migrated, 1550);
    assert(migrated.record().referenceMah == 1530 && migrated.record().lastFullMah() == 1550);
    migrated = Calibration(migrated.record());
    assert(!read(migrated, full) && migrated.record().referenceMah == 1530);

    saved.phase = Calibration::WaitForFull;
    saved.count = 2;
    saved.samples[1] = 1510;
    Calibration waiting(saved);
    assert(read(waiting, full) && waiting.record().phase == Calibration::WaitForFull);
    complete(waiting, 1490);
    assert(waiting.record().count == 3 && waiting.record().referenceMah == 1510);

    Calibration cal({});
    assert(Calibration::valid(cal.record()) && cal.record().referenceMah == 1500);
    assert(cal.record().lastFullMah() == -1);
    read(cal, sample(State::Complete, -35, 1309));
    read(cal, sample(State::Complete, -35, 1309, 3900), 60);
    assert(!cal.settled() && cal.record().referenceMah == 1500);
    complete(cal, 1309);
    assert(Calibration::valid(cal.record()) && cal.record().referenceMah == 1500);
    assert(cal.record().count == 0);

    // A long gap, incomplete discharge, then USB top-ups are not cycles.
    read(cal, sample(State::Battery, -300, 620));
    read(cal, sample(State::Battery, -300, 201), 3600);
    for (int i = 0; i < 10; ++i) {
        read(cal, sample(State::Battery, -300, 201), 60);
        read(cal, sample(State::Charging, 400, 900), 60);
        complete(cal, 951);
    }
    assert(cal.record().count == 0 && cal.record().referenceMah == 1500);
    for (int i = 0; i <= 12; ++i) read(cal, sample(State::Charging, -300, 900), 300);
    assert(cal.record().phase == Calibration::Discharge);
    for (int i = 0; i <= 12; ++i) read(cal, sample(State::Battery, -300, 600), 300);
    assert(cal.record().phase == Calibration::Recharge);
    for (int i = 0; i <= 12; ++i) read(cal, sample(State::Battery, 300, 600), 300);
    assert(cal.record().phase == Calibration::Recharge);
    complete(cal, 960);
    assert(cal.record().count == 0 && cal.record().phase == Calibration::Discharge);
    cycle(cal, 951);
    cycle(cal, 2950);
    assert(cal.record().count == 2 && cal.record().referenceMah == 1500);
    cycle(cal, 967);
    assert(cal.record().count == 3 && cal.record().referenceMah == 1470);
    cycle(cal, 960);
    cycle(cal, 962);
    cycle(cal, 963);
    assert(cal.record().count == 5 && cal.record().samples[0] == 2950);
    assert(cal.record().lastFullMah() == 963);
    auto bad = cal.record();
    bad.count = 6;
    assert(!Calibration::valid(bad));

    // At 5-second cadence the observed 72% must not jump to full, even
    // after a valid charger completion at 951 mAh. Allow steady catch-up.
    Calibration::Record legacy;
    legacy.referenceMah = 1309;
    legacy.count = 3;
    legacy.samples[0] = legacy.samples[1] = legacy.samples[2] = 1309;
    Calibration usb(legacy);
    BatteryEstimator meter;
    auto s = sample(State::Charging, 261, 941, 4197);
    s.fullReferenceMah = legacy.referenceMah;
    read(usb, s);
    meter.update(s, now);
    assert(s.batteryPercent == 72);
    int last = s.batteryPercent;
    for (int i = 1; i <= 360; ++i) {
        s = sample(State::Complete, -35, 951);
        assert(!read(usb, s));
        s.fullReferenceMah = usb.record().referenceMah;
        meter.update(s, now, usb.settled());
        assert(s.batteryPercent <= last + 1);
        if (i == 60) assert(s.batteryPercent <= 77);
        last = s.batteryPercent;
    }
    assert(last == 100 && usb.record().referenceMah == 1309);
}
