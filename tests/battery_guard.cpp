// Host test: c++ -std=c++17 -Iinclude tests/battery_guard.cpp
#include "battery_guard.h"

#include <cassert>
#include <initializer_list>

namespace {
PowerStatus sample(int mv, ChargeState state = ChargeState::Battery, int ma = -120)
{
    PowerStatus s;
    s.voltageMv = mv;
    s.charge = state;
    s.currentKnown = true;
    s.averageCurrentMa = ma;
    return s;
}

constexpr int64_t Second = 1000000;
}

int main()
{
    BatteryGuard guard;
    guard.observe(sample(3401), 0);
    assert(!guard.pending());
    guard.observe(sample(3400), Second);
    assert(guard.pending());
    for (int i = 0; i < 50; ++i) guard.observe(sample(3397), Second);
    assert(!guard.due());
    guard.observe(sample(3397), 6 * Second);
    guard.observe(sample(3397), 11 * Second);
    guard.observe(sample(3397), 16 * Second - 1);
    assert(!guard.due());
    guard.observe(sample(3397), 16 * Second);
    assert(guard.due());

    // Connecting USB at the final check must still cancel shutdown.
    guard.observe(sample(3099, ChargeState::Charging, 383), 16 * Second);
    assert(!guard.pending() && !guard.due());
    for (auto state : {ChargeState::Unknown, ChargeState::External, ChargeState::Complete, ChargeState::Charging}) {
        assert(!BatteryGuard::low(sample(2900, state)));
    }
    assert(!BatteryGuard::low(sample(-1)));
    assert(!BatteryGuard::low(sample(2499)));
    assert(!BatteryGuard::low(sample(3000, ChargeState::Battery, 100)));

    // Do not infer low readings during a minute of sleep or after a reset.
    guard.observe(sample(3350), 20 * Second);
    guard.observe(sample(3350), 80 * Second);
    assert(!guard.due());
    guard.observe(sample(3350), 0);
    assert(!guard.due());
    guard.observe(sample(3200), 1 * Second);
    guard.observe(sample(3199), 2 * Second - 1);
    assert(!guard.due());
    guard.observe(sample(3201), 2 * Second);
    assert(!guard.due());
    guard.observe(sample(2850), 3 * Second);
    guard.observe(sample(2850), 4 * Second);
    assert(guard.due());
    guard.observe(sample(3450), 4 * Second);
    assert(!guard.pending() && !guard.due());

    // Replay the transition in the overnight trace. Hold each recorded
    // voltage until the next sample. Actual sub-minute values are unknown.
    int firstDue = -1;
    for (int t = 0; t <= 600; ++t) {
        const int mv = t < 300 ? 3405 : t < 600 ? 3397 : 3390;
        guard.observe(sample(mv), t * Second);
        if (guard.due() && firstDue < 0) firstDue = t;
    }
    assert(firstDue == 315);
}
