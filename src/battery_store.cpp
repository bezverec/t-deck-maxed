#include "battery_store.h"
#include "organizer_store.h"
#include <Preferences.h>
#include <cstddef>
#include <cstring>

namespace {
constexpr char Key[] = "cycles-v3";
using Record = BatteryCalibration::Record;
constexpr size_t V1 = offsetof(Record, dischargeCount);
constexpr size_t V2 = offsetof(Record, lastResult);
static_assert(V1 == 14 && V2 == 26, "Preserve legacy calibration layouts");

bool read(Preferences& prefs, const char* key, Record& record, size_t size)
{
    Record candidate{};
    if (!prefs.isKey(key) || prefs.getBytes(key, &candidate, sizeof(candidate)) != size) return false;
    if (size != sizeof(candidate)) candidate.total = candidate.dischargeCount;
    if (size == V1) candidate.referenceMah = BatteryCalibration::DefaultMah;
    if (!BatteryCalibration::valid(candidate)) return false;
    record = candidate;
    return true;
}
}

BatteryStore::Record BatteryStore::load()
{
    Record record{}, backup{};
    Preferences prefs;
    saved_ = prefs.begin(name_, true) && read(prefs, Key, record, sizeof(record));
    fallback_ = OrganizerStore::readRecord(backup_, &backup, sizeof(backup)) == OrganizerStore::Load::Valid &&
                BatteryCalibration::valid(backup) && (!saved_ || backup.revision > record.revision);
    if (fallback_) {
        saved_ = true;
        return backup;
    }
    if (!saved_ && !read(prefs, "cycles-v2", record, V2)) read(prefs, "cycles-v1", record, V1);
    return record;
}

bool BatteryStore::save(const Record& record)
{
    Preferences prefs;
    Record check{};
    saved_ = prefs.begin(name_, false) && prefs.putBytes(Key, &record, sizeof(record)) == sizeof(record) &&
             read(prefs, Key, check, sizeof(check)) && !memcmp(&record, &check, sizeof(record));
    if (saved_) {
        if (fallback_) OrganizerStore::remove(backup_);
        fallback_ = false;
    } else {
        // Shutdown has no next loop for retries. Commit the same revision to
        // a separate partition, including the total and the complete window.
        fallback_ = saved_ = OrganizerStore::writeRecord(backup_, &record, sizeof(record));
    }
    return saved_;
}
