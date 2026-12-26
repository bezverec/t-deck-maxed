#pragma once

#include "battery_calibration.h"

class BatteryStore {
public:
    using Record = BatteryCalibration::Record;
    BatteryStore(const char* name, const char* backup) : name_(name), backup_(backup) {}
    Record load();
    bool save(const Record& record);
    bool saved() const { return saved_; }
    bool fallback() const { return fallback_; }

private:
    const char* name_;
    const char* backup_;
    bool saved_ = false;
    bool fallback_ = false;
};
