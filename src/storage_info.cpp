#include "storage_info.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <SD.h>
#include <esp_ota_ops.h>
#include <nvs.h>
#include <sys/stat.h>

#include "battery_csv.h"
#include "card_recordings.h"
#include "organizer_store.h"
#include "ui_layout.h"

namespace StorageInfo {
namespace {
struct Usage {
    uint64_t total = 0;
    uint64_t used = 0;
    bool valid() const { return total && used <= total; }
};
Usage card, organizer, settings, app;
uint32_t flashBytes;
long logBytes;
long logRows;
bool backup;

void formatSize(char* text, size_t size, uint64_t bytes)
{
    static const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    unsigned i = 0;
    uint64_t divisor = 1;
    while (i < 4 && bytes >= divisor * 1024) {
        ++i;
        divisor *= 1024;
    }
    const unsigned tenths = (bytes * 10 + divisor / 2) / divisor;
    if (tenths % 10) snprintf(text, size, "%u.%u %s", tenths / 10, tenths % 10, units[i]);
    else snprintf(text, size, "%u %s", tenths / 10, units[i]);
}

void drawUsage(Adafruit_GFX& display, int y, const char* name, Usage value, bool entries = false)
{
    display.setCursor(12, y);
    display.print(name);
    if (!value.valid()) {
        display.setCursor(12, y + 15);
        display.print("Unavailable");
        return;
    }
    char total[16], used[16], free[16];
    if (entries) {
        snprintf(total, sizeof(total), "%u entries", unsigned(value.total));
        snprintf(used, sizeof(used), "%u", unsigned(value.used));
        snprintf(free, sizeof(free), "%u", unsigned(value.total - value.used));
    } else {
        formatSize(total, sizeof(total), value.total);
        formatSize(used, sizeof(used), value.used);
        formatSize(free, sizeof(free), value.total - value.used);
    }
    const unsigned percent = value.used * 100 / value.total;
    display.setCursor(228 - strlen(total) * 6, y);
    display.print(total);
    display.drawRect(12, y + 12, 180, 9, GxEPD_BLACK);
    const int width = value.used * 176 / value.total;
    if (value.used) display.fillRect(14, y + 14, width ? width : 1, 5, GxEPD_BLACK);
    display.setCursor(204, y + 13);
    if (value.used && !percent) display.print(" <1%");
    else display.printf("%3u%%", percent);
    display.setCursor(12, y + 26);
    display.printf("Used %s", used);
    display.setCursor(124, y + 26);
    display.printf("Free %s", free);
}

void reportUsage(const char* name, Usage value)
{
    if (!value.valid()) Serial.printf("Storage | %s | Unavailable\n", name);
    else Serial.printf("Storage | %s | Total %llu | Used %llu | Free %llu\n",
                       name, value.total, value.used, value.total - value.used);
}
}

void refresh()
{
    // Read the filesystems once, outside the e-paper drawing loop.
    card = {};
    organizer = {};
    settings = {};
    logBytes = logRows = -1;
    backup = false;
    if (CardRecordings::mount()) {
        card.total = SD.totalBytes();
        card.used = SD.usedBytes();
        struct stat info{};
        if (stat(BatteryHistory::Path, &info) == 0) {
            logBytes = info.st_size;
            BatteryHistory::Csv log;
            if (!log.openLog(false)) logRows = log.latest() - log.oldest() + 1;
        }
        backup = stat(BatteryHistory::BackupPath, &info) == 0;
    }
    if (OrganizerStore::ready()) {
        organizer.total = LittleFS.totalBytes();
        organizer.used = LittleFS.usedBytes();
    }
    nvs_stats_t stats{};
    if (nvs_get_stats(nullptr, &stats) == ESP_OK) {
        settings.total = stats.total_entries;
        settings.used = stats.used_entries;
    }
    flashBytes = ESP.getFlashChipSize();
    const auto* running = esp_ota_get_running_partition();
    if (running && !app.total) {
        app.used = ESP.getSketchSize();
        if (app.used) app.total = running->size;
    }
    report();
}

void report()
{
    reportUsage("microSD bytes", card);
    reportUsage("Organizer bytes", organizer);
    reportUsage("NVS entries", settings);
    reportUsage("App slot bytes", app);
    Serial.printf("Storage | Flash %u | Battery CSV %ld | Rows %ld/%u | Backup %s\n",
                  flashBytes, logBytes, logRows, BatteryHistory::MaxSamples, backup ? "yes" : "no");
}

void draw(Adafruit_GFX& display)
{
    display.setTextSize(1);
    drawUsage(display, 47, "microSD", card);
    display.setCursor(12, 87);
    if (logBytes >= 0) {
        char size[16];
        formatSize(size, sizeof(size), logBytes);
        if (logRows >= 0) display.printf("Battery log %ld/%u  %s", logRows, BatteryHistory::MaxSamples, size);
        else display.printf("Check battery.csv  %s", size);
    } else {
        display.print(card.valid() ? "No battery log" : "Check card in Files > Rescan");
    }
    display.drawFastHLine(12, 103, 216, GxEPD_BLACK);
    display.setCursor(12, 111);
    display.printf("Internal flash    %u MiB", flashBytes / (1024U * 1024U));
    drawUsage(display, 130, "Organizer", organizer);
    drawUsage(display, 178, "Settings (NVS)", settings, true);
    drawUsage(display, 226, "Firmware slot", app);
}
}
