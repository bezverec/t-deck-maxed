#include "weather.h"

#include <Arduino.h>
#include <Preferences.h>
#include <cJSON.h>
#include <cctype>
#include <cmath>
#include <esp_http_client.h>
#include <freertos/queue.h>
#include <memory>
#include <new>

#include "gps_status.h"

// Arduino's WiFiClientSecure shadows the ESP-IDF header with its own bundle API.
extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace {
struct Place {
    const char* name;
    const char* coordinates;
};

// Keep existing indices stable because the setting and snapshot store them.
constexpr Place Places[] = {
    {"Prague", "latitude=50.08&longitude=14.44"},
    {"Brno", "latitude=49.20&longitude=16.61"},
    {"Ostrava", "latitude=49.83&longitude=18.29"},
    {"Plzen", "latitude=49.74&longitude=13.38"},
    {"Liberec", "latitude=50.77&longitude=15.06"},
    {"Olomouc", "latitude=49.59&longitude=17.25"},
    {"Ceske Budejovice", "latitude=48.97&longitude=14.47"},
    {"Hradec Kralove", "latitude=50.21&longitude=15.83"},
    {"Pardubice", "latitude=50.04&longitude=15.78"},
    {"Usti nad Labem", "latitude=50.66&longitude=14.03"},
    {"Zlin", "latitude=49.23&longitude=17.67"},
    {"Jihlava", "latitude=49.40&longitude=15.59"},
    {"Karlovy Vary", "latitude=50.23&longitude=12.87"},
    {"GPS location", nullptr},
};
constexpr uint8_t GpsPlace = sizeof(Places) / sizeof(Places[0]) - 1;
constexpr uint8_t CustomPlace = GpsPlace + 1;
constexpr char StorageNamespace[] = "tdeck-weather";
constexpr char StorageKey[] = "snapshot-v3";
constexpr char PriorStorageKey[] = "snapshot-v2";
constexpr char LegacyStorageKey[] = "snapshot-v1";
constexpr char SelectionKey[] = "selection-v1";
constexpr uint32_t EarliestUtc = 1704067200;  // 2024-01-01
constexpr uint32_t RefreshSeconds = 30 * 60;
constexpr uint32_t RetryMs = 60 * 1000;

struct Response {
    char* body;
    size_t capacity;
    size_t length;
    bool overflow;
};

struct Request {
    uint8_t place;
    int32_t latitudeE5;
    int32_t longitudeE5;
    Weather::City city;
};

struct LocationSelection {
    Weather::City city;
    uint8_t place;
};

struct PriorSnapshot {
    Weather::Reading current;
    std::array<Weather::ForecastDay, 3> forecast;
};

Weather::Snapshot cache{};
QueueHandle_t replies = nullptr;
QueueHandle_t cityReplies = nullptr;
LocationSelection selection{};
Request request{};
char cityQuery[65] = {};
bool inProgress = false;
bool searchInProgress = false;
bool selectionSaved = false;
bool retryPending = false;
bool downloadedForGps = false;
uint32_t lastFailure = 0;

bool validTemperature(int16_t temperature)
{
    return temperature >= -1000 && temperature <= 1000;
}

bool validCurrent(const Weather::Reading& sample)
{
    return sample.downloadedUtc >= EarliestUtc && sample.place <= CustomPlace &&
           validTemperature(sample.temperatureTenths) && sample.code <= 99;
}

bool validCity(const Weather::City& city)
{
    return city.id && city.name[0] && memchr(city.name, '\0', sizeof(city.name)) &&
           city.latitudeE5 >= -9000000 && city.latitudeE5 <= 9000000 &&
           city.longitudeE5 >= -18000000 && city.longitudeE5 <= 18000000;
}

bool matchesSelectedPlace(uint8_t place, const Weather::City& city)
{
    return place == selection.place && (place != CustomPlace || city.id == selection.city.id);
}

template<typename Record>
bool loadRecord(Preferences& storage, const char* key, Record& record)
{
    return storage.isKey(key) && storage.getBytesLength(key) == sizeof(record) &&
           storage.getBytes(key, &record, sizeof(record)) == sizeof(record);
}

bool saveSelection(const LocationSelection& next)
{
    Preferences storage;
    if (!storage.begin(StorageNamespace) ||
        storage.putBytes(SelectionKey, &next, sizeof(next)) != sizeof(next)) {
        return false;
    }
    selection = next;
    selectionSaved = true;
    retryPending = false;
    downloadedForGps = false;
    return true;
}

bool validDate(uint32_t date)
{
    const unsigned year = date / 10000;
    const unsigned month = date / 100 % 100;
    const unsigned day = date % 100;
    if (year < 2024 || year > 9999 || month < 1 || month > 12 || day < 1) {
        return false;
    }
    constexpr unsigned MonthLength[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return day <= MonthLength[month - 1] + (month == 2 && leap);
}

bool validForecast(const Weather::Snapshot& snapshot)
{
    uint32_t previous = 0;
    for (const auto& day : snapshot.forecast) {
        if (!validDate(day.date) || day.date <= previous || !validTemperature(day.lowTenths) ||
            !validTemperature(day.highTenths) || day.lowTenths > day.highTenths || day.code > 99) {
            return false;
        }
        previous = day.date;
    }
    return true;
}

bool parseTemperature(const cJSON* field, int16_t& tenths)
{
    if (!cJSON_IsNumber(field) || !std::isfinite(field->valuedouble) ||
        field->valuedouble < -100 || field->valuedouble > 100) {
        return false;
    }
    tenths = static_cast<int16_t>(lround(field->valuedouble * 10));
    return true;
}

bool parseCode(const cJSON* field, uint8_t& code)
{
    if (!cJSON_IsNumber(field) || field->valuedouble != field->valueint ||
        field->valueint < 0 || field->valueint > 99) {
        return false;
    }
    code = static_cast<uint8_t>(field->valueint);
    return true;
}

uint32_t parseDate(const cJSON* field)
{
    const char* text = cJSON_GetStringValue(field);
    if (!text || strlen(text) != 10 || text[4] != '-' || text[7] != '-') {
        return 0;
    }
    uint32_t date = 0;
    for (int i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            continue;
        }
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        date = date * 10 + (text[i] - '0');
    }
    return date;
}

bool parseForecast(const cJSON* daily, Weather::Snapshot& snapshot)
{
    const cJSON* dates = cJSON_GetObjectItemCaseSensitive(daily, "time");
    const cJSON* lows = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
    const cJSON* highs = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
    const cJSON* codes = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
    // The first row is today at the requested location. Save tomorrow and the next two days.
    for (size_t i = 0; i < snapshot.forecast.size(); ++i) {
        auto& day = snapshot.forecast[i];
        const int index = static_cast<int>(i + 1);
        day.date = parseDate(cJSON_GetArrayItem(dates, index));
        if (!parseTemperature(cJSON_GetArrayItem(lows, index), day.lowTenths) ||
            !parseTemperature(cJSON_GetArrayItem(highs, index), day.highTenths) ||
            !parseCode(cJSON_GetArrayItem(codes, index), day.code)) {
            return false;
        }
    }
    return validForecast(snapshot);
}

esp_err_t collectBody(esp_http_client_event_t* event)
{
    if (event->event_id == HTTP_EVENT_ON_DATA) {
        auto& response = *static_cast<Response*>(event->user_data);
        const size_t size = event->data_len;
        if (size >= response.capacity - response.length) {
            response.overflow = true;
        } else if (!response.overflow) {
            memcpy(response.body + response.length, event->data, size);
            response.length += size;
            response.body[response.length] = '\0';
        }
    }
    return ESP_OK;
}

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

Json requestJson(const char* url, char* buffer, size_t capacity)
{
    buffer[0] = '\0';
    Response response{buffer, capacity, 0, false};
    esp_http_client_config_t config{};
    config.url = url;
    config.timeout_ms = 5000;
    config.disable_auto_redirect = true;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = collectBody;
    config.user_data = &response;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        return Json(nullptr, cJSON_Delete);
    }
    const esp_err_t result = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (result != ESP_OK || status != 200 || response.overflow) {
        Serial.printf("Weather | Request failed: %s, HTTP %d\n", esp_err_to_name(result), status);
        return Json(nullptr, cJSON_Delete);
    }

    return Json(cJSON_ParseWithLengthOpts(response.body, response.length + 1, nullptr, true),
                cJSON_Delete);
}

Weather::Snapshot fetch(const Request& target)
{
    const char* coordinates = target.place < GpsPlace ? Places[target.place].coordinates : nullptr;
    char approximate[64];
    if (!coordinates) {
        snprintf(approximate, sizeof(approximate), "latitude=%.2f&longitude=%.2f",
                 target.latitudeE5 / 100000.0, target.longitudeE5 / 100000.0);
        coordinates = approximate;
    }
    char url[256];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?%s&current=temperature_2m,weather_code"
             "&daily=weather_code,temperature_2m_min,temperature_2m_max&timezone=auto&forecast_days=4",
             coordinates);
    char buffer[1536];
    const auto root = requestJson(url, buffer, sizeof(buffer));
    if (!root) {
        return {};
    }
    const cJSON* current = cJSON_GetObjectItemCaseSensitive(root.get(), "current");
    Weather::Snapshot sample{};
    sample.current.downloadedUtc = static_cast<uint32_t>(time(nullptr));
    sample.current.place = target.place;
    sample.city = target.city;
    if (!parseTemperature(cJSON_GetObjectItemCaseSensitive(current, "temperature_2m"),
                          sample.current.temperatureTenths) ||
        !parseCode(cJSON_GetObjectItemCaseSensitive(current, "weather_code"), sample.current.code) ||
        !parseForecast(cJSON_GetObjectItemCaseSensitive(root.get(), "daily"), sample)) {
        Serial.println("Weather | Invalid conditions or forecast");
        return {};
    }
    return sample;
}

void download(void*)
{
    const Weather::Snapshot sample = fetch(request);
    xQueueSend(replies, &sample, 0);
    vTaskDelete(nullptr);
}

char displayLetter(unsigned code)
{
    switch (code) {
    case 0xc0: case 0xc1: case 0xc2: case 0xc3: case 0xc4: case 0xc5: case 0x100: case 0x102: case 0x104: return 'A';
    case 0xe0: case 0xe1: case 0xe2: case 0xe3: case 0xe4: case 0xe5: case 0x101: case 0x103: case 0x105: return 'a';
    case 0xc7: case 0x106: case 0x10c: return 'C';
    case 0xe7: case 0x107: case 0x10d: return 'c';
    case 0xd0: case 0x10e: case 0x110: return 'D';
    case 0xf0: case 0x10f: case 0x111: return 'd';
    case 0xc8: case 0xc9: case 0xca: case 0xcb: case 0x112: case 0x116: case 0x118: case 0x11a: return 'E';
    case 0xe8: case 0xe9: case 0xea: case 0xeb: case 0x113: case 0x117: case 0x119: case 0x11b: return 'e';
    case 0x11e: return 'G';
    case 0x11f: return 'g';
    case 0xcc: case 0xcd: case 0xce: case 0xcf: case 0x12a: case 0x130: return 'I';
    case 0xec: case 0xed: case 0xee: case 0xef: case 0x12b: case 0x131: return 'i';
    case 0x141: case 0x139: case 0x13d: return 'L';
    case 0x142: case 0x13a: case 0x13e: return 'l';
    case 0xd1: case 0x143: case 0x147: return 'N';
    case 0xf1: case 0x144: case 0x148: return 'n';
    case 0xd2: case 0xd3: case 0xd4: case 0xd5: case 0xd6: case 0xd8: case 0x14c: case 0x150: return 'O';
    case 0xf2: case 0xf3: case 0xf4: case 0xf5: case 0xf6: case 0xf8: case 0x14d: case 0x151: return 'o';
    case 0x154: case 0x158: return 'R';
    case 0x155: case 0x159: return 'r';
    case 0x15a: case 0x160: case 0x15e: case 0x218: return 'S';
    case 0x15b: case 0x161: case 0x15f: case 0x219: case 0xdf: return 's';
    case 0x164: case 0x162: case 0x21a: return 'T';
    case 0x165: case 0x163: case 0x21b: return 't';
    case 0xd9: case 0xda: case 0xdb: case 0xdc: case 0x16a: case 0x16e: case 0x170: return 'U';
    case 0xf9: case 0xfa: case 0xfb: case 0xfc: case 0x16b: case 0x16f: case 0x171: return 'u';
    case 0xdd: case 0x178: return 'Y';
    case 0xfd: case 0xff: return 'y';
    case 0x179: case 0x17b: case 0x17d: return 'Z';
    case 0x17a: case 0x17c: case 0x17e: return 'z';
    default: return '?';
    }
}

void copyDisplayText(char* output, size_t capacity, const char* text)
{
    size_t length = 0;
    if (text) {
        const auto* cursor = reinterpret_cast<const uint8_t*>(text);
        while (*cursor && length + 1 < capacity) {
            const uint8_t first = *cursor++;
            if (first < 0x80) {
                output[length++] = first >= 32 && first < 127 ? static_cast<char>(first) : ' ';
            } else if (first >= 0xc2 && first <= 0xdf && (*cursor & 0xc0) == 0x80) {
                const unsigned code = ((first & 0x1f) << 6) | (*cursor++ & 0x3f);
                if (code < 0x300 || code > 0x36f) {
                    output[length++] = displayLetter(code);
                }
            } else {
                while ((*cursor & 0xc0) == 0x80) {
                    ++cursor;
                }
                output[length++] = '?';
            }
        }
    }
    output[length] = '\0';
}

const char* jsonString(const cJSON* object, const char* key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
}

bool parseCity(const cJSON* entry, Weather::CityMatch& match)
{
    const char* feature = jsonString(entry, "feature_code");
    const cJSON* id = cJSON_GetObjectItemCaseSensitive(entry, "id");
    const cJSON* latitude = cJSON_GetObjectItemCaseSensitive(entry, "latitude");
    const cJSON* longitude = cJSON_GetObjectItemCaseSensitive(entry, "longitude");
    if (!feature || strncmp(feature, "PPL", 3) != 0 ||
        !cJSON_IsNumber(id) || id->valueint <= 0 || id->valuedouble != id->valueint ||
        !cJSON_IsNumber(latitude) || !std::isfinite(latitude->valuedouble) ||
        !cJSON_IsNumber(longitude) || !std::isfinite(longitude->valuedouble) ||
        fabs(latitude->valuedouble) > 90 || fabs(longitude->valuedouble) > 180) {
        return false;
    }
    match.city.id = static_cast<uint32_t>(id->valueint);
    match.city.latitudeE5 = lround(latitude->valuedouble * 100000);
    match.city.longitudeE5 = lround(longitude->valuedouble * 100000);
    copyDisplayText(match.city.name, sizeof(match.city.name), jsonString(entry, "name"));
    char country[3];
    char region[29];
    copyDisplayText(country, sizeof(country), jsonString(entry, "country_code"));
    copyDisplayText(region, sizeof(region), jsonString(entry, "admin1"));
    snprintf(match.area, sizeof(match.area), "%s%s%s", country,
             country[0] && region[0] ? "  " : "", region);
    return validCity(match.city);
}

void searchCities(void*)
{
    constexpr char Hex[] = "0123456789ABCDEF";
    char encoded[3 * sizeof(cityQuery)] = {};
    char* out = encoded;
    for (const unsigned char* ch = reinterpret_cast<const unsigned char*>(cityQuery); *ch; ++ch) {
        if (*ch < 128 && std::isalnum(*ch)) {
            *out++ = *ch;
        } else {
            *out++ = '%';
            *out++ = Hex[*ch >> 4];
            *out++ = Hex[*ch & 15];
        }
    }
    char url[sizeof(encoded) + 96];
    snprintf(url, sizeof(url),
             "https://geocoding-api.open-meteo.com/v1/search?count=8&language=en&name=%s",
             encoded);
    constexpr size_t ResponseCapacity = 16 * 1024;
    Weather::CitySearchResult result{};
    const std::unique_ptr<char[]> response(new (std::nothrow) char[ResponseCapacity]);
    if (response) {
        const auto root = requestJson(url, response.get(), ResponseCapacity);
        const cJSON* matches = cJSON_GetObjectItemCaseSensitive(root.get(), "results");
        result.success = cJSON_IsObject(root.get()) &&
                         !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "error")) &&
                         (!matches || cJSON_IsArray(matches));
        if (result.success && matches) {
            for (const cJSON* item = matches->child; item && result.count < result.matches.size();
                 item = item->next) {
                if (parseCity(item, result.matches[result.count])) {
                    ++result.count;
                }
            }
        }
    }
    xQueueSend(cityReplies, &result, 0);
    vTaskDelete(nullptr);
}
}

namespace Weather {
void begin()
{
    Preferences storage;
    if (storage.begin(StorageNamespace, true)) {
        LocationSelection location{};
        if (loadRecord(storage, SelectionKey, location) && location.place <= CustomPlace &&
            (location.place != CustomPlace || validCity(location.city))) {
            selection = location;
            selectionSaved = true;
        }
        Snapshot stored{};
        PriorSnapshot prior{};
        Reading legacy{};
        if (loadRecord(storage, StorageKey, stored) &&
            validCurrent(stored.current) && validForecast(stored) &&
            (stored.current.place != CustomPlace || validCity(stored.city))) {
            cache = stored;
        } else if (loadRecord(storage, PriorStorageKey, prior) &&
                   prior.current.place < CustomPlace && validCurrent(prior.current)) {
            const Snapshot migrated{prior.current, prior.forecast, {}};
            if (validForecast(migrated)) {
                cache = migrated;
            }
        }
        if (!cache.current.downloadedUtc && loadRecord(storage, LegacyStorageKey, legacy) &&
            legacy.place < CustomPlace && validCurrent(legacy)) {
            cache.current = legacy;
        }
        if (cache.current.downloadedUtc) {
            printStatus("Restored");
        }
    }
    replies = xQueueCreate(1, sizeof(Snapshot));
    cityReplies = xQueueCreate(1, sizeof(CitySearchResult));
}

bool update(bool online)
{
    if (!replies) {
        return false;
    }
    if (inProgress) {
        Snapshot sample{};
        if (xQueueReceive(replies, &sample, 0) != pdTRUE) {
            return false;
        }
        inProgress = false;
        if (!matchesSelectedPlace(request.place, request.city)) {
            return false;
        }
        if (validCurrent(sample.current)) {
            Preferences storage;
            if (storage.begin(StorageNamespace) &&
                storage.putBytes(StorageKey, &sample, sizeof(sample)) == sizeof(sample)) {
                cache = sample;
                downloadedForGps = usesGps();
                printStatus("Downloaded");
                return true;
            }
            Serial.println("Weather | Save failed");
        }
        retryPending = true;
        lastFailure = millis();
        return false;
    }

    const time_t now = time(nullptr);
    if (!online || searchInProgress || now < EarliestUtc ||
        (retryPending && millis() - lastFailure < RetryMs)) {
        return false;
    }
    if ((!usesGps() || downloadedForGps) && cache.forecast.front().date &&
        matchesSelectedPlace(cache.current.place, cache.city) && now >= cache.current.downloadedUtc &&
        now - cache.current.downloadedUtc < RefreshSeconds) {
        return false;
    }
    request = {selection.place, 0, 0, {}};
    if (usesGps()) {
        const auto fix = Gps::reading();
        if (fix.state != Gps::State::Fixed) {
            return false;
        }
        request.latitudeE5 = fix.latitudeE5;
        request.longitudeE5 = fix.longitudeE5;
    } else if (selection.place == CustomPlace) {
        request.city = selection.city;
        request.latitudeE5 = selection.city.latitudeE5;
        request.longitudeE5 = selection.city.longitudeE5;
    }
    inProgress = xTaskCreate(download, "weather", 8192, nullptr, 1, nullptr) == pdPASS;
    retryPending = !inProgress;
    if (retryPending) {
        lastFailure = millis();
    }
    return false;
}

bool downloading()
{
    return inProgress || searchInProgress;
}

uint8_t presetCount()
{
    return GpsPlace;
}

const char* presetName(uint8_t place)
{
    return Places[place].name;
}

void useLegacyPlace(uint8_t place)
{
    if (!selectionSaved && place <= GpsPlace) {
        selection.place = place;
    }
}

const char* selectedPlaceName()
{
    return selection.place == CustomPlace ? selection.city.name : Places[selection.place].name;
}

const char* savedCityName()
{
    return validCity(selection.city) ? selection.city.name : nullptr;
}

bool selectPreset(uint8_t place)
{
    return place < GpsPlace && saveSelection({selection.city, place});
}

bool selectGps()
{
    return saveSelection({selection.city, GpsPlace});
}

bool selectSavedCity()
{
    return validCity(selection.city) && saveSelection({selection.city, CustomPlace});
}

bool saveCity(const City& city)
{
    return validCity(city) && saveSelection({city, CustomPlace});
}

bool startCitySearch(const char* query)
{
    const size_t length = strlen(query);
    if (!cityReplies || downloading() || length < 2 || length >= sizeof(cityQuery) ||
        time(nullptr) < EarliestUtc) {
        return false;
    }
    memcpy(cityQuery, query, length + 1);
    searchInProgress = xTaskCreate(searchCities, "city-search", 8192, nullptr, 1, nullptr) == pdPASS;
    return searchInProgress;
}

bool takeCitySearchResult(CitySearchResult& result)
{
    if (!searchInProgress || xQueueReceive(cityReplies, &result, 0) != pdTRUE) {
        return false;
    }
    searchInProgress = false;
    return true;
}

bool usesGps()
{
    return selection.place == GpsPlace;
}

const Snapshot& snapshot()
{
    return cache;
}

const char* snapshotPlaceName()
{
    return cache.current.place == CustomPlace ? cache.city.name : Places[cache.current.place].name;
}

const Reading* readingForSelectedPlace()
{
    return cache.current.downloadedUtc && matchesSelectedPlace(cache.current.place, cache.city)
               ? &cache.current : nullptr;
}

Condition condition(uint8_t code)
{
    switch (code) {
    case 0: return {"Clear", Icon::Clear};
    case 1: case 2: return {"Partly cloudy", Icon::PartlyCloudy};
    case 3: return {"Overcast", Icon::Cloud};
    case 45: case 48: return {"Fog", Icon::Fog};
    case 51: case 53: case 55: return {"Drizzle", Icon::Rain};
    case 56: case 57: return {"Freezing drizzle", Icon::Rain};
    case 61: case 63: case 65: return {"Rain", Icon::Rain};
    case 66: case 67: return {"Freezing rain", Icon::Rain};
    case 71: case 73: case 75: case 77: return {"Snow", Icon::Snow};
    case 80: case 81: case 82: return {"Rain showers", Icon::Rain};
    case 85: case 86: return {"Snow showers", Icon::Snow};
    case 95: case 96: case 97: case 99: return {"Thunderstorm", Icon::Thunder};
    default: return {"Unknown", Icon::Unknown};
    }
}

void printStatus(const char* label)
{
    if (cache.current.downloadedUtc) {
        Serial.printf("Weather | %s | %s | %.1f C | %s | UTC %lu\n", label,
                      snapshotPlaceName(), cache.current.temperatureTenths / 10.0,
                      condition(cache.current.code).label, static_cast<unsigned long>(cache.current.downloadedUtc));
        for (const auto& day : cache.forecast) {
            if (day.date) {
                Serial.printf("Forecast | %lu | %.1f/%.1f C | %s\n", static_cast<unsigned long>(day.date),
                              day.lowTenths / 10.0, day.highTenths / 10.0, condition(day.code).label);
            }
        }
    } else {
        Serial.printf("Weather | %s | No saved data | %s\n", label, selectedPlaceName());
    }
}

void printSource()
{
    const char* detail = "";
    if (usesGps()) {
        detail = Gps::reading().state == Gps::State::Fixed ? " | Fix ready" : " | Waiting for GPS fix";
    } else if (selection.place == CustomPlace) {
        detail = " | Saved city";
    }
    Serial.printf("Weather | Source | %s%s\n", selectedPlaceName(), detail);
}
}
