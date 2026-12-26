// Host test: c++ -std=c++17 -Iinclude tests/battery_calibration.cpp src/battery_calibration.cpp src/battery_estimator.cpp
#include "battery_calibration.h"
#include "battery_estimator.h"

#include <cassert>
#include <cstddef>
#include <initializer_list>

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
    static_assert(offsetof(Calibration::Record, dischargeCount) == 14, "Preserve cycles-v1 storage layout");
    static_assert(offsetof(Calibration::Record, lastResult) == 26, "Preserve cycles-v2 storage layout");
    Calibration history({});
    for (int mah : {1299, 1334, 1308, 1314, 1331}) {
        assert(history.learnDischarge(mah));
        history = Calibration(history.record());
    }
    assert(history.record().total == 5 && history.record().referenceMah == 1314);
    PowerStatus end;
    end.cycleIssue = CycleResult::Reconnected;
    history.finishDischarge(end);
    assert(history.record().total == 5 && history.record().lastResult == CycleResult::Reconnected);
    end.dischargeMah = 1331; // Even identical consecutive measurements count.
    history.finishDischarge(end);
    assert(history.record().total == 6 && history.record().dischargeCount == 5);
    assert(history.record().discharges[0] == 1334 && history.record().referenceMah == 1331);
    assert(history.record().lastResult == CycleResult::Recorded && Calibration::valid(history.record()));
    Calibration::Record saved;
    saved.referenceMah = 967;
    saved.count = 1;
    saved.samples[0] = 1562;
    Calibration migrated(saved);
    auto full = sample(State::Complete, 0, 1562);
    assert(read(migrated, full));
    assert(migrated.record().referenceMah == 1310 && migrated.record().count == 1);
    assert(migrated.record().lastFullMah() == 1562 && migrated.record().phase == Calibration::Discharge);
    migrated = Calibration(migrated.record());
    assert(!read(migrated, full));
    complete(migrated, 1560);
    assert(migrated.record().count == 1 && migrated.record().lastFullMah() == 1562);
    cycle(migrated, 1549);
    assert(migrated.record().count == 2 && migrated.record().referenceMah == 1310);
    cycle(migrated, 1550);
    assert(migrated.record().referenceMah == 1310 && migrated.record().lastFullMah() == 1550);
    migrated = Calibration(migrated.record());
    assert(!read(migrated, full) && migrated.record().referenceMah == 1310);

    saved.phase = Calibration::WaitForFull;
    saved.count = 2;
    saved.samples[1] = 1510;
    Calibration waiting(saved);
    assert(read(waiting, full) && waiting.record().phase == Calibration::WaitForFull);
    complete(waiting, 1490);
    assert(waiting.record().count == 3 && waiting.record().referenceMah == 1310);

    Calibration cal({});
    assert(Calibration::valid(cal.record()) && cal.record().referenceMah == 1310);
    assert(cal.record().lastFullMah() == -1);
    read(cal, sample(State::Complete, -35, 1309));
    read(cal, sample(State::Complete, -35, 1309, 3900), 60);
    assert(!cal.settled() && cal.record().referenceMah == 1310);
    complete(cal, 1309);
    assert(Calibration::valid(cal.record()) && cal.record().referenceMah == 1310);
    assert(cal.record().count == 0);

    // A long gap, incomplete discharge, then USB top-ups are not cycles.
    read(cal, sample(State::Battery, -300, 620));
    read(cal, sample(State::Battery, -300, 201), 3600);
    for (int i = 0; i < 10; ++i) {
        read(cal, sample(State::Battery, -300, 201), 60);
        read(cal, sample(State::Charging, 400, 900), 60);
        complete(cal, 951);
    }
    assert(cal.record().count == 0 && cal.record().referenceMah == 1310);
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
    assert(cal.record().count == 2 && cal.record().referenceMah == 1310);
    cycle(cal, 967);
    assert(cal.record().count == 3 && cal.record().referenceMah == 1310);
    cycle(cal, 960);
    cycle(cal, 962);
    cycle(cal, 963);
    assert(cal.record().count == 5 && cal.record().samples[0] == 2950);
    assert(cal.record().lastFullMah() == 963);
    auto bad = cal.record();
    bad.count = 6;
    assert(!Calibration::valid(bad));

    // The previous three full gauge readings cannot drive the new reference.
    Calibration::Record legacy;
    legacy.referenceMah = 1530;
    legacy.count = 3;
    legacy.samples[0] = 1562;
    legacy.samples[1] = 1616;
    legacy.samples[2] = 913;
    legacy.phase = Calibration::Recharge;
    Calibration usb(legacy);
    auto s = sample(State::Charging, 480, 100, 3700);
    assert(read(usb, s));
    assert(usb.record().referenceMah == 1310 && usb.record().count == 3);
    assert(usb.record().phase == Calibration::Recharge && usb.record().lastFullMah() == 913);
    BatteryEstimator meter;
    s.fullReferenceMah = usb.record().referenceMah;
    meter.update(s, now);
    s = sample(State::Complete, 0, 913);
    s.fullReferenceMah = 1310;
    read(usb, s);
    read(usb, s, 59);
    meter.update(s, now, usb.settled());
    assert(!usb.settled() && s.batteryPercent < 100);
    read(usb, s, 1);
    meter.update(s, now, usb.settled());
    assert(usb.settled() && s.batteryPercent == 100 && s.estimatedMah == 1310);
    assert(usb.record().dischargeCount == 0);
    assert(!usb.learnDischarge(0) && !usb.learnDischarge(3001));
    assert(usb.learnDischarge(1309) && usb.learnDischarge(1312));
    assert(usb.record().referenceMah == 1310);
    assert(usb.learnDischarge(1314) && usb.record().referenceMah == 1312);
    assert(usb.learnDischarge(1450) && usb.record().referenceMah == 1313);
    assert(usb.learnDischarge(1500) && usb.learnDischarge(1600));
    assert(usb.record().dischargeCount == 5 && usb.record().discharges[0] == 1312);
    assert(usb.record().referenceMah == 1340);
    Calibration restored(usb.record());
    assert(!read(restored, s) && restored.record().referenceMah == 1340);
    bad = usb.record();
    bad.dischargeCount = 6;
    assert(!Calibration::valid(bad));
}
