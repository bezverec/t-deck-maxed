#include "bluetooth_menu.h"

#include <Arduino.h>
#include <atomic>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_gap_ble_api.h>

#include "ble_results.h"
#include "keypad_layout.h"
#include "ui_layout.h"

namespace BluetoothMenu {
namespace {
constexpr int Rows = 5;
constexpr int Seconds = 6;
constexpr Ui::Rect Previous{12, 240, 66, 30};
constexpr Ui::Rect Next{162, 240, 66, 30};
constexpr Ui::Rect Back{12, 279, 72, 32};
constexpr Ui::Rect Main{92, 279, 136, 32};
enum class Event { Waiting, Ready, Complete, Failed, Stopped };
std::atomic<Event> event{Event::Waiting};
Ble::Results results;
bool enabled = false;
bool busy = false;
bool started = false;
bool redraw = false;
int first = 0;
uint32_t startMs = 0;
const char* status = "Off";
esp_ble_scan_params_t params{};

// Only the GAP task writes results while scanning. The UI reads them after
// the stack has shut down, with no display or SD access from callbacks.
void onGap(esp_gap_ble_cb_event_t kind, esp_ble_gap_cb_param_t* data)
{
    switch (kind) {
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
        event = data->scan_param_cmpl.status == ESP_BT_STATUS_SUCCESS ? Event::Ready : Event::Failed;
        break;
    case ESP_GAP_BLE_SCAN_START_COMPLETE_EVT:
        if (data->scan_start_cmpl.status != ESP_BT_STATUS_SUCCESS) event = Event::Failed;
        break;
    case ESP_GAP_BLE_SCAN_RESULT_EVT: {
        const auto& r = data->scan_rst;
        if (r.search_evt == ESP_GAP_SEARCH_INQ_RES_EVT) {
            results.add(r.bda, r.ble_addr_type, r.rssi, r.ble_adv, r.adv_data_len, r.scan_rsp_len);
        } else if (r.search_evt == ESP_GAP_SEARCH_INQ_CMPL_EVT) {
            event = Event::Complete;
        }
        break;
    }
    case ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT:
        event = Event::Stopped;
        break;
    default: break;
    }
}

bool stopRadio()
{
    if (started && event == Event::Waiting && esp_ble_gap_stop_scanning() == ESP_OK) {
        const uint32_t since = millis();
        while (event == Event::Waiting && millis() - since < 500) delay(5);
    }
    started = false;
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED && esp_bluedroid_disable() != ESP_OK) return false;
    if (esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_INITIALIZED && esp_bluedroid_deinit() != ESP_OK) return false;
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED && esp_bt_controller_disable() != ESP_OK) return false;
    if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED && esp_bt_controller_deinit() != ESP_OK) return false;
    return true;
}

void finish(const char* message, bool keep = false)
{
    if (!stopRadio()) {
        Serial.println("BLE | Radio shutdown failed");
        message = "Radio error. Restart device.";
        keep = false;
    }
    busy = false;
    if (keep) results.sort();
    else results = {};
    status = message;
    redraw = true;
    printStatus();
}

void scan()
{
    if (!enabled || busy) return;
    results = {};
    first = 0;
    event = Event::Waiting;
    busy = redraw = true;
    status = "Scanning for 6 seconds...";
    startMs = millis();
    esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    esp_err_t error = esp_bt_controller_init(&config);
    if (error == ESP_OK) error = esp_bt_controller_enable(ESP_BT_MODE_BLE);
    if (error == ESP_OK) error = esp_bluedroid_init();
    if (error == ESP_OK) error = esp_bluedroid_enable();
    if (error == ESP_OK) error = esp_ble_gap_register_callback(onGap);
    params.scan_type = BLE_SCAN_TYPE_ACTIVE;
    params.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
    params.scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL;
    params.scan_interval = 160;
    params.scan_window = 64;
    params.scan_duplicate = BLE_SCAN_DUPLICATE_ENABLE;
    if (error == ESP_OK) error = esp_ble_gap_set_scan_params(&params);
    if (error != ESP_OK) {
        Serial.printf("BLE | Setup failed: %s\n", esp_err_to_name(error));
        finish("Setup failed. Try again.");
    } else {
        printStatus();
    }
}
}

void open(bool allowed)
{
    event = Event::Waiting;
    enabled = allowed;
    status = enabled ? "Ready to scan" : "Off";
    first = 0;
    redraw = true;
    printStatus();
}

void close()
{
    if (busy) finish("Cancelled");
    results = {};
    first = 0;
    redraw = false;
}

bool update()
{
    if (busy) {
        const Event current = event.load();
        if (current == Event::Ready) {
            event = Event::Waiting;
            started = esp_ble_gap_start_scanning(Seconds) == ESP_OK;
            if (!started) finish("Could not start scan.");
        } else if (current == Event::Complete) {
            finish("Scan complete", true);
        } else if (current == Event::Failed || millis() - startMs > (Seconds + 5) * 1000U) {
            finish("Scan failed. Try again.");
        }
    }
    const bool changed = redraw;
    redraw = false;
    return changed;
}

Action handleKey(char key)
{
    if (key == Keypad::Delete || key == 27) return Action::Home;
    if (key == 'g') return Action::Settings;
    if (key == Keypad::Enter || key == 's') {
        if (!enabled) return Action::Settings;
        if (busy) finish("Cancelled");
        else scan();
    } else if (!busy && (key == 'p' || key == 'q')) {
        const int next = first + (key == 'p' ? Rows : -Rows);
        if (next >= 0 && next < results.count) {
            first = next;
            redraw = true;
            printStatus();
        }
    }
    return Action::None;
}

Action handleTap(int x, int y)
{
    if (Back.contains(x, y)) return Action::Home;
    if (Main.contains(x, y)) return handleKey(Keypad::Enter);
    if (Previous.contains(x, y)) return handleKey('q');
    if (Next.contains(x, y)) return handleKey('p');
    return Action::None;
}

void draw(Adafruit_GFX& display)
{
    display.setTextSize(1);
    display.setCursor(12, 47);
    display.print("BLE  ");
    display.print(status);
    if (!busy && results.count) {
        display.printf("   %d%s found", results.count, results.limited ? "+" : "");
        for (int i = first; i < first + Rows && i < results.count; ++i) {
            const auto& d = results.devices[i];
            const int y = 64 + (i - first) * 34;
            display.drawFastHLine(12, y, 216, GxEPD_BLACK);
            display.setCursor(14, y + 6);
            display.print(d.name[0] ? d.name : "Unnamed");
            display.setCursor(14, y + 18);
            const auto* a = d.address;
            display.printf("%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
            display.setCursor(168, y + 18);
            display.printf("%4d dBm", d.rssi);
            for (int bar = 0; bar < 4; ++bar) {
                const int h = 3 + bar * 2;
                if (d.rssi >= -100 + 15 * bar) display.fillRect(196 + bar * 7, y + 14 - h, 5, h, GxEPD_BLACK);
            }
        }
        if (first) Ui::button(display, Previous, "Q Prev");
        if (first + Rows < results.count) Ui::button(display, Next, "P Next");
        display.setCursor(110, 251);
        display.printf("%d/%d", first / Rows + 1, (results.count + Rows - 1) / Rows);
    } else {
        display.setCursor(12, 120);
        display.print(!enabled ? "Bluetooth is off." : busy ? "Looking for nearby devices..." :
                      event == Event::Complete ? "No BLE devices found." : "Scan for nearby BLE devices.");
        display.setCursor(12, 142);
        display.print(!enabled ? "Enable Bluetooth in Settings." : "No pairing or connections.");
    }
    Ui::button(display, Back, "Del Back");
    Ui::button(display, Main, !enabled ? "Enter Settings" : busy ? "Enter Cancel" : "Enter Scan");
}

void printStatus()
{
    Serial.printf("BLE | %s | Radio: %s | Devices: %d | Page: %d\n", status,
                  esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED ? "On" : "Off",
                  busy ? 0 : results.count, first / Rows + 1);
}
}
