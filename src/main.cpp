#include <Adafruit_TCA8418.h>
#include <Arduino.h>
#include <GxEPD2_BW.h>
#include <RadioLib.h>
#include <SPI.h>
#include <Wire.h>

#include "audio_menu.h"
#include "board_io.h"
#include "board_pins.h"
#include "card_recordings.h"
#include "device_clock.h"
#include "device_settings.h"
#include "gps_status.h"
#include "ntp_menu.h"
#include "power_status.h"
#include "touch_buttons.h"
#include "ui_layout.h"
#include "wifi_menu.h"

namespace {
GxEPD2_BW<GxEPD2_310_GDEQ031T10, GxEPD2_310_GDEQ031T10::HEIGHT> display(
    GxEPD2_310_GDEQ031T10(Board::DisplayCs, Board::DisplayDc,
                        Board::DisplayReset, Board::DisplayBusy));
Adafruit_TCA8418 keypad;
// The display, radio and SD slot share SPI. The application owns the bus.
Module radioModule(Board::RadioCs, Board::RadioIrq, Board::RadioReset, Board::RadioBusy,
                   SPI);
SX1262 radio(&radioModule);
bool keypadReady = false;
bool modemRailEnabled = false;
uint64_t heldShiftKeys = 0;
WifiMenu wifi;
DeviceSettings settings;
NtpMenu ntpMenu;
AudioMenu audio;
enum class Screen { Home, Wifi, Diagnostics, Settings, Ntp, Audio };
enum class InputSource { Keyboard, Touch, Bezel, Usb };
Screen screen = Screen::Home;
int selectedApp = 0;
bool fullRedraw = true;
bool redraw = true;
bool headerRedraw = true;
bool homeClockRedraw = false;
uint8_t partialRefreshes = 0;
uint32_t lastDraw = 0;
WifiMenu::Page displayedPage = WifiMenu::Page::Scanning;

constexpr int HeaderHeight = 40;
constexpr int HomeClockTop = 272;
constexpr int HomeClockHeight = 28;
constexpr char FirmwareVersion[] = "v00.06.00";
constexpr Ui::Rect HomeButton{8, 4, 30, 30};
constexpr Ui::Rect RefreshButton{12, 246, 216, 34};
constexpr Screen Apps[] = {Screen::Wifi, Screen::Settings, Screen::Diagnostics, Screen::Audio};
constexpr int AppCount = sizeof(Apps) / sizeof(Apps[0]);
constexpr int BezelButtonCount = 3;
constexpr uint32_t PowerReadIntervalMs = 5000;
constexpr uint32_t GpsRefreshIntervalMs = 5000;
PowerStatus power;
uint32_t lastPowerRead = 0;
const char* displayedWifiLabel = "";

struct Status {
    String modem = "Not checked";
    String sim = "-";
    String lte = "-";
    String lora = "Not checked";
};

Status diagnostics;
Gps::Reading displayedGps{Gps::State::Starting, 0, 0, 0};
uint32_t lastGpsRefresh = 0;
DeviceClock::Reading displayedClock{};
uint32_t lastClockRead = 0;

struct AtReply {
    bool ok = false;
    String value;
    String error;
};

AtReply queryModem(const char* command, uint32_t timeoutMs, const char* prefix = nullptr)
{
    AtReply reply;
    String line;
    line.reserve(96);
    for (int pending = Serial1.available(); pending > 0; --pending) {
        Serial1.read();
    }
    Serial1.print(command);
    Serial1.write('\r');

    const uint32_t started = millis();
    bool overflow = false;
    while (millis() - started < timeoutMs) {
        Gps::update();
        const int byte = Serial1.read();
        if (byte < 0) {
            delay(2);
            continue;
        }
        if (byte != '\r' && byte != '\n') {
            if (line.length() < 96) {
                line += static_cast<char>(byte);
            } else {
                overflow = true;
            }
            continue;
        }
        if (!overflow && line.length()) {
            line.trim();
            if (line == "OK") {
                reply.ok = true;
                break;
            }
            if (line == "ERROR" || line.startsWith("+CME ERROR:")) {
                reply.error = line;
                break;
            }
            if (prefix && line.startsWith(prefix)) {
                reply.value = line.substring(strlen(prefix));
                reply.value.trim();
            }
        }
        line = "";
        overflow = false;
    }
    Serial.printf("%s -> %s %s\n", command,
                  reply.ok ? "OK" : (reply.error.length() ? reply.error.c_str() : "timeout"),
                  reply.ok ? reply.value.c_str() : "");
    return reply;
}

bool probeModem()
{
    if (!modemRailEnabled) {
        modemRailEnabled = BoardIO::setExpanderOutput(Board::ModemPowerKey, false) &&
                           BoardIO::setExpanderOutput(Board::ModemPower, true);
        if (!modemRailEnabled) {
            return false;
        }
        delay(1500);
    }

    // A warm ESP32 reset can leave the modem running.
    if (queryModem("AT", 1200).ok) {
        return true;
    }
    if (!BoardIO::writeExpanderPin(Board::ModemPowerKey, true)) {
        return false;
    }
    delay(1100);
    if (!BoardIO::writeExpanderPin(Board::ModemPowerKey, false)) {
        modemRailEnabled = false;
        return false;
    }
    delay(500);
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (queryModem("AT", 1000).ok) {
            return true;
        }
    }
    return false;
}

const char* lteRegistration(int code)
{
    switch (code) {
    case 0: return "Not registered";
    case 1: return "Registered (home)";
    case 2: return "Searching";
    case 3: return "Registration denied";
    case 4: return "Unknown";
    case 5: return "Registered (roaming)";
    case 6: return "SMS only (home)";
    case 7: return "SMS only (roaming)";
    case 8: return "Emergency only";
    default: return "Unknown";
    }
}

void checkModem(Status& status)
{
    if (!probeModem()) {
        status.modem = modemRailEnabled ? "No AT reply" : "Power control failed";
        return;
    }
    status.modem = "AT OK";

    queryModem("AT+CMEE=1", 1500);
    const AtReply sim = queryModem("AT+CPIN?", 9000, "+CPIN:");
    if (!sim.ok || sim.value.isEmpty()) {
        String error = sim.error;
        error.toUpperCase();
        const bool noSim = error == "+CME ERROR: 10" || error == "+CME ERROR:10" ||
                           error == "+CME ERROR: SIM NOT INSERTED";
        status.sim = noSim ? "Not inserted" : "Unavailable";
        status.lte = noSim ? "SIM required" : "SIM status unavailable";
        return;
    }
    status.sim = sim.value;
    if (sim.value != "READY") {
        status.lte = "Waiting for SIM";
        return;
    }

    const AtReply network = queryModem("AT+CEREG?", 9000, "+CEREG:");
    int mode;
    int registration;
    if (network.ok && sscanf(network.value.c_str(), "%d , %d", &mode, &registration) == 2) {
        status.lte = lteRegistration(registration);
        return;
    }
    status.lte = "Registration unavailable";
}

void startSharedSpi()
{
    const int chipSelects[] = {Board::DisplayCs, Board::RadioCs, Board::SdCs};
    for (const int pin : chipSelects) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, HIGH);
    }
    SPI.begin(Board::SpiClock, Board::SpiMiso, Board::SpiMosi);
}

String checkLoRa()
{
    if (!BoardIO::setExpanderOutput(Board::RadioAntenna, true) ||
        !BoardIO::setExpanderOutput(Board::RadioPower, true)) {
        return "Power control failed";
    }
    delay(10);
    // Match the TCXO voltage used by LILYGO's factory firmware.
    constexpr float frequencyMHz = 868.0;
    constexpr float tcxoVoltage = 2.4;
    const int16_t result = radio.begin(frequencyMHz, 125.0, 9, 7,
                                      RADIOLIB_SX126X_SYNC_WORD_PRIVATE, 10, 8, tcxoVoltage);
    if (result == RADIOLIB_ERR_NONE) {
        radio.sleep();
    }
    BoardIO::writeExpanderPin(Board::RadioPower, false);
    if (result == RADIOLIB_ERR_NONE) {
        return "SX1262 OK (local test)";
    }
    return "SX1262 error " + String(result);
}

void drawLine(int y, const String& value)
{
    display.setCursor(12, y);
    display.print(value);
}

void drawSplash()
{
    const auto center = [](int y, const char* text, int scale) {
        display.setTextSize(scale);
        const int textWidth = static_cast<int>(strlen(text)) * 6 * scale;
        display.setCursor((display.width() - textWidth) / 2, y);
        display.print(text);
    };

    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        center(91, "T-Deck", 2);
        const int left = (display.width() - 166) / 2;
        display.fillRoundRect(left, 117, 166, 52, 4, GxEPD_BLACK);
        display.setTextColor(GxEPD_WHITE);
        center(128, "MAXed", 4);
        display.setTextColor(GxEPD_BLACK);
        center(191, FirmwareVersion, 2);
    } while (display.nextPage());
    display.powerOff();
}

const char* wifiLabel()
{
    switch (wifi.page()) {
    case WifiMenu::Page::Connected: return "WiFi online";
    case WifiMenu::Page::Connecting: return "WiFi joining";
    case WifiMenu::Page::Scanning: return "WiFi scan";
    default: return "WiFi offline";
    }
}

const char* chargeLabel()
{
    switch (power.charge) {
    case ChargeState::Battery: return "On batt";
    case ChargeState::External: return "USB idle";
    case ChargeState::Charging: return "Charging";
    case ChargeState::Complete: return "Charged";
    case ChargeState::Unknown: return "Power ?";
    }
    return "Power ?";
}

void updateStatusBar(bool readPowerNow = false)
{
    const char* label = wifiLabel();
    if (strcmp(displayedWifiLabel, label) != 0) {
        displayedWifiLabel = label;
        headerRedraw = true;
    }
    if (readPowerNow || millis() - lastPowerRead >= PowerReadIntervalMs) {
        lastPowerRead = millis();
        const PowerStatus sample = readPowerStatus();
        headerRedraw |= power.batteryPercent != sample.batteryPercent || power.charge != sample.charge;
        power = sample;
    }
}

void batteryLabel(char* text, size_t size)
{
    if (power.batteryPercent < 0) {
        snprintf(text, size, "--%%");
    } else {
        snprintf(text, size, "%d%%", power.batteryPercent);
    }
}

void printStatusBar()
{
    char battery[6];
    batteryLabel(battery, sizeof(battery));
    const char* charger = "unavailable";
    if (power.chargerAddress == Board::Sy6970Address) {
        charger = "SY6970";
    } else if (power.chargerAddress == Board::Bq25896Address) {
        charger = "BQ25896";
    }
    Serial.printf("Status bar | Battery: %s | Power: %s | %s | Charger: %s\n",
                  battery, chargeLabel(), wifiLabel(), charger);
}

const char* screenName(Screen page)
{
    switch (page) {
    case Screen::Home: return "Home";
    case Screen::Wifi: return "Wi-Fi";
    case Screen::Diagnostics: return "Diagnostics";
    case Screen::Settings: return "Settings";
    case Screen::Ntp: return "NTP servers";
    case Screen::Audio: return "Audio";
    }
    return "";
}

void drawHeader()
{
    if (screen == Screen::Home) {
        display.setTextSize(2);
        drawLine(12, screenName(screen));
    } else {
        display.drawRoundRect(HomeButton.x, HomeButton.y, HomeButton.width,
                              HomeButton.height, 3, GxEPD_BLACK);
        display.drawTriangle(15, 19, 23, 12, 31, 19, GxEPD_BLACK);
        display.drawRect(17, 19, 13, 9, GxEPD_BLACK);
        const bool compact = screen == Screen::Diagnostics || screen == Screen::Ntp;
        display.setTextSize(compact ? 1 : 2);
        display.setCursor(44, compact ? 16 : 12);
        display.print(screenName(screen));
    }
    display.setTextSize(1);
    char battery[6];
    char powerText[24];
    batteryLabel(battery, sizeof(battery));
    snprintf(powerText, sizeof(powerText), "%s %s", battery, chargeLabel());
    const int right = display.width() - 12;
    display.setCursor(right - 6 * strlen(displayedWifiLabel), 9);
    display.print(displayedWifiLabel);
    display.setCursor(right - 6 * strlen(powerText), 22);
    display.print(powerText);
    display.drawFastHLine(12, 35, display.width() - 24, GxEPD_BLACK);
}

Ui::Rect appCard(int index)
{
    return {12, 48 + index * 55, 216, 46};
}

void drawAppIcon(Screen app, int x, int y)
{
    switch (app) {
    case Screen::Wifi:
        display.drawLine(x - 15, y - 4, x, y - 12, GxEPD_BLACK);
        display.drawLine(x, y - 12, x + 15, y - 4, GxEPD_BLACK);
        display.drawLine(x - 9, y + 1, x, y - 4, GxEPD_BLACK);
        display.drawLine(x, y - 4, x + 9, y + 1, GxEPD_BLACK);
        display.fillCircle(x, y + 7, 2, GxEPD_BLACK);
        break;
    case Screen::Settings:
        for (int row = 0; row < 3; ++row) {
            const int tickY = y - 10 + row * 10;
            display.drawFastHLine(x - 14, tickY, 29, GxEPD_BLACK);
            display.fillCircle(x - 8 + (row * 11) % 17, tickY, 3, GxEPD_BLACK);
        }
        break;
    case Screen::Diagnostics:
        display.drawRoundRect(x - 16, y - 13, 33, 25, 3, GxEPD_BLACK);
        display.drawFastHLine(x - 12, y, 7, GxEPD_BLACK);
        display.drawLine(x - 5, y, x - 1, y - 7, GxEPD_BLACK);
        display.drawLine(x - 1, y - 7, x + 3, y + 6, GxEPD_BLACK);
        display.drawLine(x + 3, y + 6, x + 7, y, GxEPD_BLACK);
        display.drawFastHLine(x + 7, y, 6, GxEPD_BLACK);
        break;
    case Screen::Audio:
        display.fillRect(x - 13, y - 5, 6, 11, GxEPD_BLACK);
        display.fillTriangle(x - 9, y - 5, x + 1, y - 12, x + 1, y + 12, GxEPD_BLACK);
        display.fillTriangle(x - 9, y - 5, x - 9, y + 5, x + 1, y + 12, GxEPD_BLACK);
        display.drawLine(x + 5, y - 5, x + 9, y, GxEPD_BLACK);
        display.drawLine(x + 9, y, x + 5, y + 5, GxEPD_BLACK);
        display.drawLine(x + 9, y - 9, x + 15, y, GxEPD_BLACK);
        display.drawLine(x + 15, y, x + 9, y + 9, GxEPD_BLACK);
        break;
    case Screen::Home:
    case Screen::Ntp:
        break;
    }
}

void drawHomeClock()
{
    display.setTextSize(2);
    drawLine(278, displayedClock.time);
    display.setTextSize(1);
    display.setCursor(84, 279);
    if (displayedClock.source == DeviceClock::Source::Unsynced) {
        display.print("Waiting for time sync");
    } else {
        display.printf("%s  %s", displayedClock.date, displayedClock.zone);
    }
}

void drawHome()
{
    for (int i = 0; i < AppCount; ++i) {
        const Ui::Rect card = appCard(i);
        display.drawRoundRect(card.x, card.y, card.width, card.height, 5, GxEPD_BLACK);
        if (i == selectedApp) {
            display.drawRoundRect(card.x + 3, card.y + 3, card.width - 6, card.height - 6,
                                  3, GxEPD_BLACK);
        }
        drawAppIcon(Apps[i], card.x + 27, card.y + card.height / 2);
        display.setTextSize(2);
        display.setCursor(card.x + 53, card.y + (card.height - 16) / 2);
        display.print(screenName(Apps[i]));
    }
    drawHomeClock();
    drawLine(305, keypadReady ? "W/S Move   Enter Open" : "Tap an icon to open");
}

void drawDiagnostics()
{
    display.setTextSize(1);
    drawLine(53, "A7682E: " + diagnostics.modem);
    drawLine(70, "SIM: " + diagnostics.sim);
    drawLine(87, "LTE: " + diagnostics.lte);
    drawLine(112, "LoRa: " + diagnostics.lora);
    display.drawFastHLine(12, 135, display.width() - 24, GxEPD_BLACK);
    drawLine(149, String("GPS: ") + Gps::label(displayedGps.state));
    if (displayedGps.state == Gps::State::Acquiring || displayedGps.state == Gps::State::Fixed) {
        drawLine(169, "Satellites used: " + String(displayedGps.satellites));
    } else {
        drawLine(169, "Satellites used: --");
    }
    if (displayedGps.state == Gps::State::Fixed) {
        display.setCursor(12, 194);
        display.printf("Latitude:   %.5f", displayedGps.latitudeE5 / 100000.0);
        display.setCursor(12, 212);
        display.printf("Longitude:  %.5f", displayedGps.longitudeE5 / 100000.0);
    }
    drawLine(232, String("Time: ") + DeviceClock::sourceLabel(displayedClock.source));
    Ui::button(display, RefreshButton, "Run tests");
    drawLine(287, CardRecordings::mounted() ? "microSD: Mounted" : "microSD: Card unavailable");
    drawLine(305, "R Run tests   H Home");
}

void renderIfNeeded()
{
    const bool drawClock = screen == Screen::Home && homeClockRedraw;
    if ((!redraw && !headerRedraw && !drawClock) || (!fullRedraw && millis() - lastDraw < 90)) {
        return;
    }

    const bool wholeScreen = fullRedraw || partialRefreshes >= 12;
    const bool drawScreenBody = wholeScreen || redraw || (drawClock && headerRedraw);
    const bool drawScreenHeader = wholeScreen || headerRedraw;
    if (wholeScreen) {
        display.setFullWindow();
        partialRefreshes = 0;
    } else {
        const int top = drawScreenHeader ? 0 : (drawScreenBody ? HeaderHeight : HomeClockTop);
        const int bottom = drawScreenBody ? display.height() :
                           drawClock ? HomeClockTop + HomeClockHeight : HeaderHeight;
        display.setPartialWindow(0, top, display.width(), bottom - top);
        ++partialRefreshes;
    }
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        if (drawScreenHeader) {
            drawHeader();
        }
        if (drawScreenBody) {
            switch (screen) {
            case Screen::Home: drawHome(); break;
            case Screen::Wifi: wifi.draw(display); break;
            case Screen::Diagnostics: drawDiagnostics(); break;
            case Screen::Settings: settings.draw(display); break;
            case Screen::Ntp: ntpMenu.draw(display); break;
            case Screen::Audio: audio.draw(display); break;
            }
        } else if (drawClock) {
            drawHomeClock();
        }
    } while (display.nextPage());
    display.powerOff();
    if (headerRedraw) {
        printStatusBar();
    }
    lastDraw = millis();
    displayedPage = wifi.page();
    fullRedraw = false;
    redraw = false;
    headerRedraw = false;
    homeClockRedraw = false;
}

void updateClockDisplay(bool force = false)
{
    if (!force && millis() - lastClockRead < 500) {
        return;
    }
    lastClockRead = millis();
    const auto clock = DeviceClock::reading();
    const bool sourceChanged = clock.source != displayedClock.source;
    if (screen == Screen::Home) {
        homeClockRedraw |= sourceChanged || strcmp(clock.time, displayedClock.time) != 0 ||
                           strcmp(clock.date, displayedClock.date) != 0 ||
                           strcmp(clock.zone, displayedClock.zone) != 0;
    } else if (screen == Screen::Diagnostics) {
        redraw |= sourceChanged;
    }
    displayedClock = clock;
}

void updateGpsDiagnostics()
{
    const Gps::Reading gps = Gps::reading();
    const bool valuesChanged = gps.satellites != displayedGps.satellites ||
                               gps.latitudeE5 != displayedGps.latitudeE5 ||
                               gps.longitudeE5 != displayedGps.longitudeE5;
    if (gps.state != displayedGps.state ||
        (valuesChanged && millis() - lastGpsRefresh >= GpsRefreshIntervalMs)) {
        displayedGps = gps;
        lastGpsRefresh = millis();
        redraw = true;
    }
}

void refreshDiagnostics()
{
    Status status;
    checkModem(status);
    status.lora = checkLoRa();
    diagnostics = status;
    Serial.printf("Diagnostics | A7682E: %s | LTE: %s | LoRa: %s | Keypad: %s | Display: %dx%d\n",
                  status.modem.c_str(), status.lte.c_str(), status.lora.c_str(),
                  keypadReady ? "OK" : "unavailable", display.width(), display.height());
    if (screen == Screen::Diagnostics) {
        redraw = true;
    }
}

void showScreen(Screen next, InputSource source)
{
    if (next == screen || (screen == Screen::Settings && !settings.handleKey(Keypad::Delete))) {
        return;
    }
    if (screen == Screen::Audio) {
        audio.close();
    }
    if (next == Screen::Settings) {
        settings.open();
    } else if (next == Screen::Ntp) {
        ntpMenu.open();
    } else if (next == Screen::Audio) {
        audio.open();
    } else if (next == Screen::Diagnostics) {
        displayedGps = Gps::reading();
        lastGpsRefresh = millis();
    }
    screen = next;
    updateClockDisplay(true);
    fullRedraw = redraw = true;
    const char* sources[] = {"keyboard", "touch", "bezel", "USB"};
    Serial.printf("UI | %s via %s\n", screenName(screen), sources[static_cast<int>(source)]);
}

void handleKey(Keypad::Key key, InputSource source)
{
    const char ch = key.normal;
    if (ch == 'h' && !(screen == Screen::Wifi && wifi.page() == WifiMenu::Page::Password) &&
        !(screen == Screen::Ntp && ntpMenu.editing())) {
        showScreen(Screen::Home, source);
        return;
    }
    if (screen == Screen::Ntp) {
        if (ntpMenu.handleKey(key, heldShiftKeys != 0)) {
            showScreen(Screen::Settings, source);
        }
        return;
    }
    if (screen == Screen::Audio) {
        audio.handleKey(ch);
        return;
    }
    if (screen == Screen::Home) {
        if (ch == Keypad::Enter) {
            showScreen(Apps[selectedApp], source);
        } else if (ch == 'w' && selectedApp > 0) {
            --selectedApp;
            redraw = true;
        } else if (ch == 's' && selectedApp + 1 < AppCount) {
            ++selectedApp;
            redraw = true;
        } else if (ch == 'g') {
            showScreen(Screen::Settings, source);
        } else if (ch == 'd') {
            showScreen(Screen::Diagnostics, source);
        } else if (ch == 'u') {
            showScreen(Screen::Audio, source);
        }
        return;
    }
    if (screen == Screen::Settings) {
        if (ch == Keypad::Delete) {
            showScreen(Screen::Home, source);
        } else if (ch == Keypad::Enter && settings.ntpSelected()) {
            showScreen(Screen::Ntp, source);
        } else {
            settings.handleKey(ch);
        }
        return;
    }
    if (screen == Screen::Diagnostics) {
        if (ch == Keypad::Enter || ch == Keypad::Delete) {
            showScreen(Screen::Home, source);
        } else if (ch == 'r') {
            refreshDiagnostics();
        }
        return;
    }
    const bool wifiMenu = wifi.page() == WifiMenu::Page::Networks ||
                          wifi.page() == WifiMenu::Page::Connected;
    if (wifiMenu && ch == 'd') {
        showScreen(Screen::Diagnostics, source);
    } else if (wifiMenu && ch == 'g') {
        showScreen(Screen::Settings, source);
    } else {
        wifi.handleKey(key, heldShiftKeys != 0);
    }
}

void handleTouch()
{
    const TouchInput::Events touch = TouchInput::read();
    if (touch.buttons) {
        for (int id = 0; id < BezelButtonCount; ++id) {
            if (touch.buttons & (1U << id)) {
                Serial.printf("Touch button %d pressed.\n", id + 1);
                showScreen(Apps[id], InputSource::Bezel);
            }
        }
        return;
    }
    if (touch.x < 0 || touch.x >= display.width() || touch.y < 0 || touch.y >= display.height()) {
        return;
    }
    if (screen != Screen::Home && HomeButton.contains(touch.x, touch.y)) {
        showScreen(Screen::Home, InputSource::Touch);
        return;
    }
    switch (screen) {
    case Screen::Home:
        for (int i = 0; i < AppCount; ++i) {
            if (appCard(i).contains(touch.x, touch.y)) {
                selectedApp = i;
                showScreen(Apps[i], InputSource::Touch);
                break;
            }
        }
        break;
    case Screen::Wifi: wifi.handleTap(touch.x, touch.y); break;
    case Screen::Settings:
        if (settings.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Ntp, InputSource::Touch);
        }
        break;
    case Screen::Ntp:
        if (ntpMenu.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Settings, InputSource::Touch);
        }
        break;
    case Screen::Audio: audio.handleTap(touch.x, touch.y); break;
    case Screen::Diagnostics:
        if (RefreshButton.contains(touch.x, touch.y)) {
            refreshDiagnostics();
        }
        break;
    }
}

void pollInputs()
{
    if (keypadReady) {
        // The controller has a ten-event FIFO. Bit 7 is set on key-down.
        for (uint8_t pending = min(keypad.available(), uint8_t{10}); pending > 0; --pending) {
            const uint8_t event = keypad.getEvent();
            const uint8_t index = event & 0x7F;
            const Keypad::Key key = Keypad::decode(index);
            if (key.normal == Keypad::Shift) {
                const uint64_t bit = uint64_t{1} << index;
                heldShiftKeys = (event & 0x80) ? heldShiftKeys | bit : heldShiftKeys & ~bit;
            } else if ((event & 0x80) && key.normal != 0) {
                handleKey(key, InputSource::Keyboard);
            }
        }
    }
    while (Serial.available()) {
        const int ch = tolower(Serial.read());
        if (screen == Screen::Ntp && ntpMenu.editing()) {
            if (ch > 0) {
                handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        } else if (ch == 'r') {
            if (wifi.page() == WifiMenu::Page::Networks) {
                wifi.startScan();
            }
            refreshDiagnostics();
        } else if (ch == 'i') {
            wifi.printStatus();
        } else if (ch == 'n') {
            Gps::printStatus();
        } else if (ch == 't') {
            DeviceClock::printStatus();
        } else if (ch == 'x') {
            audio.printStatus();
        } else if (ch == 'y') {
            CardRecordings::printStatus();
        } else if (screen == Screen::Audio &&
                   (ch == 'e' || ch == 'a' || ch == 'd' || ch == 'l' || ch == 'o' ||
                    ch == 's' || ch == 'w' || ch == '\n' || ch == '\b' || ch == 127)) {
            audio.handleKey(ch == 127 ? Keypad::Delete : static_cast<char>(ch));
        } else if (ch == 'b') {
            updateStatusBar(true);
            printStatusBar();
        } else if (ch == 'p') {
            settings.printStatus();
        } else if (screen == Screen::Home || screen == Screen::Settings || screen == Screen::Ntp) {
            if (ch == 'h' || ch == 'g' || ch == 'd' || ch == 'u' || ch == 'w' || ch == 's' ||
                ch == 'a' || ch == '\n' || ch == '\b' || ch == 127) {
                handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        } else if (ch == 'h' || ch == 'g' || ch == 'd') {
            if (screen != Screen::Wifi || wifi.page() != WifiMenu::Page::Password) {
                handleKey({static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        }
    }
}
}

void setup()
{
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0);
    Serial1.begin(115200, SERIAL_8N1, Board::ModemRx, Board::ModemTx);
    Wire.begin(Board::I2cSda, Board::I2cScl);
    Gps::begin();
    BoardIO::setExpanderOutput(Board::KeypadReset, true);
    delay(10);
    keypadReady = keypad.begin(Board::KeypadAddress, &Wire) &&
                  keypad.matrix(Board::KeypadRows, Board::KeypadColumns);
    if (keypadReady) {
        keypad.flush();
    }

    settings.begin();
    DeviceClock::begin();
    audio.begin();
    TouchInput::begin();
    startSharedSpi();
    CardRecordings::mount();
    CardRecordings::printStatus();
    display.init(0, true, 2, false);
    display.setRotation(0);
    display.setTextColor(GxEPD_BLACK);
    display.setTextWrap(false);
    display.epd2.setBusyCallback([](const void*) {
        audio.update();
        delay(1);
    });

    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    Serial.printf("T-Deck MAXed %s\n", FirmwareVersion);
    wifi.begin();
    updateClockDisplay(true);
    updateStatusBar(true);
    drawSplash();
    refreshDiagnostics();
    Serial.println("UI | Home at boot");
}

void loop()
{
    Gps::update();
    audio.update();
    wifi.update();
    DeviceClock::update(wifi.page() == WifiMenu::Page::Connected, Gps::utcNow());
    settings.update();
    pollInputs();
    handleTouch();
    audio.updateStorage();
    if (wifi.takeRedraw() && screen == Screen::Wifi) {
        fullRedraw |= displayedPage != wifi.page();
        redraw = true;
    }
    if (settings.takeRedraw() && screen == Screen::Settings) {
        redraw = true;
    }
    if (ntpMenu.takeRedraw() && screen == Screen::Ntp) {
        redraw = true;
    }
    if (audio.takeRedraw() && screen == Screen::Audio) {
        redraw = true;
    }
    if (screen == Screen::Diagnostics) {
        updateGpsDiagnostics();
    }
    updateClockDisplay();
    updateStatusBar();
    renderIfNeeded();
    delay(10);
}
