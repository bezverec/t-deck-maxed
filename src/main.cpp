#include <Adafruit_TCA8418.h>
#include <Arduino.h>
#include <GxEPD2_BW.h>
#include <RadioLib.h>
#include <SPI.h>
#include <Wire.h>

#include "board_pins.h"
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
bool diagnosticsVisible = false;
bool fullRedraw = true;
bool redraw = true;
uint8_t partialRefreshes = 0;
uint32_t lastDraw = 0;
WifiMenu::Page displayedPage = WifiMenu::Page::Scanning;

struct Status {
    String modem = "Not checked";
    String sim = "-";
    String lte = "-";
    String lora = "Not checked";
};

Status diagnostics;

struct AtReply {
    bool ok = false;
    String value;
    String error;
};

bool updateExpanderRegister(uint8_t reg, uint8_t mask, bool high)
{
    Wire.beginTransmission(Board::ExpanderAddress);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 ||
        Wire.requestFrom(Board::ExpanderAddress, uint8_t{1}) != 1) {
        return false;
    }

    uint8_t value = Wire.read();
    value = high ? (value | mask) : (value & ~mask);
    Wire.beginTransmission(Board::ExpanderAddress);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

bool writeExpanderPin(uint8_t pin, bool high)
{
    constexpr uint8_t outputRegister = 0x02;
    return updateExpanderRegister(outputRegister + pin / 8, 1U << (pin % 8), high);
}

bool setExpanderOutput(uint8_t pin, bool high)
{
    constexpr uint8_t configRegister = 0x06;
    // Load the output latch before enabling the output to avoid a power glitch.
    return writeExpanderPin(pin, high) &&
           updateExpanderRegister(configRegister + pin / 8, 1U << (pin % 8), false);
}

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
        modemRailEnabled = setExpanderOutput(Board::ModemPowerKey, false) &&
                           setExpanderOutput(Board::ModemPower, true);
        if (!modemRailEnabled) {
            return false;
        }
        delay(1500);
    }

    // A warm ESP32 reset can leave the modem running.
    if (queryModem("AT", 1200).ok) {
        return true;
    }
    if (!writeExpanderPin(Board::ModemPowerKey, true)) {
        return false;
    }
    delay(1100);
    if (!writeExpanderPin(Board::ModemPowerKey, false)) {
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
    if (!setExpanderOutput(Board::RadioAntenna, true) ||
        !setExpanderOutput(Board::RadioPower, true)) {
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
    writeExpanderPin(Board::RadioPower, false);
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

void drawDiagnostics()
{
    display.setTextSize(2);
    drawLine(12, "Diagnostics");
    display.drawFastHLine(12, 35, display.width() - 24, GxEPD_BLACK);
    display.setTextSize(1);
    drawLine(53, "A7682E: " + diagnostics.modem);
    drawLine(70, "SIM: " + diagnostics.sim);
    drawLine(87, "LTE: " + diagnostics.lte);
    drawLine(112, "LoRa: " + diagnostics.lora);
    display.drawFastHLine(12, 286, display.width() - 24, GxEPD_BLACK);
    drawLine(294, "Enter / Del Wi-Fi");
    drawLine(307, "R Refresh tests");
}

void renderIfNeeded()
{
    if (!redraw || (!fullRedraw && millis() - lastDraw < 90)) {
        return;
    }

    if (fullRedraw || partialRefreshes >= 12) {
        display.setFullWindow();
        partialRefreshes = 0;
    } else {
        // Keep the title in place while scrolling or entering a password.
        display.setPartialWindow(0, 40, display.width(), display.height() - 40);
        ++partialRefreshes;
    }
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        if (diagnosticsVisible) {
            drawDiagnostics();
        } else {
            wifi.draw(display, keypadReady);
        }
    } while (display.nextPage());
    display.powerOff();
    lastDraw = millis();
    displayedPage = wifi.page();
    fullRedraw = false;
    redraw = false;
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
    if (diagnosticsVisible) {
        redraw = true;
    }
}

void handleKey(Keypad::Key key)
{
    if (diagnosticsVisible) {
        if (key.normal == Keypad::Enter || key.normal == Keypad::Delete) {
            diagnosticsVisible = false;
            fullRedraw = redraw = true;
        } else if (key.normal == 'r') {
            refreshDiagnostics();
        }
    } else if (key.normal == 'd' && (wifi.page() == WifiMenu::Page::Networks ||
                                     wifi.page() == WifiMenu::Page::Connected)) {
        diagnosticsVisible = true;
        fullRedraw = redraw = true;
    } else {
        wifi.handleKey(key, heldShiftKeys != 0);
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
                handleKey(key);
            }
        }
    }
    while (Serial.available()) {
        const int ch = Serial.read();
        if (ch == 'r' || ch == 'R') {
            if (wifi.page() == WifiMenu::Page::Networks) {
                wifi.startScan();
            }
            refreshDiagnostics();
        } else if (ch == 'i' || ch == 'I') {
            wifi.printStatus();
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
    setExpanderOutput(Board::KeypadReset, true);
    delay(10);
    keypadReady = keypad.begin(Board::KeypadAddress, &Wire) &&
                  keypad.matrix(Board::KeypadRows, Board::KeypadColumns);
    if (keypadReady) {
        keypad.flush();
    }

    pinMode(Board::DisplayLight, OUTPUT);
    digitalWrite(Board::DisplayLight, LOW);
    startSharedSpi();
    display.init(0, true, 2, false);
    display.setRotation(0);
    display.setTextColor(GxEPD_BLACK);
    display.setTextWrap(false);

    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    Serial.println("T-Deck Max boot.");
    wifi.begin();
    renderIfNeeded();
    refreshDiagnostics();
}

void loop()
{
    wifi.update();
    pollInputs();
    if (wifi.takeRedraw() && !diagnosticsVisible) {
        fullRedraw |= displayedPage != wifi.page();
        redraw = true;
    }
    renderIfNeeded();
    delay(10);
}
