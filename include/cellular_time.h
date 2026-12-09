#pragma once

#include <time.h>

namespace CellularTime {
time_t parseNetworkReport(const char* line);
time_t parseModemClock(const char* response);
bool plausible(time_t utc);
}
