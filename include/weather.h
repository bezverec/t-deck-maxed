#pragma once

#include <stdint.h>
#include <array>

namespace Weather {
struct City {
    uint32_t id;
    int32_t latitudeE5;
    int32_t longitudeE5;
    char name[37];
};

struct CityMatch {
    City city;
    char area[34];
};

struct CitySearchResult {
    std::array<CityMatch, 5> matches;
    uint8_t count;
    bool success;
};

struct Reading {
    uint32_t downloadedUtc;
    int16_t temperatureTenths;
    uint8_t code;
    uint8_t place;
};

enum class Icon : uint8_t { Clear, PartlyCloudy, Cloud, Rain, Snow, Fog, Thunder, Unknown };

struct Condition {
    const char* label;
    Icon icon;
};

struct ForecastDay {
    uint32_t date;  // Local calendar date of the forecast location, YYYYMMDD.
    int16_t lowTenths;
    int16_t highTenths;
    uint8_t code;
};

struct Snapshot {
    Reading current;
    std::array<ForecastDay, 3> forecast;
    City city;
};

void begin();
bool update(bool online);
bool downloading();
uint8_t presetCount();
const char* presetName(uint8_t place);
void useLegacyPlace(uint8_t place);
const char* selectedPlaceName();
const char* savedCityName();
bool selectPreset(uint8_t place);
bool selectGps();
bool selectSavedCity();
bool saveCity(const City& city);
bool startCitySearch(const char* query);
bool takeCitySearchResult(CitySearchResult& result);
bool usesGps();
const Snapshot& snapshot();
const char* snapshotPlaceName();
const Reading* readingForSelectedPlace();
Condition condition(uint8_t code);
void printStatus(const char* label = "Cache");
void printSource();
}
