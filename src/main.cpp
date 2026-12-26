#include <Adafruit_TCA8418.h>
#include <Arduino.h>
#include <GxEPD2_BW.h>
#include <SPI.h>
#include <Wire.h>
#include <array>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <lwip/ip4_addr.h>
#include <lwip/ip6_addr.h>
#include <soc/usb_serial_jtag_reg.h>
#include <soc/usb_serial_jtag_struct.h>
#include <soc/rtc_cntl_reg.h>
#include <sys/time.h>

#include "audio_codec.h"
#include "audio_menu.h"
#include "battery_calibration.h"
#include "battery_guard.h"
#include "battery_history.h"
#include "bluetooth_menu.h"
#include "board_io.h"
#include "board_pins.h"
#include "calculator.h"
#include "calendar_app.h"
#include "card_recordings.h"
#include "cellular_time.h"
#include "clock_tools.h"
#include "contacts.h"
#include "contacts_menu.h"
#include "device_clock.h"
#include "device_settings.h"
#include "display_benchmark.h"
#include "export_menu.h"
#include "files_menu.h"
#include "gps_status.h"
#include "home_layout.h"
#include "manual_clock_menu.h"
#include "max_unicorn.h"
#include "mesh_menu.h"
#include "mesh_radio.h"
#include "notepad.h"
#include "ntp_menu.h"
#include "organizer_store.h"
#include "phone_menu.h"
#include "power_status.h"
#include "sim_pin_menu.h"
#include "sms_menu.h"
#include "storage_info.h"
#include "touch_buttons.h"
#include "ui_layout.h"
#include "weather.h"
#include "weather_menu.h"
#include "web_reader.h"
#include "network_diagnostics.h"
#include "notification_settings.h"
#include "wifi_menu.h"

namespace {
GxEPD2_BW<GxEPD2_310_GDEQ031T10, GxEPD2_310_GDEQ031T10::HEIGHT> display(
    GxEPD2_310_GDEQ031T10(Board::DisplayCs, Board::DisplayDc,
                        Board::DisplayReset, Board::DisplayBusy));
Adafruit_TCA8418 keypad;
bool keypadReady = false;
bool keypadWakeReady = false;
bool modemRailEnabled = false;
bool modemKeptForLte = false;
uint32_t lastLteRead = 0;
uint64_t heldShiftKeys = 0;
bool spaceHeld = false;
WifiMenu wifi;
DeviceSettings settings(wifi);
NtpMenu ntpMenu;
ManualClockMenu manualClockMenu;
WeatherMenu weatherMenu;
AudioMenu audio;
NotificationSettings notifications(audio, settings);
FilesMenu files(audio);
Calculator calculator;
CalendarApp calendar;
ClockTools clockTools;
Notepad notepad;
MeshMenu meshMenu;
ContactsMenu contactsMenu;
HomeLayout homeLayout;
WebReader webReader;
NetworkDiagnostics networkDiagnostics;
DisplayBenchmark displayTest;
SimPinMenu simPinMenu;
PhoneHistory phoneHistory;
PhoneMenu phoneMenu(phoneHistory);
SmsMenu smsMenu;
ExportMenu exportMenu(phoneHistory, smsMenu);
enum class Screen { Home, Wifi, Bluetooth, Diagnostics, Settings, Ntp, WeatherPlace, AudioSettings, Recorder, Radio,
                    Files, Video, Calculator, Mesh, MeshSettings, Contacts, About, TileOrder, Web,
                    ManualClock, NetworkDiagnostics, SimPin, Cellular, Phone, Sms, PowerOff, Clock, Locked, Notifications,
                    Messages, Weather, Notepad, Calendar, Reminders, Export, Gemini, DisplayTest, BatteryLog, Storage };
enum class InputSource { Keyboard, Touch, Bezel, Usb };
enum class PowerOffChoice { Cancel, Confirm, Shutdown };
Screen screen = Screen::Home;
Screen simPinBack = Screen::Diagnostics;
Screen phoneBack = Screen::Home;
bool phoneContactEditor = false;
Screen selectedInbox = Screen::Sms;
Screen remindersBack = Screen::Home;
PowerOffChoice powerOffChoice = PowerOffChoice::Cancel;
int selectedApp = 0;
bool fullRedraw = true;
bool redraw = true;
bool headerRedraw = true;
bool readoutRedraw = false;
uint8_t partialRefreshes = 0;
uint32_t lastDraw = 0;
WifiMenu::Page displayedPage = WifiMenu::Page::Scanning;

constexpr int HeaderHeight = 40;
constexpr int HomeClockTop = 264;
constexpr int HomeClockHeight = 40;
constexpr int HomeValueY = HomeClockTop + 3;
constexpr int HomeValueTextSize = 3;
constexpr int LockClockTop = 48;
constexpr int LockClockHeight = 80;
constexpr int ClockReadoutTop = 72;
constexpr int ClockReadoutHeight = 34;
constexpr char FirmwareName[] = "T-Deck MAXed";
constexpr char FirmwareVersion[] = "v00.67.01";
constexpr Ui::Rect HomeButton{8, 4, 30, 30};
constexpr Ui::Rect NotificationSlots[] = {{91, 0, 25, 16}, {116, 0, 25, 16}, {141, 0, 25, 16}, {166, 0, 25, 16}};
constexpr Screen NotificationScreens[] = {Screen::Phone, Screen::Sms, Screen::Mesh, Screen::Reminders};
constexpr unsigned ReminderSlot = 3;
constexpr std::array<Screen, 2> MessageInboxes{{Screen::Sms, Screen::Mesh}};
std::array<unsigned, 4> displayedNotifications{};
constexpr Ui::Rect RefreshButton{12, 246, 68, 34};
constexpr Ui::Rect NetworkTestsButton{86, 246, 68, 34};
constexpr Ui::Rect CellularButton{160, 246, 68, 34};
constexpr Ui::Rect DisplayTestButton{160, 284, 68, 32};
constexpr Ui::Rect BatteryLogButton{12, 284, 68, 32};
constexpr Ui::Rect StorageButton{86, 284, 68, 32};
constexpr Ui::Rect LogNewer{12, 244, 68, 32};
constexpr Ui::Rect LogGraph{86, 244, 68, 32};
constexpr Ui::Rect LogOlder{160, 244, 68, 32};
constexpr Ui::Rect LogBack{12, 282, 104, 32};
constexpr Ui::Rect LogLatest{124, 282, 104, 32};
constexpr Ui::Rect GraphList{12, 282, 68, 32};
constexpr Ui::Rect GraphRange{86, 282, 68, 32};
constexpr Ui::Rect GraphRefresh{160, 282, 68, 32};
constexpr Ui::Rect GraphMetrics[] = {{26, 244, 47, 32}, {77, 244, 47, 32}, {128, 244, 47, 32}, {179, 244, 49, 32}};
static_assert(sizeof(GraphMetrics) / sizeof(GraphMetrics[0]) == unsigned(BatteryHistory::Metric::Count),
              "Each graph metric needs one touch button");
bool graphVisible = false;
constexpr Ui::Rect CellularAuto{12, 208, 104, 35};
constexpr Ui::Rect CellularLte{124, 208, 104, 35};
constexpr Ui::Rect CellularBack{12, 266, 104, 35};
constexpr Ui::Rect CellularRefresh{124, 266, 104, 35};
constexpr Ui::Rect PowerOffCancel{12, 229, 104, 36};
constexpr Ui::Rect PowerOffConfirm{124, 229, 104, 36};
using Home::AppCount;
constexpr int VisibleApps = 3;
constexpr int LastAppPage = ((AppCount - 1) / VisibleApps) * VisibleApps;
constexpr Ui::Rect PreviousApps{12, 216, 66, 31};
constexpr Ui::Rect NextApps{162, 216, 66, 31};
constexpr auto KeypadWakePin = static_cast<gpio_num_t>(Board::KeypadInterrupt);
constexpr uint8_t BezelBack = 1U << 0;
constexpr uint8_t BezelHome = 1U << 1;
constexpr uint8_t BezelEnter = 1U << 2;
constexpr uint32_t PowerReadIntervalMs = 5000;
constexpr uint32_t GpsRefreshIntervalMs = 5000;
PowerStatus power;
BatteryGuard batteryGuard;
bool lowBatteryShutdown = false;
uint32_t lastPowerRead = 0;
const char* displayedWifiLabel = "";

struct Status {
    String modem = "Not checked";
    String sim = "-";
    String lte = "-";
    const char* radio = "-";
    bool lteRegistered = false;
};

Status diagnostics;
enum class CellularMode { Unknown = -1, Auto = 2, Gsm = 13, Lte = 38 };
CellularMode cellularMode = CellularMode::Unknown;
const char* cellularNotice = "";
String cellularAddress;
std::array<String, 2> subscriberNumbers;
const char* subscriberNumberStatus = "Unavailable";
bool cellularRefreshPending = false;
bool phoneRefreshPending = false;
bool phoneStatusKnown = false;
bool phoneCallerIdConfigured = false;
bool modemAudioRouted = false;
uint32_t lastPhoneCheck = 0;
uint32_t lastPhoneAction = 0;
constexpr uint32_t PhoneRingTimeoutMs = 8500;
uint32_t lastPhoneRing = 0;
bool phoneRinging = false;
bool phoneVoiceStarted = false;
bool phoneVoiceEnded = false;
char phoneRingNumber[Contacts::PhoneBytes]{};
String modemRxLine;
bool modemRxOverflow = false;
bool modemTimeConfigured = false;
bool modemRtcManaged = false;
time_t pendingNetworkUtc = 0;
int64_t pendingNetworkTimeAt = 0;
int64_t nextModemClockRead = 0;
int64_t modemNtpDeadline = 0;
int modemNtpResult = -1;
size_t modemNtpServer = 0;
enum class SmsTx { Idle, Prompt, Result, Cancelling };
SmsTx smsTx = SmsTx::Idle;
uint32_t smsTxStarted = 0;
bool smsSubmitAck = false;
bool smsSubmitOk = false;
char smsSubmitPdu[Sms::PduHexBytes]{};
bool smsRefreshPending = false;
bool smsInboxDirty = false;
bool smsInboxRetry = false;
bool smsIndicationsReady = false;
uint16_t smsInboxIndex = 0;
bool smsPartUnread = false;
Sms::Store smsInboxStore = Sms::Store::Modem;
const Sms::Message* smsDeleteExpected = nullptr;
bool smsDeleteMatches = false;
const Sms::Inbox::Entry* smsDeleteEntry = nullptr;
unsigned smsDeleteNext = 0;
uint32_t lastSmsRefresh = 0;
Gps::Reading displayedGps{Gps::State::Starting, 0, 0, 0};
uint32_t lastGpsRefresh = 0;
DeviceClock::Reading displayedClock{};
uint32_t lastClockRead = 0;
bool wifiSuspended = false;
bool usbDetached = false;
uint32_t usbPinConfig = 0;
bool sleepFailed = false;
esp_sleep_wakeup_cause_t pendingWakeCause = ESP_SLEEP_WAKEUP_UNDEFINED;
struct LockSleepStatus {
    uint32_t timerWakes = 0;
    uint32_t keypadWakes = 0;
    uint32_t rejected = 0;
    uint32_t rejectCause = 0;
    int64_t sleptUs = 0;
    esp_err_t error = ESP_OK;
    bool unlockedFromSleep = false;
    bool powerSaving = false;
    bool wifiPaused = false;
    bool gpsPaused = false;
    bool modemSupplyOff = false;
    bool sampledOnBattery = false;
    int batteryCurrentMa = 0;
    int remainingMah = -1;
};
LockSleepStatus lockSleep;
uint32_t displayedMeshRevision = 0;
uint32_t noticedMeshAlerts = 0;

struct AtReply {
    bool ok = false;
    bool acknowledged = false;
    String value;
    String error;
};
AtReply smsDeletePreviousStore;

enum class AtResponse { Normal, Shutdown, Private, PrivateList };

uint32_t phoneCallTimestamp()
{
    return static_cast<uint32_t>(DeviceClock::utcNow());
}

void noteModemLine(const String& line)
{
    if (line.startsWith("+CMTI:")) smsInboxDirty = true;
    if (line.startsWith("+CTZV:")) {
        const time_t utc = CellularTime::parseNetworkReport(line.c_str());
        if (CellularTime::plausible(utc)) {
            pendingNetworkUtc = utc;
            pendingNetworkTimeAt = esp_timer_get_time();
        }
    }
    if (modemNtpDeadline && line.startsWith("+CNTP:")) {
        int result;
        if (sscanf(line.c_str() + 6, " %d", &result) == 1) modemNtpResult = result;
    }
    if (screen != Screen::Phone && (!modemKeptForLte || diagnostics.sim != "READY")) return;
    if (line == "NO CARRIER" || line.startsWith("VOICE CALL: END")) {
        phoneRinging = false;
        phoneVoiceStarted = false;
        phoneVoiceEnded = true;
        phoneRingNumber[0] = '\0';
        return;
    }
    if (line == "VOICE CALL: BEGIN") {
        phoneHistory.connected(millis());
        phoneRinging = false;
        phoneVoiceStarted = true;
        phoneVoiceEnded = false;
        return;
    }
    using Call = PhoneMenu::Call;
    if (phoneMenu.call() != Call::Idle && phoneMenu.call() != Call::Incoming) return;

    const bool callerId = line.startsWith("+CLIP:") && line.indexOf('"') >= 0;
    if (line != "RING" && line != "+CRING: VOICE" && !callerId) return;
    if (!phoneRinging) {
        phoneRingNumber[0] = '\0';
        Serial.println("Phone | Ring reported by modem");
    }
    if (callerId) sscanf(line.c_str() + line.indexOf('"') + 1, "%29[+0-9]", phoneRingNumber);
    phoneHistory.start(PhoneHistory::Direction::Incoming, phoneRingNumber, phoneCallTimestamp());
    lastPhoneRing = millis();
    phoneRinging = true;
    phoneVoiceEnded = false;
}

bool consumeModemByte(int byte, String& line)
{
    if (byte != '\r' && byte != '\n') {
        if (modemRxLine.length() < Sms::PduHexBytes + 8) modemRxLine += static_cast<char>(byte);
        else modemRxOverflow = true;
        return false;
    }
    const bool complete = !modemRxOverflow && !modemRxLine.isEmpty();
    if (complete) {
        modemRxLine.trim();
        line = modemRxLine;
        if (!line.isEmpty()) noteModemLine(line);
    }
    modemRxLine = "";
    modemRxOverflow = false;
    return complete;
}

void drainModemInput()
{
    String line;
    for (int pending = Serial1.available(); pending > 0; --pending) {
        const int byte = Serial1.read();
        if (byte >= 0) consumeModemByte(byte, line);
    }
}

AtReply queryModem(const char* command, uint32_t timeoutMs, const char* prefix = nullptr,
                   AtResponse responseMode = AtResponse::Normal, const char* pin = nullptr,
                   void (*readLine)(const String&) = nullptr)
{
    AtReply reply;
    String line;
    drainModemInput();
    Serial1.print(command);
    if (pin) Serial1.print(pin);
    Serial1.write('\r');

    const uint32_t started = millis();
    while (millis() - started < timeoutMs) {
        Gps::update();
        MeshRadio::poll();
        const int byte = Serial1.read();
        if (byte < 0) {
            delay(2);
            continue;
        }
        if (consumeModemByte(byte, line) && !line.isEmpty()) {
            reply.acknowledged |= line == "OK";
            const bool complete = responseMode == AtResponse::Shutdown ?
                line == "POWERD DOWN" || line == "POWERED DOWN" ||
                line == "POWER DOWN" || line == "NORMAL POWER DOWN" : line == "OK";
            if (complete) {
                reply.ok = true;
                break;
            }
            if (line == "ERROR" || line.startsWith("+CME ERROR:") || line == "NO CARRIER" ||
                line.startsWith("+CMS ERROR:") || line == "NO ANSWER" || line == "BUSY" || line == "NO DIALTONE") {
                reply.error = line;
                break;
            }
            if (readLine) readLine(line);
            if (prefix && line.startsWith(prefix)) {
                String value = line.substring(strlen(prefix));
                value.trim();
                if (responseMode != AtResponse::PrivateList || reply.value.isEmpty()) {
                    reply.value = value;
                } else if (reply.value.indexOf('\n') < 0) {
                    reply.value += '\n';
                    reply.value += value;
                }
            }
        }
    }
    if ((responseMode == AtResponse::Normal || responseMode == AtResponse::Shutdown) && !pin) {
        const char* response = reply.ok ? "OK" : !reply.error.isEmpty() ? reply.error.c_str() :
                               reply.acknowledged ? "OK (no shutdown report)" : "timeout";
        Serial.printf("%s -> %s %s\n", command, response, reply.ok ? reply.value.c_str() : "");
    }
    return reply;
}

bool probeModem()
{
    if (!modemRailEnabled) {
        Serial1.begin(115200, SERIAL_8N1, Board::ModemRx, Board::ModemTx);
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
    if (modemKeptForLte) return false;
    if (!BoardIO::writeExpanderPin(Board::ModemPowerKey, true)) {
        return false;
    }
    delay(1100);
    if (!BoardIO::writeExpanderPin(Board::ModemPowerKey, false)) {
        modemRailEnabled = false;
        return false;
    }
    delay(500);
    for (int attempt = 0; attempt < 9; ++attempt) {
        if (queryModem("AT", 1000).ok) {
            return true;
        }
    }
    return false;
}

void cutModemSupply()
{
    if (!BoardIO::setExpanderOutput(Board::ModemPower, false)) {
        Serial.println("Modem | Supply control failed");
        return;
    }
    modemRailEnabled = false;
    modemKeptForLte = false;
    modemTimeConfigured = modemRtcManaged = false;
    modemNtpDeadline = 0;
    modemNtpServer = 0;
    nextModemClockRead = 0;
    phoneHistory.finish(millis());
    phoneMenu.setCall(PhoneMenu::Call::Idle);
    smsMenu.setLine(SmsMenu::Line::Checking);
    smsIndicationsReady = false;
    lastSmsRefresh = 0;
    phoneCallerIdConfigured = phoneStatusKnown = false;
    phoneRinging = phoneVoiceStarted = phoneVoiceEnded = false;
    phoneRingNumber[0] = '\0';
    cellularMode = CellularMode::Unknown;
    cellularAddress = "";
    subscriberNumbers = {};
    subscriberNumberStatus = "Unavailable";
    Serial1.end();
    modemRxLine = "";
    modemRxOverflow = false;
    pinMode(Board::ModemRx, INPUT);
    pinMode(Board::ModemTx, INPUT);
    Serial.println("Modem | Supply disabled");
}

void shutdownModem()
{
    const AtReply shutdown = queryModem("AT+CPOF", 9000, nullptr, AtResponse::Shutdown);
    bool stopped = shutdown.ok;
    if (!stopped && shutdown.acknowledged && shutdown.error.isEmpty()) {
        // Some modem revisions acknowledge shutdown without sending a final
        // report. Allow the full shutdown window, then check twice for UART activity.
        stopped = true;
        for (int attempt = 0; attempt < 2; ++attempt) {
            const auto response = queryModem("AT", 1000);
            if (response.ok || !response.error.isEmpty()) {
                stopped = false;
                break;
            }
        }
    }
    if (!stopped) {
        Serial.println("Modem | Shutdown confirmation unavailable");
        return;
    }
    cutModemSupply();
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

bool simMayStillBeInitialising(const AtReply& reply)
{
    if (reply.ok) return false;
    int number = 0;
    if (sscanf(reply.error.c_str(), "+CME ERROR: %d", &number) == 1) {
        return number == 13 || number == 14;
    }
    return reply.error.equalsIgnoreCase("+CME ERROR: SIM FAILURE") ||
           reply.error.equalsIgnoreCase("+CME ERROR: SIM BUSY");
}

void readSimStatus(Status& status)
{
    AtReply sim = queryModem("AT+CPIN?", 9000, "+CPIN:");
    // The A7682E can answer AT before it can read the SIM.
    constexpr uint32_t SimRetryDelayMs = 3000;
    constexpr unsigned SimRetries = 2;
    for (unsigned retry = 0; retry < SimRetries && simMayStillBeInitialising(sim); ++retry) {
        const uint32_t started = millis();
        while (millis() - started < SimRetryDelayMs) {
            Gps::update();
            MeshRadio::poll();
            delay(10);
        }
        sim = queryModem("AT+CPIN?", 9000, "+CPIN:");
    }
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
    status.lte = sim.value == "READY" ? "Checking registration" : "Waiting for SIM";
}

void readLteRegistration(Status& status)
{
    const AtReply network = queryModem("AT+CEREG?", 1500, "+CEREG:");
    int mode = 0;
    int registration = 0;
    status.lteRegistered = false;
    if (network.ok && sscanf(network.value.c_str(), "%d , %d", &mode, &registration) == 2) {
        status.lte = lteRegistration(registration);
        status.lteRegistered = registration == 1 || registration == 5;
    } else {
        status.lte = "Registration unavailable";
    }

    const AtReply radio = queryModem("AT+CNSMOD?", 1500, "+CNSMOD:");
    int technology;
    if (!radio.ok || sscanf(radio.value.c_str(), "%d , %d", &mode, &technology) != 2) {
        status.radio = "Unavailable";
    } else {
        switch (technology) {
        case 0: status.radio = "No service"; break;
        case 1: status.radio = "GSM (2G)"; break;
        case 2: status.radio = "GPRS (2G)"; break;
        case 3: status.radio = "EDGE (2G)"; break;
        case 8: status.radio = "LTE (4G)"; break;
        default: status.radio = "Unknown"; break;
        }
    }
    lastLteRead = millis();
}

const char* cellularModeLabel()
{
    switch (cellularMode) {
    case CellularMode::Auto: return "Auto";
    case CellularMode::Gsm: return "GSM only";
    case CellularMode::Lte: return "LTE only";
    default: return "Unknown";
    }
}

CellularMode readCellularMode()
{
    const auto reply = queryModem("AT+CNMP?", 1500, "+CNMP:");
    if (!reply.ok) return CellularMode::Unknown;
    if (reply.value == "2") return CellularMode::Auto;
    if (reply.value == "13") return CellularMode::Gsm;
    if (reply.value == "38") return CellularMode::Lte;
    return CellularMode::Unknown;
}

String readCellularAddress()
{
    if (!diagnostics.lteRegistered) return {};
    const auto active = queryModem("AT+CGACT?", 1500, "+CGACT: 1,");
    if (!active.ok || active.value != "1") return {};
    const auto reply = queryModem("AT+CGPADDR=1", 1500, "+CGPADDR:", AtResponse::Private);
    if (!reply.ok) return {};

    // The requested context can return both IPv4 and IPv6. Prefer IPv4 when present.
    String ipv6;
    for (int comma = reply.value.indexOf(','); comma >= 0;) {
        const int next = reply.value.indexOf(',', comma + 1);
        String field = next < 0 ? reply.value.substring(comma + 1) : reply.value.substring(comma + 1, next);
        field.trim();
        if (field.startsWith("\"") && field.endsWith("\"")) field = field.substring(1, field.length() - 1);
        ip4_addr_t v4{};
        ip6_addr_t v6{};
        if (ip4addr_aton(field.c_str(), &v4) && !ip4_addr_isany_val(v4)) return field;
        if (ip6addr_aton(field.c_str(), &v6) && !ip6_addr_isany_val(v6)) ipv6 = field;
        comma = next;
    }
    return ipv6;
}

String parseSubscriberNumber(const String& record)
{
    const int labelEnd = record.startsWith("\"") ? record.indexOf('"', 1) : 0;
    if (labelEnd < 0) return {};
    const int start = record.indexOf(',', labelEnd);
    if (start < 0) return {};
    const int end = record.indexOf(',', start + 1);
    if (end < 0) return {};
    String number = record.substring(start + 1, end);
    number.trim();
    if (number.startsWith("\"") && number.endsWith("\"")) number = number.substring(1, number.length() - 1);

    const unsigned firstDigit = number.startsWith("+") ? 1 : 0;
    if (number.length() <= firstDigit || number.length() >= Contacts::PhoneBytes) return {};
    for (unsigned i = firstDigit; i < number.length(); ++i) {
        if (number[i] < '0' || number[i] > '9') return {};
    }
    if (!firstDigit && record.substring(end + 1).toInt() == 145) return "+" + number;
    return number;
}

void readSubscriberNumbers()
{
    const auto reply = queryModem("AT+CNUM", 9000, "+CNUM:", AtResponse::PrivateList);
    if (reply.ok) {
        const int boundary = reply.value.indexOf('\n');
        subscriberNumbers[0] = parseSubscriberNumber(boundary < 0 ? reply.value : reply.value.substring(0, boundary));
        if (boundary >= 0) subscriberNumbers[1] = parseSubscriberNumber(reply.value.substring(boundary + 1));
        if (subscriberNumbers[0].isEmpty()) {
            subscriberNumbers[0] = subscriberNumbers[1];
            subscriberNumbers[1] = "";
        } else if (subscriberNumbers[0] == subscriberNumbers[1]) {
            subscriberNumbers[1] = "";
        }
        subscriberNumberStatus = subscriberNumbers[0].isEmpty() ? "Not stored on SIM" : "Available on display";
    }
    Serial.printf("Cellular | SIM number: %s\n", subscriberNumberStatus);
}

void configureModemTime()
{
    if (modemTimeConfigured) return;
    modemTimeConfigured = true;
    queryModem("AT+CTZR=1", 1500);
    const auto automatic = queryModem("AT+CTZU?", 1500, "+CTZU:");
    modemRtcManaged = (automatic.ok && automatic.value == "1") || queryModem("AT+CTZU=1", 1500).ok;
}

bool checkModem(Status& status)
{
    if (!probeModem()) {
        status.modem = modemRailEnabled ? "No AT reply" : "Power control failed";
        return false;
    }
    status.modem = "AT OK";
    queryModem("AT+CMEE=1", 1500);
    configureModemTime();
    readSimStatus(status);
    if (status.sim == "READY") readLteRegistration(status);
    return true;
}

bool registeredForModemTime(const char* command, const char* prefix)
{
    const auto reply = queryModem(command, 1500, prefix);
    int mode;
    int state;
    return reply.ok && sscanf(reply.value.c_str(), "%d , %d", &mode, &state) == 2 &&
           (state == 1 || state == 5);
}

bool readModemTime(const char* source)
{
    const auto clock = queryModem("AT+CCLK?", 1500, "+CCLK:");
    const time_t utc = clock.ok ? CellularTime::parseModemClock(clock.value.c_str()) : 0;
    if (!CellularTime::plausible(utc) || !DeviceClock::setCellularUtc(utc)) return false;
    Serial.printf("Cellular time | synchronized from %s\n", source);
    return true;
}

void startModemNtp(int64_t now)
{
    if (!settings.mobileDataEnabled()) return;
    // Use the SIM's existing data context without changing APN or registration.
    const auto active = queryModem("AT+CGACT?", 1500, "+CGACT: 1,");
    if (!active.ok || active.value != "1") return;
    const auto& servers = DeviceClock::servers();
    const char* host = servers[modemNtpServer].data();
    do {
        modemNtpServer = (modemNtpServer + 1) % servers.size();
    } while (modemNtpServer && !servers[modemNtpServer][0]);
    if (!DeviceClock::validServer(host)) return;
    const String command = String("AT+CNTP=\"") + host + "\",0";
    if (phoneRinging || !queryModem(command.c_str(), 1500).ok || phoneRinging) return;
    modemNtpResult = -1;
    modemNtpDeadline = now + 30LL * 1000000;
    if (!queryModem("AT+CNTP", 1500).ok) modemNtpDeadline = 0;
}

void updateModemTime()
{
    constexpr int64_t RetryUs = 60LL * 1000000;
    const int64_t now = esp_timer_get_time();
    if (pendingNetworkUtc) {
        const time_t utc = pendingNetworkUtc + (now - pendingNetworkTimeAt) / 1000000;
        pendingNetworkUtc = 0;
        if (DeviceClock::setCellularUtc(utc)) {
            Serial.println("Cellular time | synchronized from NITZ");
            return;
        }
    }
    if (!DeviceClock::needsCellularTime() || !modemKeptForLte || diagnostics.sim != "READY" ||
        phoneMenu.busy() || phoneRinging || smsTx != SmsTx::Idle) return;

    if (!settings.mobileDataEnabled()) modemNtpDeadline = 0;
    if (modemNtpDeadline) {
        if (modemNtpResult < 0 && now < modemNtpDeadline) return;
        modemNtpDeadline = 0;
        if (modemNtpResult == 0) readModemTime("NTP over mobile data");
        else Serial.printf("Cellular time | NTP result: %d\n", modemNtpResult);
        return;
    }

    if (now < nextModemClockRead) return;

    nextModemClockRead = now + RetryUs;
    if (!registeredForModemTime("AT+CEREG?", "+CEREG:") &&
        !registeredForModemTime("AT+CREG?", "+CREG:")) return;
    if (!phoneRinging && modemRtcManaged && readModemTime("modem clock")) return;
    if (now < 20LL * 1000000) {
        nextModemClockRead = 20LL * 1000000;
        return;
    }
    if (!phoneRinging) startModemNtp(now);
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

void drawLine(int y, const String& value)
{
    display.setCursor(12, y);
    display.print(value);
}

void drawCenteredText(int y, int size, const char* text)
{
    display.setTextSize(size);
    const int width = static_cast<int>(strlen(text)) * 6 * size;
    display.setCursor((display.width() - width) / 2, y);
    display.print(text);
}

void drawBrand(int y)
{
    MaxUnicorn::draw(display, y);
    drawCenteredText(y + 129, 1, "Max the Unicorn");
    const int left = (display.width() - 172) / 2;
    display.fillRoundRect(left, y + 148, 172, 37, 4, GxEPD_BLACK);
    display.setTextColor(GxEPD_WHITE);
    drawCenteredText(y + 159, 2, FirmwareName);
    display.setTextColor(GxEPD_BLACK);
    drawCenteredText(y + 201, 2, FirmwareVersion);
}

void drawSplash()
{
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        drawBrand(45);
    } while (display.nextPage());
    display.powerOff();
}

const char* wifiLabel()
{
    if (wifi.page() == WifiMenu::Page::Off) return "WiFi off";
    if (wifiSuspended) {
        return "WiFi asleep";
    }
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

// Four characters fit beside the charging symbol. At zero or without a
// percentage, show the measured voltage without inferring charge from it.
int headerDecivolts(const PowerStatus& sample)
{
    return sample.batteryPercent <= 0 && sample.voltageMv >= 0 ? (sample.voltageMv + 50) / 100 : -1;
}

PowerStatus monitoredPower()
{
    const auto sample = readPowerStatus();
    batteryGuard.observe(sample, esp_timer_get_time());
    return sample;
}

void updateStatusBar(bool readPowerNow = false)
{
    const std::array<unsigned, 4> notifications{
        phoneHistory.missedCount(), smsMenu.unreadCount(), MeshRadio::unreadCount(),
        calendar.dueCount() + clockTools.countdownAlert()
    };
    if (notifications != displayedNotifications) {
        if (screen == Screen::Messages) {
            redraw |= notifications[1] != displayedNotifications[1] || notifications[2] != displayedNotifications[2];
        }
        if (screen == Screen::Reminders) {
            redraw |= notifications[ReminderSlot] != displayedNotifications[ReminderSlot];
        }
        displayedNotifications = notifications;
        headerRedraw = true;
    }
    const char* label = wifiLabel();
    if (strcmp(displayedWifiLabel, label) != 0) {
        displayedWifiLabel = label;
        headerRedraw = true;
    }
    const uint32_t interval = batteryGuard.pending() ? 1000 : PowerReadIntervalMs;
    if (readPowerNow || millis() - lastPowerRead >= interval) {
        lastPowerRead = millis();
        const PowerStatus sample = monitoredPower();
        const bool changed = power.batteryPercent != sample.batteryPercent || power.charge != sample.charge;
        headerRedraw |= changed || headerDecivolts(power) != headerDecivolts(sample);
        if (screen == Screen::Diagnostics) {
            redraw |= changed || power.fromFull != sample.fromFull || power.voltageMv != sample.voltageMv || power.gaugePercent != sample.gaugePercent ||
                      power.currentKnown != sample.currentKnown || power.averageCurrentMa != sample.averageCurrentMa ||
                      power.remainingMah != sample.remainingMah || power.estimatedMah != sample.estimatedMah ||
                      power.fullChargeMah != sample.fullChargeMah ||
                      power.designMah != sample.designMah || power.fullReferenceMah != sample.fullReferenceMah ||
                      power.lastFullMah != sample.lastFullMah || power.calibrationSamples != sample.calibrationSamples;
        }
        power = sample;
    }
}

void batteryLabel(char* text, size_t size)
{
    const int decivolts = headerDecivolts(power);
    if (decivolts >= 0) {
        snprintf(text, size, "%d.%dV", decivolts / 10, decivolts % 10);
    } else if (power.batteryPercent < 0) {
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
    Serial.printf("Notifications | Missed: %u | SMS: %u | LoRa: %u | Reminders: %u\n",
                  phoneHistory.missedCount(), smsMenu.unreadCount(), MeshRadio::unreadCount(),
                  calendar.dueCount() + clockTools.countdownAlert());
    if (screen == Screen::Home) {
        const auto* weather = Weather::readingForSelectedPlace();
        if (weather) {
            Serial.printf("Home weather | %ld C | %s\n", lround(weather->temperatureTenths / 10.0),
                          Weather::condition(weather->code).label);
        }
    }
}

const char* screenName(Screen page)
{
    switch (page) {
    case Screen::Home: return "Home";
    case Screen::Wifi: return "Wi-Fi";
    case Screen::Bluetooth: return "Bluetooth";
    case Screen::Diagnostics: return "Diagnostics";
    case Screen::BatteryLog: return "Battery log";
    case Screen::Storage: return "Storage";
    case Screen::NetworkDiagnostics: return "Network tests";
    case Screen::DisplayTest: return "Display test";
    case Screen::SimPin: return "Unlock SIM";
    case Screen::Cellular: return "Cellular";
    case Screen::Phone: return "Phone";
    case Screen::Sms: return "SMS";
    case Screen::Settings: return "Settings";
    case Screen::Ntp: return "NTP servers";
    case Screen::ManualClock: return "Set date/time";
    case Screen::WeatherPlace: return "Weather place";
    case Screen::Weather: return "Weather";
    case Screen::AudioSettings: return "Audio settings";
    case Screen::Notifications: return "Notifications";
    case Screen::Recorder: return "Recorder";
    case Screen::Files: return "Files";
    case Screen::Video: return "Video";
    case Screen::Export: return "Export to SD";
    case Screen::Radio: return "Internet Radio";
    case Screen::Calculator: return "Calculator";
    case Screen::Messages: return "Messages";
    case Screen::Mesh: return "LoRa messages";
    case Screen::MeshSettings: return "LoRa settings";
    case Screen::Contacts: return "Contacts";
    case Screen::About: return "About";
    case Screen::Clock: return "Clock";
    case Screen::Notepad: return "Notepad";
    case Screen::Calendar: return "Calendar";
    case Screen::Reminders: return "Reminders";
    case Screen::TileOrder: return "Tile order";
    case Screen::Web: return "Web";
    case Screen::Gemini: return "Gemini";
    case Screen::PowerOff: return "Power off";
    case Screen::Locked: return "Locked";
    }
    return "";
}

Screen appScreen(Home::App app)
{
    switch (app) {
    case Home::App::Wifi: return Screen::Wifi;
    case Home::App::Bluetooth: return Screen::Bluetooth;
    case Home::App::Settings: return Screen::Settings;
    case Home::App::Diagnostics: return Screen::Diagnostics;
    case Home::App::Phone: return Screen::Phone;
    case Home::App::Radio: return Screen::Radio;
    case Home::App::Recorder: return Screen::Recorder;
    case Home::App::Files: return Screen::Files;
    case Home::App::Video: return Screen::Video;
    case Home::App::Calculator: return Screen::Calculator;
    case Home::App::Messages: return Screen::Messages;
    case Home::App::Contacts: return Screen::Contacts;
    case Home::App::About: return Screen::About;
    case Home::App::Clock: return Screen::Clock;
    case Home::App::Notepad: return Screen::Notepad;
    case Home::App::Calendar: return Screen::Calendar;
    case Home::App::Weather: return Screen::Weather;
    case Home::App::Web: return Screen::Web;
    case Home::App::Gemini: return Screen::Gemini;
    case Home::App::PowerOff: return Screen::PowerOff;
    }
    return Screen::Home;
}

bool isFileScreen(Screen page)
{
    return page == Screen::Files || page == Screen::Video;
}

bool isReaderScreen(Screen page)
{
    return page == Screen::Web || page == Screen::Gemini;
}

bool isAudioScreen(Screen page)
{
    return page == Screen::AudioSettings || page == Screen::Recorder || page == Screen::Radio;
}

bool isMeshScreen(Screen page)
{
    return page == Screen::Mesh || page == Screen::MeshSettings;
}

void drawWeatherSun(int x, int y)
{
    display.drawCircle(x, y, 4, GxEPD_BLACK);
    display.drawFastHLine(x - 9, y, 3, GxEPD_BLACK);
    display.drawFastHLine(x + 7, y, 3, GxEPD_BLACK);
    display.drawFastVLine(x, y - 9, 3, GxEPD_BLACK);
    display.drawFastVLine(x, y + 7, 3, GxEPD_BLACK);
    display.drawLine(x - 7, y - 7, x - 5, y - 5, GxEPD_BLACK);
    display.drawLine(x + 5, y - 5, x + 7, y - 7, GxEPD_BLACK);
    display.drawLine(x - 7, y + 7, x - 5, y + 5, GxEPD_BLACK);
    display.drawLine(x + 5, y + 5, x + 7, y + 7, GxEPD_BLACK);
}

void drawWeatherCloud(int x, int y)
{
    display.fillCircle(x + 5, y + 11, 4, GxEPD_BLACK);
    display.fillCircle(x + 11, y + 8, 6, GxEPD_BLACK);
    display.fillCircle(x + 17, y + 11, 4, GxEPD_BLACK);
    display.fillRoundRect(x + 1, y + 11, 21, 5, 2, GxEPD_BLACK);
}

void drawWeatherIcon(Weather::Icon icon, int x, int y)
{
    using Weather::Icon;
    switch (icon) {
    case Icon::Clear:
        drawWeatherSun(x + 11, y + 11);
        break;
    case Icon::PartlyCloudy:
        drawWeatherSun(x + 9, y + 9);
        drawWeatherCloud(x + 4, y + 5);
        break;
    case Icon::Cloud:
        drawWeatherCloud(x, y + 3);
        break;
    case Icon::Rain:
        drawWeatherCloud(x, y);
        for (int dropX = x + 6; dropX <= x + 18; dropX += 6) {
            display.drawLine(dropX, y + 18, dropX - 2, y + 22, GxEPD_BLACK);
        }
        break;
    case Icon::Snow:
        drawWeatherCloud(x, y);
        display.fillCircle(x + 5, y + 19, 1, GxEPD_BLACK);
        display.fillCircle(x + 11, y + 22, 1, GxEPD_BLACK);
        display.fillCircle(x + 17, y + 19, 1, GxEPD_BLACK);
        break;
    case Icon::Fog:
        display.drawFastHLine(x + 3, y + 6, 18, GxEPD_BLACK);
        display.drawFastHLine(x, y + 11, 18, GxEPD_BLACK);
        display.drawFastHLine(x + 3, y + 16, 18, GxEPD_BLACK);
        break;
    case Icon::Thunder:
        drawWeatherCloud(x, y);
        display.drawLine(x + 13, y + 15, x + 8, y + 20, GxEPD_BLACK);
        display.drawFastHLine(x + 8, y + 20, 6, GxEPD_BLACK);
        display.drawLine(x + 13, y + 20, x + 9, y + 24, GxEPD_BLACK);
        break;
    case Icon::Unknown:
        break;
    }
}

void drawHomeWeather()
{
    const auto* weather = Weather::readingForSelectedPlace();
    if (!weather) {
        return;
    }

    char temperature[8];
    snprintf(temperature, sizeof(temperature), "%ld", lround(weather->temperatureTenths / 10.0));
    const int unitX = display.width() - 12 - 18;
    const int temperatureWidth = 6 * HomeValueTextSize * static_cast<int>(strlen(temperature));
    const int temperatureX = unitX - temperatureWidth;
    drawWeatherIcon(Weather::condition(weather->code).icon, temperatureX - 28, HomeClockTop + 1);
    display.setTextSize(HomeValueTextSize);
    display.setCursor(temperatureX, HomeValueY);
    display.print(temperature);
    display.setTextSize(2);
    display.drawCircle(unitX + 3, HomeValueY + 9, 2, GxEPD_BLACK);
    display.setCursor(unitX + 6, HomeValueY + 6);
    display.print("C");
}

bool showingCallOverlay()
{
    return screen != Screen::Phone && phoneMenu.busy();
}

bool isMessageInbox(Screen page)
{
    return page == Screen::Sms || page == Screen::Mesh;
}

void drawNotification(unsigned slot, unsigned count)
{
    if (!count) return;
    constexpr int y = 5;
    const int x = NotificationSlots[slot].x + 1;
    switch (NotificationScreens[slot]) {
    case Screen::Phone:
        display.drawLine(x + 2, y + 3, x + 7, y + 8, GxEPD_BLACK);
        display.drawLine(x + 1, y + 4, x + 7, y + 10, GxEPD_BLACK);
        display.fillRoundRect(x, y, 4, 5, 1, GxEPD_BLACK);
        display.fillRoundRect(x + 7, y + 7, 5, 4, 1, GxEPD_BLACK);
        break;
    case Screen::Sms:
        display.drawRect(x, y + 1, 12, 9, GxEPD_BLACK);
        display.drawLine(x + 1, y + 2, x + 6, y + 6, GxEPD_BLACK);
        display.drawLine(x + 6, y + 6, x + 10, y + 2, GxEPD_BLACK);
        break;
    case Screen::Mesh:
        display.drawLine(x + 3, y + 10, x + 6, y + 3, GxEPD_BLACK);
        display.drawLine(x + 6, y + 3, x + 9, y + 10, GxEPD_BLACK);
        display.drawFastHLine(x + 4, y + 8, 5, GxEPD_BLACK);
        display.drawLine(x + 2, y, x + 1, y + 4, GxEPD_BLACK);
        display.drawLine(x + 10, y, x + 11, y + 4, GxEPD_BLACK);
        break;
    case Screen::Reminders:
        display.drawRoundRect(x + 2, y + 1, 8, 8, 3, GxEPD_BLACK);
        display.drawFastHLine(x, y + 8, 12, GxEPD_BLACK);
        display.drawFastHLine(x + 4, y + 10, 4, GxEPD_BLACK);
        break;
    default: break;
    }
    display.setCursor(x + 12, y + 2);
    if (count > 99) display.print("+");
    else display.print(count);
}

void drawConnectionStatus()
{
    const int right = display.width() - 12;
    const int wifiX = right - 29;
    display.drawLine(wifiX - 7, 8, wifiX - 4, 5, GxEPD_BLACK);
    display.drawFastHLine(wifiX - 4, 5, 9, GxEPD_BLACK);
    display.drawLine(wifiX + 4, 5, wifiX + 7, 8, GxEPD_BLACK);
    if (!wifiSuspended && wifi.page() == WifiMenu::Page::Connected) {
        display.drawLine(wifiX - 4, 11, wifiX - 2, 9, GxEPD_BLACK);
        display.drawFastHLine(wifiX - 2, 9, 5, GxEPD_BLACK);
        display.drawLine(wifiX + 2, 9, wifiX + 4, 11, GxEPD_BLACK);
        display.fillCircle(wifiX, 14, 1, GxEPD_BLACK);
    } else if (wifiSuspended || (wifi.page() != WifiMenu::Page::Connecting && wifi.page() != WifiMenu::Page::Scanning)) {
        display.drawLine(wifiX - 7, 4, wifiX + 6, 16, GxEPD_BLACK);
    }

    display.drawRect(right - 16, 5, 15, 10, GxEPD_BLACK);
    display.drawFastVLine(right - 1, 8, 4, GxEPD_BLACK);
    if (power.batteryPercent >= 0) {
        const int fill = power.batteryPercent == 100 ? 11 : std::min(10, (power.batteryPercent * 11 + 50) / 100);
        if (fill) display.fillRect(right - 14, 7, fill, 6, GxEPD_BLACK);
    }
    if (power.charge == ChargeState::Charging || power.charge == ChargeState::Complete ||
        power.charge == ChargeState::External) {
        display.drawLine(wifiX + 1, 21, wifiX - 2, 25, GxEPD_BLACK);
        display.drawFastHLine(wifiX - 2, 25, 5, GxEPD_BLACK);
        display.drawLine(wifiX + 2, 25, wifiX - 1, 29, GxEPD_BLACK);
    }
    char battery[6];
    batteryLabel(battery, sizeof(battery));
    display.setCursor(right - 6 * strlen(battery), 22);
    display.print(battery);
}

void drawHeader()
{
    if (showingCallOverlay()) {
        display.setTextSize(2);
        drawLine(12, "Phone");
    } else if (screen == Screen::Home || screen == Screen::Locked) {
        display.setTextSize(2);
        drawLine(12, screenName(screen));
    } else {
        display.drawRoundRect(HomeButton.x, HomeButton.y, HomeButton.width,
                              HomeButton.height, 3, GxEPD_BLACK);
        if (isMessageInbox(screen)) {
            display.drawLine(18, 19, 24, 13, GxEPD_BLACK);
            display.drawLine(18, 19, 24, 25, GxEPD_BLACK);
            display.drawFastHLine(18, 19, 12, GxEPD_BLACK);
        } else {
            display.drawTriangle(15, 19, 23, 12, 31, 19, GxEPD_BLACK);
            display.drawRect(17, 19, 13, 9, GxEPD_BLACK);
        }
        const char* title = screenName(screen);
        const bool compact = strlen(title) > 12;
        display.setTextSize(compact ? 1 : 2);
        display.setCursor(44, compact ? 22 : 18);
        display.print(title);
    }
    display.setTextSize(1);
    for (unsigned i = 0; i < displayedNotifications.size(); ++i) drawNotification(i, displayedNotifications[i]);
    drawConnectionStatus();
    display.drawFastHLine(12, 35, display.width() - 24, GxEPD_BLACK);
}

Ui::Rect appCard(int index)
{
    return {12, 48 + index * 55, 216, 46};
}

int firstAppOnPage()
{
    return (selectedApp / VisibleApps) * VisibleApps;
}

int endOfAppPage(int first)
{
    return std::min(first + VisibleApps, AppCount);
}

void drawAppIcon(Screen app, int x, int y)
{
    switch (app) {
    case Screen::Bluetooth:
        for (int dx = 0; dx <= 1; ++dx) {
            display.drawFastVLine(x + dx, y - 15, 31, GxEPD_BLACK);
            for (int sign : {-1, 1}) {
                display.drawLine(x + dx, y + sign * 15, x + dx + 9, y + sign * 7, GxEPD_BLACK);
                display.drawLine(x + dx + 9, y + sign * 7, x + dx - 10, y - sign * 8, GxEPD_BLACK);
            }
        }
        break;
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
    case Screen::Phone:
        display.drawRoundRect(x - 9, y - 15, 19, 30, 3, GxEPD_BLACK);
        display.drawFastHLine(x - 5, y + 8, 11, GxEPD_BLACK);
        display.fillCircle(x, y + 11, 1, GxEPD_BLACK);
        break;
    case Screen::Messages:
        display.drawRoundRect(x - 15, y - 11, 31, 21, 3, GxEPD_BLACK);
        display.drawLine(x - 9, y + 9, x - 12, y + 15, GxEPD_BLACK);
        display.drawLine(x - 12, y + 15, x - 2, y + 9, GxEPD_BLACK);
        display.drawFastHLine(x - 8, y - 3, 17, GxEPD_BLACK);
        display.drawFastHLine(x - 8, y + 3, 11, GxEPD_BLACK);
        break;
    case Screen::Radio:
        display.fillRect(x - 13, y - 5, 6, 11, GxEPD_BLACK);
        display.fillTriangle(x - 9, y - 5, x + 1, y - 12, x + 1, y + 12, GxEPD_BLACK);
        display.fillTriangle(x - 9, y - 5, x - 9, y + 5, x + 1, y + 12, GxEPD_BLACK);
        display.drawLine(x + 5, y - 5, x + 9, y, GxEPD_BLACK);
        display.drawLine(x + 9, y, x + 5, y + 5, GxEPD_BLACK);
        display.drawLine(x + 9, y - 9, x + 15, y, GxEPD_BLACK);
        display.drawLine(x + 15, y, x + 9, y + 9, GxEPD_BLACK);
        break;
    case Screen::Recorder:
        display.drawRoundRect(x - 5, y - 14, 11, 19, 5, GxEPD_BLACK);
        display.drawRoundRect(x - 9, y - 5, 19, 14, 6, GxEPD_BLACK);
        display.drawFastVLine(x, y + 9, 6, GxEPD_BLACK);
        display.drawFastHLine(x - 5, y + 14, 11, GxEPD_BLACK);
        break;
    case Screen::Video:
        display.drawRoundRect(x - 15, y - 11, 31, 23, 3, GxEPD_BLACK);
        display.fillTriangle(x - 4, y - 7, x - 4, y + 7, x + 7, y, GxEPD_BLACK);
        for (int dy = -7; dy <= 7; dy += 7) {
            display.fillRect(x - 12, y + dy - 1, 3, 3, GxEPD_BLACK);
            display.fillRect(x + 10, y + dy - 1, 3, 3, GxEPD_BLACK);
        }
        break;
    case Screen::Files:
        display.drawRoundRect(x - 15, y - 6, 31, 18, 2, GxEPD_BLACK);
        display.drawLine(x - 13, y - 6, x - 13, y - 11, GxEPD_BLACK);
        display.drawFastHLine(x - 13, y - 11, 10, GxEPD_BLACK);
        display.drawLine(x - 3, y - 11, x + 1, y - 6, GxEPD_BLACK);
        break;
    case Screen::Calculator:
        display.drawRoundRect(x - 11, y - 14, 22, 28, 3, GxEPD_BLACK);
        display.drawRect(x - 7, y - 10, 14, 5, GxEPD_BLACK);
        for (int row = 0; row < 2; ++row) {
            for (int column = 0; column < 3; ++column) {
                display.fillRect(x - 7 + column * 5, y - 1 + row * 6, 3, 3, GxEPD_BLACK);
            }
        }
        break;
    case Screen::Sms:
        display.drawRoundRect(x - 15, y - 10, 31, 21, 2, GxEPD_BLACK);
        display.drawLine(x - 13, y - 8, x, y + 2, GxEPD_BLACK);
        display.drawLine(x, y + 2, x + 13, y - 8, GxEPD_BLACK);
        break;
    case Screen::Mesh:
        display.fillCircle(x, y - 7, 2, GxEPD_BLACK);
        display.drawLine(x, y - 5, x - 8, y + 12, GxEPD_BLACK);
        display.drawLine(x, y - 5, x + 8, y + 12, GxEPD_BLACK);
        display.drawFastHLine(x - 5, y + 5, 11, GxEPD_BLACK);
        display.drawFastHLine(x - 11, y + 12, 23, GxEPD_BLACK);
        display.drawLine(x - 8, y - 12, x - 11, y - 3, GxEPD_BLACK);
        display.drawLine(x + 8, y - 12, x + 11, y - 3, GxEPD_BLACK);
        break;
    case Screen::Contacts:
        display.drawRoundRect(x - 13, y - 13, 26, 26, 3, GxEPD_BLACK);
        display.drawCircle(x, y - 5, 4, GxEPD_BLACK);
        display.drawRoundRect(x - 7, y + 1, 15, 8, 3, GxEPD_BLACK);
        break;
    case Screen::Notepad:
        display.drawRoundRect(x - 11, y - 14, 23, 28, 2, GxEPD_BLACK);
        for (int row = -6; row <= 6; row += 6) display.drawFastHLine(x - 6, y + row, 13, GxEPD_BLACK);
        break;
    case Screen::Calendar:
        display.drawRoundRect(x - 14, y - 11, 29, 24, 2, GxEPD_BLACK);
        display.drawFastHLine(x - 13, y - 4, 27, GxEPD_BLACK);
        display.drawFastVLine(x - 7, y - 15, 8, GxEPD_BLACK);
        display.drawFastVLine(x + 7, y - 15, 8, GxEPD_BLACK);
        display.fillRect(x - 3, y + 1, 7, 7, GxEPD_BLACK);
        break;
    case Screen::About:
        display.drawCircle(x, y, 13, GxEPD_BLACK);
        display.fillCircle(x, y - 6, 1, GxEPD_BLACK);
        display.fillRect(x - 1, y - 1, 3, 8, GxEPD_BLACK);
        break;
    case Screen::Clock:
        display.drawCircle(x, y, 13, GxEPD_BLACK);
        display.drawFastVLine(x, y - 8, 9, GxEPD_BLACK);
        display.drawLine(x, y, x + 7, y + 3, GxEPD_BLACK);
        break;
    case Screen::Weather:
        drawWeatherIcon(Weather::Icon::PartlyCloudy, x - 15, y - 13);
        break;
    case Screen::Web:
        display.drawCircle(x, y, 13, GxEPD_BLACK);
        display.drawFastHLine(x - 12, y, 25, GxEPD_BLACK);
        display.drawRoundRect(x - 5, y - 12, 11, 25, 5, GxEPD_BLACK);
        break;
    case Screen::Gemini:
        display.drawFastHLine(x - 11, y - 10, 23, GxEPD_BLACK);
        display.drawFastHLine(x - 11, y + 10, 23, GxEPD_BLACK);
        display.fillRect(x - 7, y - 9, 3, 19, GxEPD_BLACK);
        display.fillRect(x + 5, y - 9, 3, 19, GxEPD_BLACK);
        display.drawLine(x - 14, y - 13, x - 11, y - 10, GxEPD_BLACK);
        display.drawLine(x + 14, y - 13, x + 11, y - 10, GxEPD_BLACK);
        display.drawLine(x - 14, y + 13, x - 11, y + 10, GxEPD_BLACK);
        display.drawLine(x + 14, y + 13, x + 11, y + 10, GxEPD_BLACK);
        break;
    case Screen::PowerOff:
        display.drawCircle(x, y + 2, 13, GxEPD_BLACK);
        display.fillRect(x - 4, y - 14, 9, 8, GxEPD_WHITE);
        display.drawFastVLine(x, y - 15, 16, GxEPD_BLACK);
        break;
    case Screen::Home:
    case Screen::Storage:
    case Screen::BatteryLog:
    case Screen::DisplayTest:
    case Screen::NetworkDiagnostics:
    case Screen::Ntp:
    case Screen::ManualClock:
    case Screen::WeatherPlace:
    case Screen::AudioSettings:
    case Screen::MeshSettings:
    case Screen::TileOrder:
    case Screen::Locked:
        break;
    }
}

void drawHomeClock()
{
    display.setTextSize(HomeValueTextSize);
    drawLine(HomeValueY, displayedClock.time);
    display.setTextSize(1);
    display.setCursor(12, HomeClockTop + 29);
    if (displayedClock.source == DeviceClock::Source::Unsynced) {
        display.print("Waiting for sync");
    } else {
        display.printf("%s  %s", displayedClock.weekday, displayedClock.date);
    }
    drawHomeWeather();
    display.setTextSize(1);
}

void drawLockClock()
{
    drawCenteredText(55, 5, displayedClock.time);
    char dateAndDay[15];
    if (displayedClock.source == DeviceClock::Source::Unsynced) {
        drawCenteredText(106, 1, "Waiting for time sync");
    } else {
        snprintf(dateAndDay, sizeof(dateAndDay), "%s %s", displayedClock.weekday, displayedClock.date);
        drawCenteredText(106, 2, dateAndDay);
    }
}

void drawClockReadout()
{
    if (clockTools.page() != ClockTools::Page::Clock) {
        clockTools.drawReadout(display);
        return;
    }
    char time[9];
    DeviceClock::formatWithSeconds(displayedClock, time);
    drawCenteredText(ClockReadoutTop, 4, time);
}

void drawClock()
{
    clockTools.draw(display);
    if (clockTools.page() != ClockTools::Page::Clock) return;
    drawClockReadout();
    char date[15];
    snprintf(date, sizeof(date), "%s %s", displayedClock.weekday, displayedClock.date);
    drawCenteredText(120, 2, date);
    display.drawFastHLine(12, 150, display.width() - 24, GxEPD_BLACK);
    display.setTextSize(1);
    drawLine(164, String("Time zone: ") + (displayedClock.zone[0] ? displayedClock.zone : "--"));
    drawLine(182, String("Time source: ") + DeviceClock::sourceLabel(displayedClock.source));
}

void drawWeatherForecast(const Weather::Snapshot& snapshot, int top, int rowHeight)
{
    if (!snapshot.forecast.front().date) {
        drawCenteredText(top + 29, 1, "No saved forecast");
        return;
    }

    display.drawFastHLine(22, top, 196, GxEPD_BLACK);
    display.setTextSize(1);
    display.setCursor(22, top + 7);
    display.print("Date");
    display.setCursor(65, top + 7);
    display.print("Forecast");
    display.setCursor(158, top + 7);
    display.print("Low/High C");
    int y = top + 22;
    for (const auto& day : snapshot.forecast) {
        display.setCursor(22, y);
        display.printf("%02u.%02u.", static_cast<unsigned>(day.date % 100),
                       static_cast<unsigned>(day.date / 100 % 100));
        display.setCursor(65, y);
        display.print(Weather::condition(day.code).label);
        char range[14];
        snprintf(range, sizeof(range), "%ld/%ld",
                 lround(day.lowTenths / 10.0), lround(day.highTenths / 10.0));
        display.setCursor(218 - 6 * static_cast<int>(strlen(range)), y);
        display.print(range);
        y += rowHeight;
    }
}

void drawWeatherSource(uint32_t utc, int y)
{
    const time_t downloaded = utc;
    struct tm local{};
    char timestamp[40];
    if (localtime_r(&downloaded, &local) &&
        strftime(timestamp, sizeof(timestamp), "Saved %d.%m.%Y %H:%M  Open-Meteo", &local)) {
        drawCenteredText(y, 1, timestamp);
    }
}

void drawWeatherPlaceName(int y)
{
    const char* place = Weather::snapshotPlaceName();
    char placeLabel[34];
    snprintf(placeLabel, sizeof(placeLabel), strlen(place) > 33 ? "%.30s..." : "%s", place);
    drawCenteredText(y, 1, placeLabel);
}

void drawLockWeather()
{
    const auto& snapshot = Weather::snapshot();
    const auto& weather = snapshot.current;
    display.drawRoundRect(12, 132, 216, 137, 5, GxEPD_BLACK);
    if (!weather.downloadedUtc) {
        drawCenteredText(180, 2, "No saved weather");
        drawCenteredText(209, 1, Weather::usesGps() ? "Requires Wi-Fi and a GPS fix" :
                                                   "Connect to Wi-Fi to download");
        return;
    }

    drawWeatherPlaceName(141);
    char temperature[16];
    snprintf(temperature, sizeof(temperature), "%.1f C", weather.temperatureTenths / 10.0);
    drawCenteredText(154, 2, temperature);
    drawCenteredText(175, 1, Weather::condition(weather.code).label);
    drawWeatherForecast(snapshot, 188, 14);
    drawWeatherSource(weather.downloadedUtc, 254);
}

void drawWeather()
{
    const auto& snapshot = Weather::snapshot();
    const auto& weather = snapshot.current;
    display.drawRoundRect(12, 49, 216, 99, 5, GxEPD_BLACK);
    if (!weather.downloadedUtc) {
        drawCenteredText(75, 2, "No saved weather");
        drawCenteredText(109, 1, Weather::usesGps() ? "Requires Wi-Fi and a GPS fix" :
                                                   "Connect to Wi-Fi to download");
        return;
    }

    drawWeatherPlaceName(62);
    const auto condition = Weather::condition(weather.code);
    char temperature[16];
    snprintf(temperature, sizeof(temperature), "%.1f C", weather.temperatureTenths / 10.0);
    const int left = (display.width() - 34 - 18 * static_cast<int>(strlen(temperature))) / 2;
    drawWeatherIcon(condition.icon, left, 83);
    display.setTextSize(3);
    display.setCursor(left + 34, 84);
    display.print(temperature);
    drawCenteredText(122, 1, condition.label);
    drawWeatherForecast(snapshot, 164, 23);
    drawWeatherSource(weather.downloadedUtc, 264);
}

void drawHome()
{
    const int first = firstAppOnPage();
    const int end = endOfAppPage(first);
    for (int i = first; i < end; ++i) {
        const Ui::Rect card = appCard(i - first);
        display.drawRoundRect(card.x, card.y, card.width, card.height, 5, GxEPD_BLACK);
        if (i == selectedApp) {
            display.drawRoundRect(card.x + 3, card.y + 3, card.width - 6, card.height - 6,
                                  3, GxEPD_BLACK);
        }
        const Screen app = appScreen(homeLayout.appAt(i));
        drawAppIcon(app, card.x + 27, card.y + card.height / 2);
        display.setTextSize(2);
        if (app == Screen::Radio) {
            display.setCursor(card.x + 53, card.y + 6);
            display.print("Internet");
            display.setCursor(card.x + 53, card.y + 24);
            display.print("Radio");
        } else {
            display.setCursor(card.x + 53, card.y + (card.height - 16) / 2);
            display.print(screenName(app));
        }
    }
    if (first > 0) {
        Ui::button(display, PreviousApps, "Q Prev");
    }
    if (end < AppCount) {
        Ui::button(display, NextApps, "P Next");
    }
    char position[20];
    snprintf(position, sizeof(position), "%d-%d / %d", first + 1, end, AppCount);
    drawCenteredText(228, 1, position);
    drawHomeClock();
    drawLine(305, keypadReady ? "W/S Browse   Enter Open" : "Tap an app to open");
}

Ui::Rect inboxCard(unsigned index)
{
    return {12, 58 + 76 * static_cast<int>(index), 216, 64};
}

void drawMessages()
{
    const unsigned counts[] = {smsMenu.unreadCount(), MeshRadio::unreadCount()};
    for (unsigned i = 0; i < MessageInboxes.size(); ++i) {
        const Screen inbox = MessageInboxes[i];
        const Ui::Rect card = inboxCard(i);
        display.drawRoundRect(card.x, card.y, card.width, card.height, 5, GxEPD_BLACK);
        if (inbox == selectedInbox) {
            display.drawRoundRect(card.x + 3, card.y + 3, card.width - 6, card.height - 6, 3, GxEPD_BLACK);
        }
        drawAppIcon(inbox, card.x + 27, card.y + card.height / 2);
        display.setTextSize(2);
        display.setCursor(card.x + 53, card.y + 13);
        display.print(inbox == Screen::Sms ? "SMS" : "LoRa");
        display.setTextSize(1);
        display.setCursor(card.x + 53, card.y + 39);
        display.printf("%u unread", counts[i]);
    }
    if (keypadReady) {
        drawLine(293, "W/S Select   Enter Open");
        drawLine(306, "J SMS   K LoRa   Del Home");
    }
}

void printMessagesStatus()
{
    Serial.printf("Messages | SMS unread: %u | LoRa unread: %u | Selected: %s\n",
                  smsMenu.unreadCount(), MeshRadio::unreadCount(), selectedInbox == Screen::Sms ? "SMS" : "LoRa");
}

String batteryValue(int value)
{
    return value < 0 ? String("--") : String(value);
}

void drawDiagnostics()
{
    display.setTextSize(1);
    drawLine(50, "A7682E: " + diagnostics.modem);
    drawLine(62, "SIM: " + diagnostics.sim);
    drawLine(74, "LTE: " + diagnostics.lte);
    drawLine(86, String("Radio: ") + diagnostics.radio);
    drawLine(100, String("LoRa: ") + MeshRadio::status());
    display.setCursor(12, 113);
    display.print("Battery: ");
    if (power.voltageMv >= 0) display.printf("%d.%03d V", power.voltageMv / 1000, power.voltageMv % 1000);
    else display.print("-- V");
    display.setCursor(126, 113);
    if (power.currentKnown) display.printf("Avg: %+d mA", power.averageCurrentMa);
    else display.print("Avg: -- mA");
    drawLine(124, "Raw: " + batteryValue(power.gaugePercent) + "% " + batteryValue(power.remainingMah) +
                  "mAh Est: " + batteryValue(power.estimatedMah) + "mAh");
    drawLine(135, "Gauge full: " + batteryValue(power.fullChargeMah) + " Design: " + batteryValue(power.designMah) + " mAh");
    display.setCursor(12, 146);
    display.printf("Default: %d mAh", BatteryCalibration::DefaultMah);
    display.setCursor(180, 146);
    display.print(chargeLabel());
    drawLine(157, "Ref: " + batteryValue(power.fullReferenceMah > 0 ? power.fullReferenceMah : -1) +
                  " mAh  " + (power.fromFull ? "From full" : "Provisional"));
    drawLine(168, "Last: " + batteryValue(power.lastDischargeMah) + " mAh");
    if (power.calibrationSamples >= 0) {
        display.setCursor(112, 168);
        display.printf("Cycles: %lu%s", static_cast<unsigned long>(power.dischargeTotal),
                       power.calibrationSaved ? "" : " !");
    }
    display.drawFastHLine(12, 179, display.width() - 24, GxEPD_BLACK);
    drawLine(184, String("GPS: ") + Gps::label(displayedGps.state));
    if (displayedGps.state == Gps::State::Acquiring || displayedGps.state == Gps::State::Fixed) {
        drawLine(195, "Satellites used: " + String(displayedGps.satellites));
    } else {
        drawLine(195, "Satellites used: --");
    }
    if (displayedGps.state == Gps::State::Fixed) {
        display.setCursor(12, 206);
        display.printf("Latitude:   %.5f", displayedGps.latitudeE5 / 100000.0);
        display.setCursor(12, 217);
        display.printf("Longitude:  %.5f", displayedGps.longitudeE5 / 100000.0);
    }
    drawLine(232, String("Time: ") + DeviceClock::sourceLabel(displayedClock.source));
    Ui::button(display, RefreshButton, "R Tests");
    Ui::button(display, NetworkTestsButton, "C Network");
    const bool pinRequired = diagnostics.sim == "SIM PIN";
    Ui::button(display, CellularButton, pinRequired ? "S Unlock" : "L Cellular");
    display.setCursor(160, 232);
    display.print(CardRecordings::mounted() ? "microSD: OK" : "No microSD");
    Ui::button(display, BatteryLogButton, "B Battery");
    Ui::button(display, StorageButton, "K Storage");
    Ui::button(display, DisplayTestButton, "V Display");
}

void refreshBatteryGraph(unsigned hours, BatteryHistory::Metric metric)
{
    BatteryHistory::loadGraph(hours, DeviceClock::utcNow(), esp_timer_get_time() / 1000000, metric);
    redraw = true;
}

void drawBatteryGraph()
{
    const auto& graph = BatteryHistory::graph();
    const char* unit = BatteryHistory::unit(graph.metric);
    display.setTextSize(1);
    if (!graph.count) {
        display.setCursor(12, 65);
        display.printf("Last %uh   %s", graph.hours, unit);
        drawLine(110, graph.error ? graph.error : "No readings in this time range.");
        drawLine(130, graph.error ? "Check microSD and tap Refresh." :
                 graph.bootOnly ? "Clock unset. This boot only." : "Try another unit or time range.");
    } else {
        display.setTextSize(2);
        display.setCursor(12, 48);
        display.printf("%d%s", graph.points[0].value, unit);
        display.setTextSize(1);
        display.setCursor(12, 68);
        const unsigned minutes = graph.points[0].ageSeconds / 60;
        if (minutes >= 60) display.printf("%uh %um ago", minutes / 60, minutes % 60);
        else if (minutes) display.printf("%um ago", minutes);
        else display.print("Just now");
        display.setCursor(116, 44);
        display.printf("%uh | %u sample%s", graph.hours, graph.count, graph.count == 1 ? "" : "s");
        display.setCursor(116, 56);
        display.printf("Low  %d%s", graph.low, unit);
        display.setCursor(116, 68);
        display.printf("High %d%s", graph.high, unit);

        constexpr int left = 52, width = 168, bottom = 185, height = 96;
        const unsigned span = graph.hours * 3600;
        for (int tick = 0; tick <= 4; ++tick) {
            const int y = bottom - tick * height / 4;
            const int value = graph.axisMin + tick * graph.step;
            display.setCursor(10, y - 4);
            if (graph.metric == BatteryHistory::Metric::Percent) display.printf("%5d%%", value);
            else display.printf("%6d", value);
            const bool zero = value == 0 && graph.metric == BatteryHistory::Metric::Current;
            for (int x = left; x <= left + width; x += zero ? 2 : 4) display.drawPixel(x, y, GxEPD_BLACK);
        }
        const int steps = graph.hours == 6 ? 3 : 4;
        for (int tick = 0; tick <= steps; ++tick) {
            const int x = left + tick * width / steps;
            for (int py = bottom - height; py <= bottom; py += 4) display.drawPixel(x, py, GxEPD_BLACK);
            display.setCursor(x - 10, bottom + 16);
            if (tick == steps) display.print("Now");
            else if (graph.hours == 1) display.printf("-%dm", (steps - tick) * 15);
            else display.printf("-%uh", (steps - tick) * graph.hours / steps);
        }
        int previousX = 0, previousY = 0;
        for (unsigned i = 0; i < graph.count; ++i) {
            const auto& point = graph.points[i];
            const int x = left + width - (point.ageSeconds * width + span / 2) / span;
            const int y = bottom - ((point.value - graph.axisMin) * height + 2 * graph.step) / (4 * graph.step);
            if (point.joinNewer) {
                display.drawLine(x, y, previousX, previousY, GxEPD_BLACK);
                display.drawLine(x, y + 1, previousX, previousY + 1, GxEPD_BLACK);
            }
            display.fillRect(x - 1, y - 1, 3, 3, GxEPD_BLACK);
            if (point.battery) {
                const int bar = point.joinNewer && graph.points[i - 1].battery ? previousX - x + 1 : 1;
                display.fillRect(x, bottom + 6, bar, 5, GxEPD_BLACK);
            }
            previousX = x;
            previousY = y;
        }
        display.fillRect(12, 224, 16, 5, GxEPD_BLACK);
        display.setCursor(34, 223);
        display.print("On battery");
        display.setCursor(110, 223);
        if (graph.bootOnly) display.print("This boot only");
        else if (graph.truncated) display.print("Latest samples only");
        else display.print("Every 5 min");
    }
    display.setCursor(12, 256);
    display.print("M");
    for (unsigned i = 0; i < unsigned(BatteryHistory::Metric::Count); ++i) {
        const auto metric = static_cast<BatteryHistory::Metric>(i);
        Ui::button(display, GraphMetrics[i], BatteryHistory::unit(metric), graph.metric == metric);
    }
    Ui::button(display, GraphList, "G List");
    Ui::button(display, GraphRange, graph.hours == 24 ? "T 6h" : graph.hours == 6 ? "T 1h" : "T 24h");
    Ui::button(display, GraphRefresh, "R Refresh");
}

void drawBatteryLog()
{
    if (graphVisible) {
        drawBatteryGraph();
        return;
    }
    const auto& page = BatteryHistory::page();
    display.setTextSize(1);
    drawLine(45, BatteryHistory::status());
    display.setCursor(162, 45);
    display.print("Every 5 min");
    if (!page.count) {
        drawLine(113, "No readings to show.");
        drawLine(131, "Check microSD and tap Latest.");
    }
    for (unsigned i = 0; i < page.count; ++i) {
        const int y = 63 + i * 30;
        display.drawFastHLine(12, y - 5, 216, GxEPD_BLACK);
        if (!page.rows[i][0]) {
            drawLine(y, "Incomplete sample");
            continue;
        }
        char row[BatteryHistory::RowSize];
        strcpy(row, page.rows[i]);
        char* rest = row;
        const char* field[9];
        for (auto& f : field) {
            const char* value = strsep(&rest, ",");
            f = value && *value ? value : "--";
        }
        const time_t utc = strtoll(field[0], nullptr, 10);
        tm local{};
        char stamp[18];
        if (utc > 0 && localtime_r(&utc, &local)) {
            strftime(stamp, sizeof(stamp), "%d.%m.%y %H:%M", &local);
        } else {
            snprintf(stamp, sizeof(stamp), "Up %.10s s", field[1]);
        }
        display.setCursor(12, y);
        display.printf("%-16s %-9.9s %5.5s%%", stamp, field[2], field[6]);
        display.setCursor(12, y + 12);
        display.printf("%5.5s mV  %6.6s mA  %5.5s mAh", field[3], field[4], field[5]);
    }
    if (page.newer) Ui::button(display, LogNewer, "Q Newer");
    Ui::button(display, LogGraph, "G Graph");
    if (page.older) Ui::button(display, LogOlder, "P Older");
    Ui::button(display, LogBack, "Del Back");
    Ui::button(display, LogLatest, "R Latest");
}

void drawCellular()
{
    display.setTextSize(1);
    drawLine(53, "SIM: " + diagnostics.sim);
    drawLine(71, String("Mode: ") + cellularModeLabel());
    drawLine(89, String("Radio: ") + diagnostics.radio);
    drawLine(107, "LTE: " + diagnostics.lte);
    drawLine(122, "SIM number");
    drawLine(133, subscriberNumbers[0].isEmpty() ? String(subscriberNumberStatus) : subscriberNumbers[0]);
    if (!subscriberNumbers[1].isEmpty()) drawLine(144, subscriberNumbers[1]);
    drawLine(157, "LTE data address");
    if (cellularAddress.isEmpty()) {
        drawLine(168, "None assigned");
    } else {
        drawLine(168, cellularAddress.substring(0, 36));
        if (cellularAddress.length() > 36) drawLine(179, cellularAddress.substring(36));
    }
    drawLine(189, cellularNotice);
    if (diagnostics.sim == "READY" && modemRailEnabled) {
        Ui::button(display, CellularAuto, "A Auto", cellularMode == CellularMode::Auto);
        Ui::button(display, CellularLte, "L LTE only", cellularMode == CellularMode::Lte);
        drawLine(249, "The modem saves the selected mode.");
    }
    Ui::button(display, CellularBack, "Back");
    Ui::button(display, CellularRefresh, "Refresh");
    drawLine(308, "Del Back   Enter Refresh");
}

void drawPowerOff()
{
    if (powerOffChoice == PowerOffChoice::Shutdown) {
        drawAppIcon(Screen::PowerOff, display.width() / 2, 107);
        drawCenteredText(142, 2, lowBatteryShutdown ? "Low battery" : "Powered off");
        if (lowBatteryShutdown) {
            drawCenteredText(169, 1, "Powered off. Connect USB to charge.");
            drawCenteredText(186, 1, "Press RESET after charging.");
        } else {
            drawCenteredText(169, 1, "Press RESET to start again.");
        }
        return;
    }

    drawAppIcon(Screen::PowerOff, display.width() / 2, 90);
    drawCenteredText(122, 2, "Power off?");
    drawCenteredText(151, 1, "Device will enter deep sleep.");
    drawCenteredText(166, 1, "Press RESET to start again.");
    drawCenteredText(188, 1, "Unsaved recordings will be lost.");
    Ui::button(display, PowerOffCancel, "Cancel");
    Ui::button(display, PowerOffConfirm, "Power off");
    const auto selected = powerOffChoice == PowerOffChoice::Cancel ? PowerOffCancel : PowerOffConfirm;
    display.drawRoundRect(selected.x + 3, selected.y + 3, selected.width - 6, selected.height - 6, 2, GxEPD_BLACK);
    drawCenteredText(303, 1, "A/D Select   Enter   Del Back");
}

void renderVideo(VideoPlayer& video)
{
    if (!video.frameDue()) return;
    MeshRadio::flushInbox();
    display.setRotation(video.landscape() ? 1 : 0);
    if (video.fullRefresh()) display.setFullWindow();
    else display.setPartialWindow(0, 0, display.width(), display.height());
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        video.draw(display);
    } while (display.nextPage());
    display.powerOff();
    display.setRotation(0);
    video.presented();
}

void renderIfNeeded()
{
    const bool locked = screen == Screen::Locked;
    const bool callOverlay = !lowBatteryShutdown && showingCallOverlay();
    if (isFileScreen(screen) && files.video().active()) {
        // Restore the portrait UI on the first frame after fullscreen playback.
        fullRedraw = redraw = true;
        if (callOverlay) files.stopVideo("Video stopped for call.");
        else if (const char* result = files.video().update()) files.stopVideo(result);
        else {
            renderVideo(files.video());
            return;
        }
    }
    if (screen == Screen::DisplayTest && displayTest.running()) {
        if (callOverlay) displayTest.stop();
        else displayTest.step(display);
        if (displayTest.running()) return;
        // Clear the last pattern and restore the whole UI, including its header.
        fullRedraw = redraw = true;
    }
    const bool clockApp = screen == Screen::Clock && !callOverlay;
    const bool drawReadout = readoutRedraw && !callOverlay;
    if ((!redraw && !headerRedraw && !drawReadout) || (!fullRedraw && millis() - lastDraw < 90)) {
        return;
    }

    // A page turn replaces every label on the e-paper. Keep selection moves on the same page fast.
    static int displayedSettingsFirst = -1;
    const int first = callOverlay ? -1 :
                      screen == Screen::Settings ? settings.firstRowOnPage() :
                      screen == Screen::TileOrder ? homeLayout.firstRowOnPage() :
                      screen == Screen::MeshSettings ? meshMenu.firstRowOnPage() : -1;
    const bool pageTurn = first >= 0 && first != displayedSettingsFirst;
    const bool wholeScreen = fullRedraw || pageTurn || partialRefreshes >= (clockApp ? 60 : 12);
    const bool drawScreenBody = wholeScreen || redraw || (drawReadout && headerRedraw);
    if (drawScreenBody && !callOverlay && screen == Screen::Mesh) {
        meshMenu.markVisibleRead();
        updateStatusBar();
    }
    // Radio polling in the e-paper BUSY callback only updates the in-memory inbox.
    MeshRadio::flushInbox();
    const bool drawScreenHeader = wholeScreen || headerRedraw;
    if (wholeScreen) {
        display.setFullWindow();
        partialRefreshes = 0;
    } else {
        const bool computing = screen == Screen::Calculator;
        const int readoutTop = computing ? Calculator::ReadoutTop :
                               clockApp ? ClockReadoutTop : locked ? LockClockTop : HomeClockTop;
        const int readoutHeight = computing ? Calculator::ReadoutHeight :
                                  clockApp ? ClockReadoutHeight : locked ? LockClockHeight : HomeClockHeight;
        const int top = drawScreenHeader ? 0 : (drawScreenBody ? HeaderHeight : readoutTop);
        const int bottom = drawScreenBody ? display.height() :
                           drawReadout ? readoutTop + readoutHeight : HeaderHeight;
        display.setPartialWindow(0, top, display.width(), bottom - top);
        ++partialRefreshes;
    }
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        if (drawScreenHeader && powerOffChoice != PowerOffChoice::Shutdown) {
            drawHeader();
        }
        if (drawScreenBody && callOverlay) {
            phoneMenu.draw(display);
        } else if (drawScreenBody) {
            switch (screen) {
            case Screen::Home: drawHome(); break;
            case Screen::Messages: drawMessages(); break;
            case Screen::Wifi: wifi.draw(display); break;
            case Screen::Bluetooth: BluetoothMenu::draw(display); break;
            case Screen::Diagnostics: drawDiagnostics(); break;
            case Screen::Storage:
                StorageInfo::draw(display);
                Ui::button(display, LogBack, "Del Back");
                Ui::button(display, LogLatest, "R Refresh");
                break;
            case Screen::BatteryLog: drawBatteryLog(); break;
            case Screen::NetworkDiagnostics: networkDiagnostics.draw(display); break;
            case Screen::DisplayTest: displayTest.draw(display); break;
            case Screen::SimPin: simPinMenu.draw(display); break;
            case Screen::Cellular: drawCellular(); break;
            case Screen::Phone: phoneMenu.draw(display); break;
            case Screen::Sms: smsMenu.draw(display); break;
            case Screen::Settings: settings.draw(display); break;
            case Screen::Ntp: ntpMenu.draw(display); break;
            case Screen::ManualClock: manualClockMenu.draw(display); break;
            case Screen::WeatherPlace: weatherMenu.draw(display); break;
            case Screen::Weather: drawWeather(); break;
            case Screen::AudioSettings:
            case Screen::Recorder:
            case Screen::Radio: audio.draw(display); break;
            case Screen::Notifications: notifications.draw(display); break;
            case Screen::Files:
            case Screen::Video: files.draw(display); break;
            case Screen::Export: exportMenu.draw(display); break;
            case Screen::Calculator: calculator.draw(display); break;
            case Screen::Mesh:
            case Screen::MeshSettings: meshMenu.draw(display); break;
            case Screen::Contacts: contactsMenu.draw(display); break;
            case Screen::About: drawBrand(61); break;
            case Screen::Clock: drawClock(); break;
            case Screen::Notepad: notepad.draw(display); break;
            case Screen::Calendar: calendar.draw(display); break;
            case Screen::Reminders: calendar.drawAlerts(display, clockTools.countdownAlert()); break;
            case Screen::TileOrder:
                homeLayout.draw(display, [](Home::App app) { return screenName(appScreen(app)); });
                break;
            case Screen::Web:
            case Screen::Gemini: webReader.draw(display); break;
            case Screen::PowerOff: drawPowerOff(); break;
            case Screen::Locked:
                drawLockClock();
                drawLockWeather();
                MeshMenu::drawLock(display, lockSleep.powerSaving);
                break;
            }
        } else if (drawReadout) {
            if (locked) {
                drawLockClock();
            } else if (screen == Screen::Calculator) {
                calculator.drawReadout(display);
            } else if (clockApp) {
                drawClockReadout();
            } else {
                drawHomeClock();
            }
        }
    } while (display.nextPage());
    display.powerOff();
    if (headerRedraw) {
        printStatusBar();
    }
    lastDraw = millis();
    displayedPage = wifi.page();
    if (pageTurn) Serial.printf("UI | %s | Full refresh from row %d\n", screenName(screen), first + 1);
    displayedSettingsFirst = first;
    fullRedraw = false;
    redraw = false;
    headerRedraw = false;
    readoutRedraw = false;
}

void updateClockDisplay(bool force = false)
{
    if (!force && millis() - lastClockRead < 500) {
        return;
    }
    lastClockRead = millis();
    const auto clock = DeviceClock::reading();
    const bool sourceChanged = clock.source != displayedClock.source;
    const bool minuteChanged = strcmp(clock.time, displayedClock.time) != 0;
    const bool dateChanged = strcmp(clock.date, displayedClock.date) != 0;
    if (screen == Screen::Home || screen == Screen::Locked) {
        readoutRedraw |= sourceChanged || minuteChanged || dateChanged;
    } else if (screen == Screen::Clock && clockTools.page() == ClockTools::Page::Clock) {
        redraw |= sourceChanged || dateChanged || strcmp(clock.zone, displayedClock.zone) != 0;
        readoutRedraw |= minuteChanged || clock.second != displayedClock.second;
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

void reportDiagnostics()
{
    updateStatusBar(true);
    Serial.printf("Diagnostics | A7682E: %s | SIM: %s | LTE: %s | Radio: %s | LoRa: %s | Keypad: %s | Display: %dx%d\n",
                  diagnostics.modem.c_str(), diagnostics.sim.c_str(), diagnostics.lte.c_str(), diagnostics.radio, MeshRadio::status(),
                  keypadReady ? "OK" : "unavailable", display.width(), display.height());
    if (screen == Screen::Diagnostics || screen == Screen::Cellular) {
        redraw = true;
    }
}

bool modemSupplyAlreadyOn()
{
    constexpr uint8_t railBit = 1U << (Board::ModemPower % 8);
    constexpr uint8_t port = Board::ModemPower / 8;
    const int direction = BoardIO::readRegister(Board::ExpanderAddress, 0x06 + port);
    const int output = BoardIO::readRegister(Board::ExpanderAddress, 0x02 + port);
    return direction >= 0 && output >= 0 && !(direction & railBit) && (output & railBit);
}

void refreshDiagnostics(bool preserveLiveModem = false)
{
    Status status;
    if (checkModem(status)) {
        // A warm ESP32 restart can leave the A7682E and its unlocked SIM running.
        modemKeptForLte |= preserveLiveModem && status.sim == "READY";
        if (!modemKeptForLte) shutdownModem();
    }
    diagnostics = status;
    reportDiagnostics();
}

void printCellularDetails()
{
    Status status;
    const bool modemResponded = checkModem(status);
    if (status.sim == "READY") {
        modemKeptForLte = true;
        queryModem("AT+CEER", 1500, "+CEER:");
        queryModem("AT+CFUN?", 1500, "+CFUN:");
        queryModem("AT+COPS?", 1500, "+COPS:");
        queryModem("AT+CSQ", 1500, "+CSQ:");
        queryModem("AT+CNMP?", 1500, "+CNMP:");
        queryModem("AT+CNBP?", 1500, "+CNBP:");
        queryModem("AT+CREG?", 1500, "+CREG:");
        queryModem("AT+CEREG=?", 1500, "+CEREG:");
    } else if (modemResponded && !modemKeptForLte) {
        shutdownModem();
    }
    diagnostics = status;
    reportDiagnostics();
}

void reportCellular()
{
    Serial.printf("Cellular | Mode: %s | LTE: %s | Address: %s\n", cellularModeLabel(), diagnostics.lte.c_str(),
                  cellularAddress.isEmpty() ? "none" : "assigned");
    redraw = true;
}

void refreshCellular()
{
    cellularRefreshPending = false;
    cellularAddress = "";
    subscriberNumbers = {};
    subscriberNumberStatus = "Unavailable";
    cellularMode = CellularMode::Unknown;
    cellularNotice = "";
    Status status;
    const bool modemResponded = checkModem(status);
    diagnostics = status;
    if (status.sim == "READY") {
        modemKeptForLte = true;
        cellularMode = readCellularMode();
        cellularAddress = readCellularAddress();
        readSubscriberNumbers();
    } else if (modemResponded) {
        if (!modemKeptForLte) shutdownModem();
        cellularNotice = status.sim == "SIM PIN" ? "Unlock SIM in Diagnostics first." : "SIM unavailable.";
    } else {
        cellularNotice = "Modem unavailable.";
    }
    reportDiagnostics();
    reportCellular();
}

void selectCellularMode(CellularMode requested)
{
    if (diagnostics.sim != "READY" || !modemRailEnabled || cellularRefreshPending) return;
    cellularMode = readCellularMode();
    if (cellularMode != requested) {
        cellularNotice = "Changing mode...";
        cellularAddress = "";
        redraw = true;
        renderIfNeeded();
        queryModem(requested == CellularMode::Lte ? "AT+CNMP=38" : "AT+CNMP=2", 10000);
    }
    refreshCellular();
    if (cellularMode != requested) {
        cellularNotice = "Could not confirm mode change.";
        Serial.println("Cellular | Mode change unconfirmed");
    }
}

void updateLteDiagnostics()
{
    constexpr uint32_t LteRefreshIntervalMs = 5000;
    if (!modemKeptForLte || diagnostics.sim != "READY" ||
        millis() - lastLteRead < LteRefreshIntervalMs) return;

    const String previous = diagnostics.lte;
    const char* previousRadio = diagnostics.radio;
    readLteRegistration(diagnostics);
    const bool changed = previous != diagnostics.lte || strcmp(previousRadio, diagnostics.radio) != 0;
    if (changed) {
        if (previous != diagnostics.lte && diagnostics.lte == "Registration denied") {
            queryModem("AT+CEER", 1500, "+CEER:");
        }
        reportDiagnostics();
    }
    if (screen == Screen::Cellular) {
        const String address = readCellularAddress();
        if (changed || address != cellularAddress) {
            cellularAddress = address;
            reportCellular();
        }
    }
}

void detachUsbSerial()
{
    if (!usbDetached) {
        // Signal a clean disconnect before the USB Serial/JTAG clocks stop.
        usbPinConfig = USB_SERIAL_JTAG.conf0.val;
        USB_SERIAL_JTAG.conf0.val =
            (usbPinConfig | USB_SERIAL_JTAG_PAD_PULL_OVERRIDE) & ~USB_SERIAL_JTAG_DP_PULLUP;
        usbDetached = true;
    }
}

void restoreUsbSerial()
{
    if (usbDetached) {
        USB_SERIAL_JTAG.conf0.val = usbPinConfig;
        usbDetached = false;
    }
}

void printLockSleepStatus()
{
    Serial.printf("Lock sleep | Timer: %lu | Keypad: %lu | Slept: %llu ms | U wake: %s | Error: %s\n",
                  static_cast<unsigned long>(lockSleep.timerWakes),
                  static_cast<unsigned long>(lockSleep.keypadWakes),
                  static_cast<unsigned long long>(lockSleep.sleptUs / 1000),
                  lockSleep.unlockedFromSleep ? "yes" : "no", esp_err_to_name(lockSleep.error));
    const int interrupt = keypadReady ? keypad.readRegister(TCA8418_REG_INT_STAT) : 0;
    Serial.printf("Keypad wake | Armed: %s | INT: %s (status 0x%02x) | Sleep rejected: %lu | Cause: 0x%lx\n",
                  keypadWakeReady ? "yes" : "no",
                  digitalRead(Board::KeypadInterrupt) == HIGH ? "high" : "low", interrupt,
                  static_cast<unsigned long>(lockSleep.rejected),
                  static_cast<unsigned long>(lockSleep.rejectCause));
    Serial.printf("Lock power | Mode: %s | Wi-Fi paused: %s | GPS paused: %s | Modem supply: %s\n",
                  lockSleep.powerSaving ? "Power saver" : "Normal", lockSleep.wifiPaused ? "yes" : "no",
                  lockSleep.gpsPaused ? "yes" : "no",
                  lockSleep.modemSupplyOff ? "off" : "on");
    if (lockSleep.sampledOnBattery) {
        Serial.printf("Lock battery | Average: %+d mA", lockSleep.batteryCurrentMa);
        if (lockSleep.remainingMah >= 0) {
            Serial.printf(" | Remaining: %d mAh", lockSleep.remainingMah);
        }
        Serial.println();
    }
}

void sleepWhileLocked()
{
    if (batteryGuard.pending() || screen != Screen::Locked || !lockSleep.powerSaving || !keypadWakeReady || sleepFailed ||
        redraw || headerRedraw || readoutRedraw || Weather::downloading()) {
        return;
    }
    if (!wifiSuspended) {
        if (!wifi.suspendForSleep()) {
            sleepFailed = true;
            lockSleep.error = ESP_FAIL;
            return;
        }
        wifiSuspended = true;
        lockSleep.wifiPaused = true;
        DeviceClock::update(false, 0);
        updateStatusBar();
        Weather::printStatus("Lock offline");
        return;  // Render the disconnected Wi-Fi status before sleeping.
    }
    if (settings.lightOverrideActive() || digitalRead(Board::KeypadInterrupt) == LOW) {
        return;
    }

    int64_t untilWake = (60 - displayedClock.second) * 1000000LL;
    untilWake = std::min(untilWake, BatteryHistory::deadline() - esp_timer_get_time());
    if (const int64_t deadline = clockTools.countdownDeadline()) {
        untilWake = std::min(untilWake, deadline - esp_timer_get_time());
    }
    const time_t reminder = calendar.nextReminder();
    if (reminder && DeviceClock::utcNow()) {
        timeval now{};
        gettimeofday(&now, nullptr);
        untilWake = std::min(untilWake, (static_cast<int64_t>(reminder) - now.tv_sec) * 1000000 - now.tv_usec);
    }
    esp_err_t result = esp_sleep_enable_timer_wakeup(std::max<int64_t>(untilWake, 1000));
    if (result == ESP_OK) {
        detachUsbSerial();
        const int64_t started = esp_timer_get_time();
        rtc_gpio_pullup_en(KeypadWakePin);
        rtc_gpio_pulldown_dis(KeypadWakePin);
        result = esp_light_sleep_start();
        const int64_t sleptUs = esp_timer_get_time() - started;
        rtc_gpio_deinit(KeypadWakePin);
        pinMode(Board::KeypadInterrupt, INPUT_PULLUP);
        if (result == ESP_OK) {
            lockSleep.sleptUs += sleptUs;
            pendingWakeCause = esp_sleep_get_wakeup_cause();
            lockSleep.timerWakes += pendingWakeCause == ESP_SLEEP_WAKEUP_TIMER;
            lockSleep.keypadWakes += pendingWakeCause == ESP_SLEEP_WAKEUP_EXT0;
            if (sleptUs >= 15000000) {
                const auto sample = monitoredPower();
                if (sample.charge == ChargeState::Battery && sample.currentKnown && sample.averageCurrentMa < 0) {
                    lockSleep.sampledOnBattery = true;
                    lockSleep.batteryCurrentMa = sample.averageCurrentMa;
                    lockSleep.remainingMah = sample.remainingMah;
                }
            }
            return;
        }
    }
    if (result == ESP_ERR_SLEEP_REJECT) {
        ++lockSleep.rejected;
        lockSleep.rejectCause = REG_GET_FIELD(RTC_CNTL_SLP_REJECT_CAUSE_REG, RTC_CNTL_REJECT_CAUSE);
    } else {
        lockSleep.error = result;
        sleepFailed = true;
        restoreUsbSerial();
        wifiSuspended = false;
        wifi.resumeAfterSleep();
        updateStatusBar();
    }
}

[[noreturn]] void enterOffSleep()
{
    // Remove the timer and keypad wake sources used by the lock screen.
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_pd_config(ESP_PD_DOMAIN_CPU, ESP_PD_OPTION_AUTO);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_AUTO);
    Serial.println("Power off | Entering deep sleep");
    Serial.flush();
    detachUsbSerial();
    esp_deep_sleep_start();
}

void checkBootBattery()
{
    // Confirm before starting the screen, SD, modem or radios. On a low
    // battery even the startup load can cause another reset.
    for (int i = 0; i < 3; ++i) {
        if (i) delay(500);
        // Check the cell before mounting flash. Load calibration only after
        // the fallback record on LittleFS can be read.
        const auto sample = readPowerStatus(false);
        if (!BatteryGuard::low(sample)) return;
    }
    Serial.println("Power off | Low battery at boot");
    for (auto pin : {Board::DisplayLight, Board::KeyboardLight}) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
    for (auto rail : {Board::AudioAmplifier, Board::MotorEnable, Board::RadioPower,
                      Board::GpsPower, Board::ModemPower}) {
        BoardIO::setExpanderOutput(rail, false);
    }
    enterOffSleep();
}

[[noreturn]] void powerOff()
{
    const bool urgent = lowBatteryShutdown && power.voltageMv <= BatteryGuard::UrgentMv;
    if (lowBatteryShutdown) {
        Serial.printf("Power off | Low battery | %d mV\n", power.voltageMv);
        notifications.stop();
        if (screen == Screen::Bluetooth) BluetoothMenu::close();
        if (isFileScreen(screen)) files.close();
        if (isReaderScreen(screen)) webReader.close();
        if (screen == Screen::NetworkDiagnostics) networkDiagnostics.close();
        if (screen == Screen::DisplayTest) displayTest.stop();
        screen = Screen::PowerOff;
        powerOffChoice = PowerOffChoice::Shutdown;
    }
    settings.powerDown();
    audio.close();
    audio.updateStorage();
    AudioCodec::stop();
    if (lowBatteryShutdown && !urgent) {
        if (power.calibrationSamples >= 0 && !saveBatteryDischarge(power))
            Serial.println("Cycle | Storage error");
        BatteryHistory::sample(esp_timer_get_time(), DeviceClock::utcNow(), power, true);
    }
    CardRecordings::unmount();
    MeshRadio::setSuspended(true);
    if (!urgent) MeshRadio::flushPeers();
    MeshRadio::flushInbox(true);
    if (settings.gpsEnabled()) Gps::suspend();
    if (modemRailEnabled) {
        if (!urgent) shutdownModem();
        // Cut power even if an unresponsive modem could not acknowledge shutdown.
        if (modemRailEnabled) cutModemSupply();
    }
    wifi.suspendForSleep();
    if (!urgent) {
        fullRedraw = redraw = true;
        renderIfNeeded();
    }
    display.hibernate();
    enterOffSleep();
}

void checkRunningBattery()
{
    if (!batteryGuard.due()) return;
    // A final live check lets a charger connection or voltage recovery
    // cancel shutdown before stopping any application.
    updateStatusBar(true);
    if (!batteryGuard.due()) return;
    lowBatteryShutdown = true;
    powerOff();
}

void showScreen(Screen next, InputSource source)
{
    if (next == screen || showingCallOverlay() || (screen == Screen::Settings && !settings.handleKey(Keypad::Delete))) {
        return;
    }
    if (screen == Screen::Phone && phoneMenu.busy()) {
        phoneMenu.setNotice("End or decline the call first.");
        return;
    }
    if (screen == Screen::Sms && (smsTx != SmsTx::Idle || smsDeleteEntry)) return;
    if (isAudioScreen(screen)) {
        audio.close();
    } else if (isFileScreen(screen)) {
        files.close();
    }
    if (isMeshScreen(screen) && !meshMenu.close()) {
        return;
    }
    if (screen == Screen::Bluetooth) BluetoothMenu::close();
    if (screen == Screen::Wifi) {
        wifi.hidePassword();
    }
    if (screen == Screen::WeatherPlace) {
        weatherMenu.close();
    }
    if (isReaderScreen(screen)) {
        webReader.close();
    }
    if (screen == Screen::NetworkDiagnostics) {
        networkDiagnostics.close();
    }
    if (screen == Screen::DisplayTest) displayTest.stop();
    if (screen == Screen::SimPin) simPinMenu.clear();
    if (screen == Screen::Cellular) cellularRefreshPending = false;
    if (screen == Screen::Phone) phoneRefreshPending = false;
    if (screen == Screen::Sms) smsRefreshPending = false;
    if (next == Screen::Bluetooth) {
        BluetoothMenu::open(settings.bluetoothEnabled());
    } else if (next == Screen::Settings) {
        settings.open(screen == Screen::Ntp || screen == Screen::WeatherPlace ||
                      screen == Screen::AudioSettings || screen == Screen::MeshSettings ||
                      screen == Screen::TileOrder || screen == Screen::ManualClock || screen == Screen::Notifications);
        if (screen == Screen::Bluetooth) settings.selectBluetooth();
    } else if (next == Screen::Notifications) {
        notifications.open();
    } else if (next == Screen::Notepad) {
        notepad.open();
    } else if (next == Screen::Calendar && screen != Screen::Reminders) {
        calendar.open();
    } else if (next == Screen::Clock && screen != Screen::Reminders) {
        clockTools.open();
    } else if (next == Screen::Reminders) {
        remindersBack = screen;
        calendar.openAlerts();
    } else if (next == Screen::Ntp) {
        ntpMenu.open();
    } else if (next == Screen::ManualClock) {
        manualClockMenu.open();
    } else if (next == Screen::WeatherPlace) {
        weatherMenu.open();
    } else if (next == Screen::TileOrder) {
        homeLayout.open();
    } else if (isAudioScreen(next)) {
        audio.open(next == Screen::Radio ? AudioMenu::View::Radio :
                   next == Screen::Recorder ? AudioMenu::View::Recorder : AudioMenu::View::Settings);
    } else if (isFileScreen(next)) {
        files.open(next == Screen::Video);
    } else if (next == Screen::Export) {
        exportMenu.open();
    } else if (isReaderScreen(next)) {
        webReader.open(next == Screen::Gemini ? WebReader::Mode::Gemini : WebReader::Mode::Web);
    } else if (next == Screen::NetworkDiagnostics) {
        networkDiagnostics.open();
    } else if (next == Screen::Storage) {
        StorageInfo::refresh();
    } else if (next == Screen::BatteryLog) {
        graphVisible = false;
        CardRecordings::mount();
        BatteryHistory::load();
    } else if (next == Screen::Cellular) {
        cellularRefreshPending = true;
    } else if (next == Screen::SimPin) {
        simPinBack = screen;
    } else if (next == Screen::Phone) {
        if (screen != Screen::Contacts && screen != Screen::SimPin) phoneMenu.open();
        if (screen != Screen::SimPin && !phoneContactEditor) phoneBack = screen;
        phoneRefreshPending = !phoneMenu.busy();
    } else if (next == Screen::Sms) {
        if (screen != Screen::SimPin && screen != Screen::Contacts) smsMenu.open();
        if (screen != Screen::Contacts) smsRefreshPending = true;
    } else if (next == Screen::PowerOff) {
        powerOffChoice = PowerOffChoice::Cancel;
    } else if (isMeshScreen(next)) {
        meshMenu.open(next == Screen::MeshSettings);
    } else if (next == Screen::Contacts) {
        if (screen != Screen::Phone) contactsMenu.open(screen == Screen::Sms);
    } else if (next == Screen::Diagnostics) {
        displayedGps = Gps::reading();
        lastGpsRefresh = millis();
        updateStatusBar(true);
    }
    if (screen == Screen::Contacts) phoneContactEditor = false;
    if (screen == Screen::Locked || next == Screen::Locked) {
        settings.stopLightPreview();
        settings.setLightsSuspended(next == Screen::Locked);
    }
    if (next == Screen::Locked) {
        lockSleep = {};
        lockSleep.powerSaving = settings.powerSaving();
        if (lockSleep.powerSaving) notifications.stop();
        if (lockSleep.powerSaving && modemRailEnabled) {
            shutdownModem();
            if (modemRailEnabled) cutModemSupply();
            if (!modemRailEnabled) {
                diagnostics.sim = "Run tests to check";
                diagnostics.lte = "Modem powered off";
                diagnostics.radio = "-";
                diagnostics.lteRegistered = false;
            }
        }
        lockSleep.gpsPaused = settings.gpsEnabled() && (lockSleep.powerSaving || settings.gpsOffWhenLocked()) &&
                              Gps::suspend();
        MeshRadio::setSuspended(lockSleep.powerSaving);
        lockSleep.modemSupplyOff = !modemRailEnabled;
        sleepFailed = false;
    } else if (screen == Screen::Locked) {
        if (lockSleep.gpsPaused) Gps::resume();
        MeshRadio::setSuspended(false);
        restoreUsbSerial();
        if (wifiSuspended) {
            wifiSuspended = false;
            wifi.resumeAfterSleep();
            updateStatusBar();
        }
    }
    screen = next;
    if (isMessageInbox(screen)) selectedInbox = screen;
    readoutRedraw = false;
    updateClockDisplay(true);
    fullRedraw = redraw = true;
    const char* sources[] = {"keyboard", "touch", "bezel", "USB"};
    Serial.printf("UI | %s via %s\n", screenName(screen), sources[static_cast<int>(source)]);
}

void handleSimPinAction(SimPinMenu::Action action, InputSource source)
{
    if (action == SimPinMenu::Action::Cancel) {
        showScreen(simPinBack, source);
    }
    if (action != SimPinMenu::Action::Unlock) return;

    simPinMenu.showNotice("Checking SIM...");
    redraw = true;
    renderIfNeeded();

    Status status;
    const bool modemResponded = checkModem(status);
    const char* notice = "SIM state changed. Run tests.";
    if (status.sim == "SIM PIN") {
        // Disable UART echo before sending the secret, and never log this command or its reply.
        if (queryModem("ATE0", 1500).ok) {
            const AtReply unlock = queryModem("AT+CPIN=", 9000, nullptr, AtResponse::Private, simPinMenu.pin());
            simPinMenu.clear();
            readSimStatus(status);
            if (status.sim == "READY") readLteRegistration(status);
            notice = unlock.error == "+CME ERROR: 16" || unlock.error == "+CME ERROR:16" ||
                     unlock.error.equalsIgnoreCase("+CME ERROR: incorrect password") ?
                     "Incorrect PIN. Check before retry." : "PIN unconfirmed. Verify or retry.";
        } else {
            notice = "Modem setup failed. Try again.";
        }
    }
    simPinMenu.clear();
    diagnostics = status;
    if (status.sim == "READY") {
        modemKeptForLte = true;
        reportDiagnostics();
        showScreen(simPinBack, source);
        return;
    }

    if (modemResponded) shutdownModem();
    reportDiagnostics();
    if (status.sim == "SIM PUK") notice = "SIM needs PUK. Use your phone.";
    simPinMenu.showNotice(notice);
}

bool setModemAudio(bool enabled)
{
    if (enabled == modemAudioRouted) return true;
    const bool muted = BoardIO::setExpanderOutput(Board::AudioAmplifier, false);
    const bool routed = BoardIO::setExpanderOutput(Board::AudioRoute, enabled && muted);
    if (enabled && muted && routed && (!audio.usesSpeaker() ||
        BoardIO::writeExpanderPin(Board::AudioAmplifier, true))) {
        modemAudioRouted = true;
        return true;
    }
    if (enabled) BoardIO::writeExpanderPin(Board::AudioRoute, false);
    if (routed && !enabled) modemAudioRouted = false;
    return !enabled && muted && routed;
}

void refreshPhone()
{
    phoneRefreshPending = false;
    phoneStatusKnown = false;
    Status status;
    const bool responding = checkModem(status);
    diagnostics = status;
    if (status.sim == "READY") {
        modemKeptForLte = true;
        phoneMenu.setLine(PhoneMenu::Line::Ready);
        lastPhoneCheck = millis() - 1500;
    } else {
        if (responding && !modemKeptForLte) shutdownModem();
        phoneMenu.setLine(status.sim == "SIM PIN" ? PhoneMenu::Line::Locked : PhoneMenu::Line::Unavailable);
    }
    phoneMenu.printStatus();
}

void applyPhoneCall(PhoneMenu::Call next, const char* number = "",
                    PhoneHistory::Direction direction = PhoneHistory::Direction::None)
{
    using Call = PhoneMenu::Call;
    const Call previous = phoneMenu.call();
    if (previous != next && (previous == Call::Incoming || (next != Call::Incoming && next != Call::Idle))) {
        notifications.stop();
    }
    if (next == Call::Incoming) direction = PhoneHistory::Direction::Incoming;
    if (next == Call::Incoming || next == Call::Active || next == Call::Alerting || next == Call::Dialing) {
        phoneHistory.start(direction, number, phoneCallTimestamp());
    }
    if (next == Call::Active) phoneHistory.connected(millis());
    if (next == Call::Idle) phoneHistory.finish(millis());
    phoneMenu.setCall(next, number, direction);
    if (screen != Screen::Phone && ((previous == Call::Idle) != (next == Call::Idle))) {
        redraw = headerRedraw = true;
        Serial.printf("Phone | Call overlay %s %s\n", next == Call::Idle ? "closed over" : "opened over",
                      screenName(screen));
    }
    if (next == Call::Idle || next == Call::Incoming) {
        if (!setModemAudio(false)) phoneMenu.setNotice("Audio reset failed.");
        else if (next == Call::Idle && previous != Call::Idle) phoneMenu.setNotice("Call ended.");
    } else if (!setModemAudio(true)) {
        phoneMenu.setNotice("Call audio unavailable.");
    }
}

bool handlePhoneNotifications()
{
    using Call = PhoneMenu::Call;
    if (phoneVoiceEnded) {
        phoneVoiceEnded = false;
        applyPhoneCall(Call::Idle);
        return true;
    }
    if (phoneVoiceStarted) {
        phoneVoiceStarted = false;
        lastPhoneAction = millis();
        applyPhoneCall(Call::Active);
    }
    if (phoneRinging && millis() - lastPhoneRing >= PhoneRingTimeoutMs) phoneRinging = false;
    if (phoneRinging && (phoneMenu.call() == Call::Idle || phoneMenu.call() == Call::Incoming)) {
        applyPhoneCall(Call::Incoming, phoneRingNumber);
    }
    return false;
}

void updatePhone()
{
    using Call = PhoneMenu::Call;
    constexpr uint32_t PollMs = 1500;
    constexpr uint32_t SettleMs = 3500;
    if (!modemRailEnabled || !modemKeptForLte || diagnostics.sim != "READY") return;
    if (smsTx != SmsTx::Idle) {
        handlePhoneNotifications();
        return;
    }
    phoneMenu.setLine(PhoneMenu::Line::Ready);
    if (!phoneCallerIdConfigured) {
        phoneCallerIdConfigured = true;
        queryModem("AT+CLIP=1", 1500);
    }
    drainModemInput();
    handlePhoneNotifications();
    if (screen != Screen::Phone && !phoneMenu.busy()) return;
    if (millis() - lastPhoneCheck < PollMs) return;
    const auto reply = queryModem("AT+CLCC", 1100, "+CLCC:", AtResponse::Private);
    lastPhoneCheck = millis();
    if (handlePhoneNotifications() || !reply.ok) return;
    if (!phoneStatusKnown) {
        phoneStatusKnown = true;
        Serial.println("Phone | Call status available");
    }

    int direction;
    int phase;
    int mode;
    char number[Contacts::PhoneBytes]{};
    Call next = Call::Idle;
    auto callDirection = PhoneHistory::Direction::None;
    if (sscanf(reply.value.c_str(), "%*d , %d , %d , %d", &direction, &phase, &mode) == 3 && mode == 0) {
        if (direction == 0) callDirection = PhoneHistory::Direction::Outgoing;
        else if (direction == 1) callDirection = PhoneHistory::Direction::Incoming;
        switch (phase) {
        case 0: case 1: next = Call::Active; break;
        case 2: next = Call::Dialing; break;
        case 3: next = Call::Alerting; break;
        case 4: case 5: next = Call::Incoming; break;
        }
        const int quote = reply.value.indexOf('"');
        if (quote >= 0) sscanf(reply.value.c_str() + quote + 1, "%29[+0-9]", number);
    }
    const Call previous = phoneMenu.call();
    if (millis() - lastPhoneAction < SettleMs &&
        ((previous == Call::Dialing && (next == Call::Idle || next == Call::Incoming)) ||
        (previous == Call::Active && next == Call::Idle) ||
        (previous == Call::Ending && next != Call::Idle))) return;
    if (next == Call::Idle && previous == Call::Incoming && phoneRinging) return;
    if (next == Call::Active) phoneRinging = false;
    if (next == Call::Incoming && !number[0] && phoneRinging) {
        strlcpy(number, phoneRingNumber, sizeof(number));
    }
    applyPhoneCall(next, number, callDirection);
}

void handlePhoneAction(PhoneMenu::Action action, InputSource source)
{
    using Action = PhoneMenu::Action;
    using Call = PhoneMenu::Call;
    switch (action) {
    case Action::None: return;
    case Action::Back: showScreen(phoneBack, source); return;
    case Action::Unlock: showScreen(Screen::SimPin, source); return;
    case Action::Refresh: phoneRefreshPending = true; return;
    case Action::Contact:
        if (const char* error = contactsMenu.openForNumber(phoneMenu.contactNumber())) {
            phoneMenu.setNotice(error);
        } else {
            phoneContactEditor = true;
            showScreen(Screen::Contacts, source);
        }
        return;
    case Action::ClearHistory:
        if (source != InputSource::Usb) phoneMenu.clearHistory();
        return;
    default: break;
    }
    // Voice actions require a deliberate device input, even while USB diagnostics are open.
    if (source == InputSource::Usb) return;
    if (smsTx != SmsTx::Idle) {
        phoneMenu.setNotice("SMS in progress. Try again.");
        return;
    }
    if (action == Action::End) {
        notifications.stop();
        if (queryModem("AT+CHUP", 2500, nullptr, AtResponse::Private).ok) {
            phoneRinging = false;
            lastPhoneAction = millis();
            phoneMenu.setCall(Call::Ending);
        } else {
            phoneMenu.setNotice("Hang up unconfirmed.");
        }
        return;
    }
    if (action == Action::Dial && !phoneStatusKnown) {
        phoneMenu.setNotice("Call status unavailable.");
        return;
    }

    if (action == Action::Answer) {
        notifications.stop();
        audio.close();
    }
    if (!setModemAudio(true)) {
        phoneMenu.setNotice("Could not route call audio.");
        return;
    }
    char dial[Contacts::PhoneBytes + 4];
    snprintf(dial, sizeof(dial), "ATD%s;", phoneMenu.number());
    if (action == Action::Dial) {
        phoneHistory.start(PhoneHistory::Direction::Outgoing, phoneMenu.number(), phoneCallTimestamp());
    }
    const auto reply = queryModem(action == Action::Answer ? "ATA" : dial, 2500, nullptr, AtResponse::Private);
    if (reply.ok || reply.error.isEmpty()) {
        phoneRinging = false;
        lastPhoneAction = millis();
        phoneMenu.setCall(Call::Dialing);
    } else {
        if (action == Action::Dial) phoneHistory.finish(millis());
        setModemAudio(false);
        phoneMenu.setNotice(reply.error == "BUSY" ? "Line busy." : "Call could not start.");
    }
}

void readSmsInboxLine(const String& line)
{
    if (line.startsWith("+CMGL:")) {
        int index;
        int status;
        smsInboxIndex = sscanf(line.c_str() + 6, "%d , %d", &index, &status) == 2 &&
                        index > 0 && index <= UINT16_MAX && (status == 0 || status == 1) ? index : 0;
        smsPartUnread = smsInboxIndex && status == 0;
    } else if (smsInboxIndex && isxdigit(static_cast<unsigned char>(line[0]))) {
        Sms::Message message;
        if (Sms::decodeDeliver(line.c_str(), message)) {
            smsMenu.addMessage(message, smsInboxStore, smsInboxIndex, smsPartUnread);
        }
        smsInboxIndex = 0;
    }
}

bool selectSmsStore(Sms::Store store)
{
    return queryModem(store == Sms::Store::Modem ? "AT+CPMS=\"ME\"" : "AT+CPMS=\"SM\"",
                      3000, nullptr, AtResponse::Private).ok;
}

void restoreSmsStore(const AtReply& previous)
{
    if (!previous.ok) return;
    if (previous.value.startsWith("\"ME\"")) selectSmsStore(Sms::Store::Modem);
    else if (previous.value.startsWith("\"SM\"")) selectSmsStore(Sms::Store::Sim);
    else if (previous.value.startsWith("\"MT\"")) queryModem("AT+CPMS=\"MT\"", 3000, nullptr, AtResponse::Private);
}

bool listSmsStore(Sms::Store store, bool interactive)
{
    smsInboxIndex = 0;
    smsInboxStore = store;
    return !phoneRinging && selectSmsStore(store) && !phoneRinging &&
           queryModem("AT+CMGL=4", interactive ? 15000 : 3000, nullptr,
                      AtResponse::Private, nullptr, readSmsInboxLine).ok;
}

void refreshSmsInbox(bool interactive)
{
    smsRefreshPending = false;
    smsInboxDirty = false;
    if (!smsIndicationsReady) smsIndicationsReady = queryModem("AT+CNMI=2,1,0,0,0", 2000).ok;
    smsMenu.startInbox();
    const auto previous = queryModem("AT+CPMS?", 2000, "+CPMS:", AtResponse::Private);
    const bool modem = listSmsStore(Sms::Store::Modem, interactive);
    const bool sim = listSmsStore(Sms::Store::Sim, interactive);
    const bool complete = modem && sim;
    if (!previous.value.startsWith("\"SM\"") || !sim) restoreSmsStore(previous);
    if (smsMenu.finishInbox(complete)) notifications.receive(NotificationSettings::Source::Sms);
    lastSmsRefresh = millis();
    smsInboxRetry = !complete;
    smsInboxDirty |= smsInboxRetry;
    if (!complete) Serial.println("SMS | Inbox read incomplete");
    smsMenu.printStatus();
}

void verifySmsDeleteTarget(const String& line)
{
    Sms::Message current;
    if (!Sms::decodeDeliver(line.c_str(), current)) return;
    smsDeleteMatches = Sms::sameDelivery(current, *smsDeleteExpected);
}

bool deleteSmsPart(const Sms::StoredPart& target)
{
    if (!target.index || !selectSmsStore(target.store) || phoneRinging) return false;
    char command[24];
    snprintf(command, sizeof(command), "AT+CMGR=%u", static_cast<unsigned>(target.index));
    smsDeleteExpected = &target.message;
    smsDeleteMatches = false;
    const auto read = queryModem(command, 5000, nullptr, AtResponse::Private, nullptr, verifySmsDeleteTarget);
    smsDeleteExpected = nullptr;
    if (!read.ok || !smsDeleteMatches || phoneRinging) return false;
    snprintf(command, sizeof(command), "AT+CMGD=%u", static_cast<unsigned>(target.index));
    return queryModem(command, 9000, nullptr, AtResponse::Private).ok;
}

bool deleteSmsStore(Sms::Store store)
{
    return !phoneRinging && selectSmsStore(store) && !phoneRinging &&
           queryModem("AT+CMGD=,4", 9000, nullptr, AtResponse::Private).ok;
}

void deleteAllSms()
{
    const auto previous = queryModem("AT+CPMS?", 2000, "+CPMS:", AtResponse::Private);
    const bool modem = deleteSmsStore(Sms::Store::Modem);
    const bool sim = deleteSmsStore(Sms::Store::Sim);
    smsMenu.deletionResult(modem && sim ? "All stored SMS deleted." :
                           modem ? "Modem cleared. SIM unconfirmed." :
                           sim ? "SIM cleared. Modem unconfirmed." : "SMS deletion unconfirmed.");
    Serial.printf("SMS | Delete all | Modem: %s | SIM: %s\n", modem ? "OK" : "unconfirmed",
                  sim ? "OK" : "unconfirmed");
    restoreSmsStore(previous);
    smsInboxDirty = true;
}

void startSmsDeletion()
{
    smsDeleteEntry = smsMenu.selectedMessage();
    if (!smsDeleteEntry) return;
    smsDeleteNext = 0;
    smsDeletePreviousStore = queryModem("AT+CPMS?", 2000, "+CPMS:", AtResponse::Private);
    smsMenu.deleting();
}

void updateSmsDeletion()
{
    drainModemInput();
    const auto& records = smsDeleteEntry->records;
    if (!phoneRinging && !phoneMenu.busy() && deleteSmsPart(smsMenu.part(records[smsDeleteNext]))) {
        ++smsDeleteNext;
        if (smsDeleteNext < records.size()) return;
    }
    const bool complete = smsDeleteNext == records.size();
    smsMenu.deletionResult(complete ? "SMS deleted." : smsDeleteNext ? "Some SMS parts may remain." :
                           "SMS deletion unconfirmed.");
    Serial.printf("SMS | Delete one | Records confirmed: %u/%u\n", smsDeleteNext,
                  static_cast<unsigned>(records.size()));
    restoreSmsStore(smsDeletePreviousStore);
    smsDeleteEntry = nullptr;
    smsInboxDirty = true;
}

void configureSmsLine()
{
    const bool ready = queryModem("AT+CMGF=0", 2000).ok;
    smsMenu.setLine(ready ? SmsMenu::Line::Ready : SmsMenu::Line::Unavailable);
}

void refreshSms()
{
    smsRefreshPending = false;
    if (!smsMenu.ready()) {
        Status status;
        const bool responding = checkModem(status);
        diagnostics = status;
        if (status.sim == "READY") {
            modemKeptForLte = true;
            configureSmsLine();
        } else {
            if (responding && !modemKeptForLte) shutdownModem();
            smsMenu.setLine(status.sim == "SIM PIN" ? SmsMenu::Line::Locked : SmsMenu::Line::Unavailable);
        }
    }
    if (smsMenu.ready()) refreshSmsInbox(true);
    else smsMenu.printStatus();
}

void finishSmsSend(const char* notice, bool submitted = false)
{
    smsTx = SmsTx::Idle;
    memset(smsSubmitPdu, 0, sizeof(smsSubmitPdu));
    smsMenu.sending(false, notice, submitted);
    Serial.println(submitted ? "SMS | Modem accepted message" : "SMS | Send unconfirmed or failed");
    if (submitted) smsInboxDirty = true;
}

void updateSmsSend()
{
    String line;
    for (unsigned i = 0; i < 384 && smsTx != SmsTx::Idle; ++i) {
        const int byte = Serial1.read();
        if (byte < 0) break;
        if (smsTx == SmsTx::Prompt && byte == '>' && (modemRxLine.isEmpty() || modemRxLine == " ")) {
            modemRxLine = "";
            Serial1.print(smsSubmitPdu);
            Serial1.write(static_cast<uint8_t>(0x1a));
            smsTx = SmsTx::Result;
            smsTxStarted = millis();
            continue;
        }
        if (!consumeModemByte(byte, line)) continue;
        if (line == "ERROR" || line.startsWith("+CMS ERROR:") || line.startsWith("+CME ERROR:")) {
            finishSmsSend("SMS send failed. Draft kept.");
        } else if (smsTx == SmsTx::Cancelling && line == "OK") {
            finishSmsSend("No SMS prompt. Draft kept.");
        } else if (smsTx == SmsTx::Result) {
            smsSubmitAck |= line.startsWith("+CMGS:");
            smsSubmitOk |= line == "OK";
            if (smsSubmitAck && smsSubmitOk) finishSmsSend("Message submitted.", true);
        }
    }
    const uint32_t elapsed = millis() - smsTxStarted;
    if (smsTx == SmsTx::Prompt && elapsed >= 8000) {
        Serial1.write(static_cast<uint8_t>(27));
        smsTx = SmsTx::Cancelling;
        smsTxStarted = millis();
    } else if (smsTx == SmsTx::Cancelling && elapsed >= 3000) {
        finishSmsSend("No SMS prompt. Draft kept.");
    } else if (smsTx == SmsTx::Result && elapsed >= 90000) {
        finishSmsSend("Submit unconfirmed. Verify first.");
    }
}

void updateSms()
{
    if (smsDeleteEntry) {
        updateSmsDeletion();
        return;
    }
    if (smsTx != SmsTx::Idle) {
        updateSmsSend();
        return;
    }
    if (phoneRinging || phoneMenu.busy() || phoneVoiceStarted || phoneVoiceEnded) return;
    const bool interactive = screen == Screen::Sms;
    if (interactive && smsRefreshPending) {
        refreshSms();
        return;
    }
    if (!modemRailEnabled || !modemKeptForLte || diagnostics.sim != "READY" ||
        (interactive && !smsMenu.showingInbox())) return;
    const uint32_t age = millis() - lastSmsRefresh;
    if (!smsMenu.ready()) {
        if (lastSmsRefresh && age < 15000) return;
        lastSmsRefresh = millis();
        configureSmsLine();
        if (!smsMenu.ready() || phoneRinging) return;
    } else {
        const bool periodicScan = (interactive || !smsIndicationsReady) && age >= (interactive ? 20000 : 60000);
        const bool dirty = smsInboxDirty && age >= (smsInboxRetry ? 15000 : 1000);
        if (!periodicScan && !dirty) return;
    }
    refreshSmsInbox(interactive);
}

void handleSmsAction(SmsMenu::Action action, InputSource source)
{
    switch (action) {
    case SmsMenu::Action::None: return;
    case SmsMenu::Action::Back: showScreen(Screen::Messages, source); return;
    case SmsMenu::Action::Contacts: showScreen(Screen::Contacts, source); return;
    case SmsMenu::Action::Unlock: showScreen(Screen::SimPin, source); return;
    case SmsMenu::Action::Refresh: smsRefreshPending = true; return;
    case SmsMenu::Action::DeleteOne:
    case SmsMenu::Action::DeleteAll:
        if (source != InputSource::Usb && smsMenu.ready() && smsTx == SmsTx::Idle && !smsDeleteEntry && !phoneMenu.busy()) {
            if (action == SmsMenu::Action::DeleteAll) deleteAllSms();
            else startSmsDeletion();
        }
        return;
    case SmsMenu::Action::Send: break;
    }
    if (source == InputSource::Usb || !smsMenu.ready() || smsTx != SmsTx::Idle) return;
    unsigned length;
    if (!Sms::encodeSubmit(smsMenu.recipient(), smsMenu.text(), smsSubmitPdu, length) ||
        !queryModem("AT+CMGF=0", 2000).ok) {
        finishSmsSend("Cannot prepare SMS. Draft kept.");
        return;
    }
    drainModemInput();
    Serial1.printf("AT+CMGS=%u\r", length);
    smsTx = SmsTx::Prompt;
    smsTxStarted = millis();
    smsSubmitAck = smsSubmitOk = false;
    smsMenu.sending(true, "Sending SMS...");
}

void handleContactSelection(InputSource source)
{
    if (phoneContactEditor && !contactsMenu.editing()) {
        showScreen(Screen::Phone, source);
        return;
    }
    const auto* contact = contactsMenu.takeSelectedNumber();
    if (!contact) return;
    if (contactsMenu.pickingRecipient()) {
        smsMenu.setRecipient(contact->phone);
        showScreen(Screen::Sms, source);
    } else {
        phoneMenu.open(contact->phone);
        showScreen(Screen::Phone, source);
    }
}

bool editingText()
{
    return (screen == Screen::Wifi && wifi.page() == WifiMenu::Page::Password) ||
           screen == Screen::ManualClock || screen == Screen::SimPin ||
           (screen == Screen::Ntp && ntpMenu.editing()) ||
           (screen == Screen::WeatherPlace && weatherMenu.editing()) ||
           (isReaderScreen(screen) && webReader.editing()) ||
           (screen == Screen::NetworkDiagnostics && networkDiagnostics.editing()) ||
           (isMeshScreen(screen) && meshMenu.editing()) ||
           (screen == Screen::Contacts && contactsMenu.editing()) || (screen == Screen::Sms && smsMenu.editing()) ||
           (screen == Screen::Notepad && notepad.editing()) || (screen == Screen::Calendar && calendar.editing());
}

void handleCalendarAction(CalendarApp::Action action, InputSource source)
{
    if (action == CalendarApp::Action::Close) showScreen(Screen::Home, source);
    if (action == CalendarApp::Action::OpenAlerts) showScreen(Screen::Reminders, source);
}

void handleAlertAction(CalendarApp::AlertAction action, InputSource source)
{
    if (action == CalendarApp::AlertAction::Close) showScreen(remindersBack, source);
    if (action == CalendarApp::AlertAction::DismissCountdown) clockTools.dismissCountdown();
}

void handleFilesAction(FilesMenu::Action action, InputSource source)
{
    if (action == FilesMenu::Action::Close) showScreen(Screen::Home, source);
    if (action == FilesMenu::Action::Export) showScreen(Screen::Export, source);
}

Screen settingsSubpage()
{
    if (settings.manualClockSelected()) {
        return Screen::ManualClock;
    }
    if (settings.tileOrderSelected()) {
        return Screen::TileOrder;
    }
    if (settings.meshSelected()) {
        return Screen::MeshSettings;
    }
    if (settings.audioSelected()) {
        return Screen::AudioSettings;
    }
    if (settings.notificationsSelected()) {
        return Screen::Notifications;
    }
    return settings.weatherSelected() ? Screen::WeatherPlace : Screen::Ntp;
}

Screen audioBackScreen()
{
    return screen == Screen::AudioSettings ? Screen::Settings : Screen::Home;
}

void browseApps(int direction)
{
    const int first = firstAppOnPage();
    const int nextFirst = constrain(first + direction * VisibleApps, 0, LastAppPage);
    if (nextFirst != first) {
        selectedApp = constrain(selectedApp, nextFirst, endOfAppPage(nextFirst) - 1);
        redraw = true;
    }
}

void handleBluetoothAction(BluetoothMenu::Action action, InputSource source)
{
    if (action == BluetoothMenu::Action::Home) showScreen(Screen::Home, source);
    if (action == BluetoothMenu::Action::Settings) showScreen(Screen::Settings, source);
}

void handleKey(Keypad::Key key, InputSource source)
{
    const char ch = key.normal;
    if (powerOffChoice == PowerOffChoice::Shutdown) return;
    if (showingCallOverlay()) {
        handlePhoneAction(phoneMenu.handleKey(key), source);
        return;
    }
    if (!editingText()) {
        if (ch == 'l' && source == InputSource::Keyboard && spaceHeld) {
            settings.toggleLightHold();
            return;
        }
        if (ch == ' ') {
            settings.toggleLightPreview();
            return;
        }
    }
    if (screen == Screen::Locked) {
        if (ch == Keypad::Unlock) {
            lockSleep.unlockedFromSleep = source == InputSource::Keyboard &&
                                          pendingWakeCause == ESP_SLEEP_WAKEUP_EXT0;
            showScreen(Screen::Home, source);
        }
        return;
    }
    if (ch == 'h' && !editingText()) {
        showScreen(Screen::Home, source);
        return;
    }
    if (screen == Screen::Bluetooth) {
        handleBluetoothAction(BluetoothMenu::handleKey(ch), source);
        return;
    }
    if (screen == Screen::Notepad) {
        if (notepad.handleKey(key, heldShiftKeys != 0)) showScreen(Screen::Home, source);
        return;
    }
    if (screen == Screen::Calendar) {
        handleCalendarAction(calendar.handleKey(key, heldShiftKeys != 0), source);
        return;
    }
    if (screen == Screen::Reminders) {
        handleAlertAction(calendar.handleAlertKey(ch, clockTools.countdownAlert()), source);
        return;
    }
    if (screen == Screen::Clock) {
        if (clockTools.handleKey(key, heldShiftKeys != 0)) showScreen(Screen::Home, source);
        return;
    }
    if (screen == Screen::PowerOff) {
        if (ch == 'a' || ch == 'd') {
            powerOffChoice = ch == 'a' ? PowerOffChoice::Cancel : PowerOffChoice::Confirm;
            redraw = true;
        } else if (ch == Keypad::Enter && powerOffChoice == PowerOffChoice::Confirm) {
            powerOffChoice = PowerOffChoice::Shutdown;
        } else if (ch == Keypad::Enter || ch == Keypad::Delete || ch == 27) {
            showScreen(Screen::Home, source);
        }
        return;
    }
    if (screen == Screen::Ntp) {
        if (ntpMenu.handleKey(key, heldShiftKeys != 0)) {
            showScreen(Screen::Settings, source);
        }
        return;
    }
    if (screen == Screen::Notifications) {
        if (notifications.handleKey(ch)) showScreen(Screen::Settings, source);
        return;
    }
    if (screen == Screen::ManualClock) {
        if (manualClockMenu.handleKey(key, heldShiftKeys != 0)) {
            showScreen(Screen::Settings, source);
        }
        return;
    }
    if (screen == Screen::WeatherPlace) {
        if (weatherMenu.handleKey(key, heldShiftKeys != 0, wifi.page() == WifiMenu::Page::Connected)) {
            showScreen(Screen::Settings, source);
        }
        return;
    }
    if (screen == Screen::TileOrder) {
        if (homeLayout.handleKey(ch)) {
            showScreen(Screen::Settings, source);
        }
        return;
    }
    if (isReaderScreen(screen)) {
        const bool back = source == InputSource::Keyboard ? webReader.handleKeyboard(key, heldShiftKeys != 0) :
                                                            webReader.handleKey(ch);
        if (back) {
            showScreen(Screen::Home, source);
        }
        return;
    }
    if (screen == Screen::Storage) {
        if (ch == Keypad::Delete || ch == 27) showScreen(Screen::Diagnostics, source);
        else if (ch == 'r' || ch == Keypad::Enter) {
            StorageInfo::refresh();
            redraw = true;
        }
        return;
    }
    if (screen == Screen::BatteryLog) {
        if (graphVisible) {
            if (ch == 'g' || ch == Keypad::Delete || ch == 27) {
                graphVisible = false;
                if (!BatteryHistory::page().newer) BatteryHistory::load();
                redraw = true;
            } else if (ch == 'm' || ch == 't' || ch == 'r' || ch == Keypad::Enter) {
                CardRecordings::mount();
                const auto& graph = BatteryHistory::graph();
                auto metric = graph.metric;
                if (ch == 'm') {
                    metric = static_cast<BatteryHistory::Metric>((unsigned(metric) + 1) % unsigned(BatteryHistory::Metric::Count));
                }
                const unsigned hours = graph.hours;
                refreshBatteryGraph(ch == 't' ? (hours == 24 ? 6 : hours == 6 ? 1 : 24) : hours, metric);
            }
        } else if (ch == 'g') {
            graphVisible = true;
            refreshBatteryGraph(24, BatteryHistory::Metric::Percent);
        } else if (ch == Keypad::Delete || ch == 27) {
            showScreen(Screen::Diagnostics, source);
        } else if (ch == 'q' || ch == 'p' || ch == 'r' || ch == Keypad::Enter) {
            if (ch == 'r' || ch == Keypad::Enter) CardRecordings::mount();
            BatteryHistory::load(ch == 'q' ? BatteryHistory::Direction::Newer :
                                 ch == 'p' ? BatteryHistory::Direction::Older : BatteryHistory::Direction::Latest);
            redraw = true;
        }
        return;
    }
    if (screen == Screen::DisplayTest) {
        if (ch == Keypad::Delete || ch == 27) {
            showScreen(Screen::Diagnostics, source);
        } else if (ch == Keypad::Enter) {
            displayTest.start();
        }
        return;
    }
    if (screen == Screen::NetworkDiagnostics) {
        if (networkDiagnostics.handleKey(key, source == InputSource::Keyboard, heldShiftKeys != 0)) {
            showScreen(Screen::Diagnostics, source);
        }
        return;
    }
    if (screen == Screen::SimPin) {
        if (source != InputSource::Usb || ch == 27) {
            handleSimPinAction(simPinMenu.handleKey(key), source);
        }
        return;
    }
    if (screen == Screen::Cellular) {
        if (ch == Keypad::Delete || ch == 27) {
            showScreen(Screen::Diagnostics, source);
        } else if (ch == 'a' || ch == 'l') {
            selectCellularMode(ch == 'a' ? CellularMode::Auto : CellularMode::Lte);
        } else if (ch == Keypad::Enter || ch == 'r') {
            cellularRefreshPending = true;
        }
        return;
    }
    if (screen == Screen::Phone) {
        handlePhoneAction(phoneMenu.handleKey(key), source);
        return;
    }
    if (screen == Screen::Sms) {
        handleSmsAction(smsMenu.handleKey(key, heldShiftKeys != 0), source);
        return;
    }
    if (screen == Screen::Messages) {
        if (ch == Keypad::Delete || ch == 27) {
            showScreen(Screen::Home, source);
        } else if (ch == 'j' || ch == 'k' || ch == Keypad::Enter) {
            showScreen(ch == 'j' ? Screen::Sms : ch == 'k' ? Screen::Mesh : selectedInbox, source);
        } else if (ch == 'w' || ch == 's') {
            const Screen next = ch == 'w' ? Screen::Sms : Screen::Mesh;
            redraw |= selectedInbox != next;
            selectedInbox = next;
        }
        return;
    }
    if (isAudioScreen(screen)) {
        if (audio.handleKey(ch)) {
            showScreen(audioBackScreen(), source);
        }
        return;
    }
    if (isFileScreen(screen)) {
        handleFilesAction(files.handleKey(ch), source);
        return;
    }
    if (screen == Screen::Export) {
        if (exportMenu.handleKey(ch)) showScreen(Screen::Files, source);
        return;
    }
    if (isMeshScreen(screen)) {
        if (meshMenu.handleKey(key, heldShiftKeys != 0)) {
            showScreen(screen == Screen::MeshSettings ? Screen::Settings : Screen::Messages, source);
        }
        return;
    }
    if (screen == Screen::Contacts) {
        if (contactsMenu.handleKey(key, heldShiftKeys != 0)) {
            showScreen(contactsMenu.pickingRecipient() ? Screen::Sms : Screen::Home, source);
        } else {
            handleContactSelection(source);
        }
        return;
    }
    if (screen == Screen::Calculator) {
        char input = ch;
        if (source == InputSource::Keyboard) {
            input = ch == Keypad::Delete && heldShiftKeys ? 'c' : key.symbol;
        }
        readoutRedraw |= calculator.handleKey(input);
        return;
    }
    if (screen == Screen::Home) {
        if (ch == Keypad::Enter) {
            showScreen(appScreen(homeLayout.appAt(selectedApp)), source);
        } else if (ch == 'q' || ch == 'p') {
            browseApps(ch == 'q' ? -1 : 1);
        } else if (ch == 'w' || ch == 's') {
            const int next = constrain(selectedApp + (ch == 's' ? 1 : -1), 0, AppCount - 1);
            if (next != selectedApp) {
                selectedApp = next;
                redraw = true;
            }
        } else if (ch == 'g') {
            showScreen(Screen::Settings, source);
        } else if (ch == 'd') {
            showScreen(Screen::Diagnostics, source);
        } else if (ch == 'u') {
            showScreen(Screen::Recorder, source);
        } else if (ch == 'f') {
            showScreen(Screen::Files, source);
        } else if (ch == 'i') {
            showScreen(Screen::Video, source);
        } else if (ch == 'z') {
            showScreen(Screen::Bluetooth, source);
        } else if (ch == 'e' || ch == 'x') {
            const bool https = ch == 'e' && source == InputSource::Keyboard && heldShiftKeys;
            showScreen(https ? Screen::Web : Screen::Gemini, source);
        } else if (ch == 'm') {
            showScreen(Screen::Radio, source);
        } else if (ch == 'c') {
            showScreen(Screen::Calculator, source);
        } else if (ch == 'k') {
            showScreen(Screen::Messages, source);
        } else if (ch == 'v') {
            showScreen(Screen::Contacts, source);
        } else if (ch == 'y') {
            showScreen(Screen::Phone, source);
        } else if (ch == 'j') {
            showScreen(Screen::Sms, source);
        } else if (ch == 't') {
            showScreen(Screen::Clock, source);
        } else if (ch == 'n') {
            showScreen(Screen::Notepad, source);
        } else if (ch == 'b') {
            showScreen(Screen::Calendar, source);
        } else if (ch == 'r') {
            showScreen(Screen::Reminders, source);
        } else if (ch == 'o') {
            showScreen(Screen::Weather, source);
        } else if (ch == 'l' && keypadReady) {
            showScreen(Screen::Locked, source);
        }
        return;
    }
    if (screen == Screen::Settings) {
        if (ch == Keypad::Delete) {
            showScreen(Screen::Home, source);
        } else if (ch == Keypad::Enter && settings.subpageSelected()) {
            showScreen(settingsSubpage(), source);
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
        } else if (ch == 'c') {
            showScreen(Screen::NetworkDiagnostics, source);
        } else if (ch == 'v') {
            showScreen(Screen::DisplayTest, source);
        } else if (ch == 'k') {
            showScreen(Screen::Storage, source);
        } else if (ch == 'b') {
            showScreen(Screen::BatteryLog, source);
        } else if (ch == 's' && diagnostics.sim == "SIM PIN") {
            showScreen(Screen::SimPin, source);
        } else if (ch == 'l') {
            showScreen(Screen::Cellular, source);
        }
        return;
    }
    if (screen == Screen::About || screen == Screen::Weather) {
        if (ch == Keypad::Delete) {
            showScreen(Screen::Home, source);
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

void handleInboxBack(InputSource source)
{
    if (screen == Screen::Sms) {
        handleSmsAction(smsMenu.handleKey({27, 0, 0}, false), source);
    } else if (meshMenu.handleKey({Keypad::Delete, 0, 0}, true)) {
        showScreen(Screen::Messages, source);
    }
}

void handleBezelBack()
{
    constexpr auto source = InputSource::Bezel;
    constexpr Keypad::Key back{Keypad::Delete, 0, 0};
    if (showingCallOverlay()) {
        handleKey(back, source);
    } else if (screen == Screen::Wifi) {
        const auto page = wifi.page();
        if (page == WifiMenu::Page::Password || page == WifiMenu::Page::Connecting) {
            wifi.handleKey(back, true);
        } else {
            showScreen(Screen::Home, source);
        }
    } else if (isMessageInbox(screen)) {
        handleInboxBack(source);
    } else if (screen == Screen::Phone && !phoneMenu.busy()) {
        handleKey({27, 0, 0}, source);
    } else if (screen == Screen::Calculator) {
        showScreen(Screen::Home, source);
    } else if (screen == Screen::Notepad || screen == Screen::Calendar ||
               screen == Screen::Reminders || screen == Screen::Clock) {
        handleKey({27, 0, 0}, source);
    } else if ((screen == Screen::Ntp || screen == Screen::WeatherPlace || isReaderScreen(screen) ||
                screen == Screen::ManualClock || screen == Screen::NetworkDiagnostics ||
                screen == Screen::SimPin) && editingText()) {
        handleKey({27, 0, 0}, source);
    } else if (screen == Screen::Contacts && contactsMenu.editing()) {
        contactsMenu.handleKey(back, true);
        handleContactSelection(source);
    } else if (isMeshScreen(screen) && meshMenu.editing()) {
        meshMenu.handleKey(back, true);
    } else {
        handleKey(back, source);
    }
}

void handleTouch()
{
    const TouchInput::Events touch = TouchInput::read();
    if ((screen == Screen::Locked && !showingCallOverlay()) || powerOffChoice == PowerOffChoice::Shutdown) {
        return;
    }
    if (touch.buttons) {
        if (touch.buttons & BezelBack) {
            Serial.println("Touch button 1 pressed. Back");
            handleBezelBack();
        } else if (touch.buttons & BezelHome) {
            Serial.println("Touch button 2 pressed. Home");
            showScreen(Screen::Home, InputSource::Bezel);
        } else if (touch.buttons & BezelEnter) {
            Serial.println("Touch button 3 pressed. Enter");
            handleKey({Keypad::Enter, 0, 0}, InputSource::Bezel);
        }
        return;
    }
    if (touch.x < 0 || touch.x >= display.width() || touch.y < 0 || touch.y >= display.height()) {
        return;
    }
    if (showingCallOverlay()) {
        handlePhoneAction(phoneMenu.handleTap(touch.x, touch.y), InputSource::Touch);
        return;
    }
    if (isFileScreen(screen) && files.video().active()) {
        files.video().handleTap(touch.x, touch.y);
        return;
    }
    if (screen == Screen::DisplayTest && displayTest.running()) {
        showScreen(Screen::Diagnostics, InputSource::Touch);
        return;
    }
    if (screen != Screen::Locked && screen != Screen::Reminders && !editingText() &&
        displayedNotifications[ReminderSlot] && NotificationSlots[ReminderSlot].contains(touch.x, touch.y)) {
        showScreen(Screen::Reminders, InputSource::Touch);
        return;
    }
    if (screen != Screen::Home && HomeButton.contains(touch.x, touch.y)) {
        if (isMessageInbox(screen)) handleInboxBack(InputSource::Touch);
        else showScreen(Screen::Home, InputSource::Touch);
        return;
    }
    switch (screen) {
    case Screen::Messages:
        for (unsigned i = 0; i < MessageInboxes.size(); ++i) {
            if (inboxCard(i).contains(touch.x, touch.y)) {
                showScreen(MessageInboxes[i], InputSource::Touch);
                break;
            }
        }
        break;
    case Screen::Home: {
        for (unsigned i = 0; i < ReminderSlot; ++i) {
            auto slot = NotificationSlots[i];
            slot.height = 35;
            if (!displayedNotifications[i] || !slot.contains(touch.x, touch.y)) continue;
            showScreen(NotificationScreens[i], InputSource::Touch);
            if (screen == Screen::Phone) phoneMenu.openRecents();
            return;
        }
        if (PreviousApps.contains(touch.x, touch.y) || NextApps.contains(touch.x, touch.y)) {
            browseApps(PreviousApps.contains(touch.x, touch.y) ? -1 : 1);
            break;
        }
        const int first = firstAppOnPage();
        for (int i = first; i < endOfAppPage(first); ++i) {
            if (appCard(i - first).contains(touch.x, touch.y)) {
                selectedApp = i;
                showScreen(appScreen(homeLayout.appAt(i)), InputSource::Touch);
                break;
            }
        }
        break;
    }
    case Screen::Wifi: wifi.handleTap(touch.x, touch.y); break;
    case Screen::Bluetooth:
        handleBluetoothAction(BluetoothMenu::handleTap(touch.x, touch.y), InputSource::Touch);
        break;
    case Screen::Settings:
        if (settings.handleTap(touch.x, touch.y)) {
            showScreen(settingsSubpage(), InputSource::Touch);
        }
        break;
    case Screen::Ntp:
        if (ntpMenu.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Settings, InputSource::Touch);
        }
        break;
    case Screen::Notifications:
        if (notifications.handleTap(touch.x, touch.y)) showScreen(Screen::Settings, InputSource::Touch);
        break;
    case Screen::ManualClock:
        if (manualClockMenu.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Settings, InputSource::Touch);
        }
        break;
    case Screen::WeatherPlace:
        if (weatherMenu.handleTap(touch.x, touch.y, wifi.page() == WifiMenu::Page::Connected)) {
            showScreen(Screen::Settings, InputSource::Touch);
        }
        break;
    case Screen::TileOrder:
        if (homeLayout.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Settings, InputSource::Touch);
        }
        break;
    case Screen::Web:
    case Screen::Gemini:
        if (webReader.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Home, InputSource::Touch);
        }
        break;
    case Screen::PowerOff:
        if (PowerOffCancel.contains(touch.x, touch.y)) showScreen(Screen::Home, InputSource::Touch);
        if (PowerOffConfirm.contains(touch.x, touch.y)) powerOffChoice = PowerOffChoice::Shutdown;
        break;
    case Screen::AudioSettings:
    case Screen::Recorder:
    case Screen::Radio:
        if (audio.handleTap(touch.x, touch.y)) {
            showScreen(audioBackScreen(), InputSource::Touch);
        }
        break;
    case Screen::Files:
    case Screen::Video:
        handleFilesAction(files.handleTap(touch.x, touch.y), InputSource::Touch);
        break;
    case Screen::Export:
        if (exportMenu.handleTap(touch.x, touch.y)) showScreen(Screen::Files, InputSource::Touch);
        break;
    case Screen::Calculator: readoutRedraw |= calculator.handleTap(touch.x, touch.y); break;
    case Screen::Mesh:
    case Screen::MeshSettings:
        if (meshMenu.handleTap(touch.x, touch.y)) {
            showScreen(screen == Screen::MeshSettings ? Screen::Settings : Screen::Messages, InputSource::Touch);
        }
        break;
    case Screen::Contacts:
        contactsMenu.handleTap(touch.x, touch.y);
        handleContactSelection(InputSource::Touch);
        break;
    case Screen::Notepad:
        if (notepad.handleTap(touch.x, touch.y)) showScreen(Screen::Home, InputSource::Touch);
        break;
    case Screen::Calendar:
        handleCalendarAction(calendar.handleTap(touch.x, touch.y), InputSource::Touch);
        break;
    case Screen::Reminders:
        handleAlertAction(calendar.handleAlertTap(touch.x, touch.y, clockTools.countdownAlert()), InputSource::Touch);
        break;
    case Screen::Clock:
        if (clockTools.handleTap(touch.x, touch.y)) showScreen(Screen::Home, InputSource::Touch);
        break;
    case Screen::About:
    case Screen::Weather: break;
    case Screen::Diagnostics:
        if (RefreshButton.contains(touch.x, touch.y)) {
            refreshDiagnostics();
        } else if (NetworkTestsButton.contains(touch.x, touch.y)) {
            showScreen(Screen::NetworkDiagnostics, InputSource::Touch);
        } else if (DisplayTestButton.contains(touch.x, touch.y)) {
            showScreen(Screen::DisplayTest, InputSource::Touch);
        } else if (StorageButton.contains(touch.x, touch.y)) {
            showScreen(Screen::Storage, InputSource::Touch);
        } else if (BatteryLogButton.contains(touch.x, touch.y)) {
            showScreen(Screen::BatteryLog, InputSource::Touch);
        } else if (CellularButton.contains(touch.x, touch.y)) {
            showScreen(diagnostics.sim == "SIM PIN" ? Screen::SimPin : Screen::Cellular, InputSource::Touch);
        }
        break;
    case Screen::Storage:
        if (LogBack.contains(touch.x, touch.y)) handleKey({Keypad::Delete, 0, 0}, InputSource::Touch);
        else if (LogLatest.contains(touch.x, touch.y)) handleKey({'r', 0, 0}, InputSource::Touch);
        break;
    case Screen::BatteryLog:
        if (graphVisible) {
            for (unsigned i = 0; i < unsigned(BatteryHistory::Metric::Count); ++i) {
                if (GraphMetrics[i].contains(touch.x, touch.y)) {
                    refreshBatteryGraph(BatteryHistory::graph().hours, static_cast<BatteryHistory::Metric>(i));
                    return;
                }
            }
            if (GraphList.contains(touch.x, touch.y)) handleKey({'g', 0, 0}, InputSource::Touch);
            else if (GraphRange.contains(touch.x, touch.y)) handleKey({'t', 0, 0}, InputSource::Touch);
            else if (GraphRefresh.contains(touch.x, touch.y)) handleKey({'r', 0, 0}, InputSource::Touch);
        } else if (LogGraph.contains(touch.x, touch.y)) handleKey({'g', 0, 0}, InputSource::Touch);
        else if (LogBack.contains(touch.x, touch.y)) handleKey({Keypad::Delete, 0, 0}, InputSource::Touch);
        else if (LogLatest.contains(touch.x, touch.y)) handleKey({'r', 0, 0}, InputSource::Touch);
        else if (LogNewer.contains(touch.x, touch.y)) handleKey({'q', 0, 0}, InputSource::Touch);
        else if (LogOlder.contains(touch.x, touch.y)) handleKey({'p', 0, 0}, InputSource::Touch);
        break;
    case Screen::DisplayTest:
        if (displayTest.backButton().contains(touch.x, touch.y)) showScreen(Screen::Diagnostics, InputSource::Touch);
        else if (displayTest.runButton().contains(touch.x, touch.y)) displayTest.start();
        break;
    case Screen::NetworkDiagnostics:
        if (networkDiagnostics.handleTap(touch.x, touch.y)) {
            showScreen(Screen::Diagnostics, InputSource::Touch);
        }
        break;
    case Screen::SimPin:
        handleSimPinAction(simPinMenu.handleTap(touch.x, touch.y), InputSource::Touch);
        break;
    case Screen::Cellular:
        if (CellularAuto.contains(touch.x, touch.y)) selectCellularMode(CellularMode::Auto);
        else if (CellularLte.contains(touch.x, touch.y)) selectCellularMode(CellularMode::Lte);
        else if (CellularBack.contains(touch.x, touch.y)) showScreen(Screen::Diagnostics, InputSource::Touch);
        else if (CellularRefresh.contains(touch.x, touch.y)) cellularRefreshPending = true;
        break;
    case Screen::Phone:
        handlePhoneAction(phoneMenu.handleTap(touch.x, touch.y), InputSource::Touch);
        break;
    case Screen::Sms:
        handleSmsAction(smsMenu.handleTap(touch.x, touch.y), InputSource::Touch);
        break;
    case Screen::Locked: break;
    }
}

void printCycleStatus()
{
    Serial.printf("Cycle | Total %lu | Last %d | Ref %d | %s | %s\n",
                  static_cast<unsigned long>(power.dischargeTotal), power.lastDischargeMah,
                  power.fullReferenceMah, cycleLabel(power.lastResult),
                  !power.calibrationSaved ? "unsaved" : power.calibrationFallback ? "LittleFS" : "NVS");
    Serial.printf("Cycle | Now %s | Window %d/%d | %s\n", cycleLabel(power.cycleIssue),
                  power.dischargeSamples, BatteryCalibration::Window, FirmwareVersion);
}

void pollInputs()
{
    if (keypadReady) {
        const bool wasLocked = screen == Screen::Locked;
        // The controller has a ten-event FIFO. Bit 7 is set on key-down.
        for (uint8_t pending = min(keypad.available(), uint8_t{10}); pending > 0; --pending) {
            const uint8_t event = keypad.getEvent();
            const uint8_t index = event & 0x7F;
            const Keypad::Key key = Keypad::decode(index);
            if (key.normal == ' ') {
                spaceHeld = (event & 0x80) != 0;
            }
            if (key.normal == Keypad::Shift) {
                const uint64_t bit = uint64_t{1} << index;
                heldShiftKeys = (event & 0x80) ? heldShiftKeys | bit : heldShiftKeys & ~bit;
            } else if ((event & 0x80) && key.normal != 0 &&
                       (!wasLocked || screen == Screen::Locked)) {
                handleKey(key, InputSource::Keyboard);
            }
        }
        if (keypadWakeReady && digitalRead(Board::KeypadInterrupt) == LOW) {
            // The interrupt remains asserted if new events entered the FIFO.
            keypad.writeRegister(TCA8418_REG_INT_STAT, TCA8418_REG_STAT_K_INT);
        }
    }
    pendingWakeCause = ESP_SLEEP_WAKEUP_UNDEFINED;
    while (powerOffChoice != PowerOffChoice::Shutdown && Serial.available()) {
        const int raw = Serial.read();
        const int ch = tolower(raw);
        if (screen == Screen::Home && (ch == '[' || ch == ']' || ch == '=' || ch == '!')) {
            const char shortcut = ch == '[' ? 'n' : ch == ']' ? 'b' : ch == '=' ? 't' : 'r';
            handleKey({shortcut, 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Home && ch == '>') {
            handleKey({'x', 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Home && ch == '?') {
            Serial.printf("Home | Tile %d/%d | %s\n", selectedApp + 1, AppCount,
                          screenName(appScreen(homeLayout.appAt(selectedApp))));
        } else if ((screen == Screen::Home || screen == Screen::Diagnostics) && raw == '@') {
            updateStatusBar(true);
            printCycleStatus();
            MeshRadio::printPeerStatus();
        } else if (screen == Screen::Home && raw == 'Z') {
            handleKey({'z', 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Bluetooth && ch != 'b') {
            if (ch == '?') BluetoothMenu::printStatus();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Home && raw == 'I') {
            showScreen(Screen::Video, InputSource::Usb);
        } else if (screen == Screen::Home && raw == 'E') {
            showScreen(Screen::Web, InputSource::Usb);
        } else if (screen == Screen::Notepad || screen == Screen::Calendar ||
                   screen == Screen::Reminders || screen == Screen::Clock) {
            if (ch == 31 || (ch == '?' && !editingText())) {
                if (screen == Screen::Notepad) notepad.printStatus();
                else if (screen == Screen::Clock) clockTools.printStatus();
                else calendar.printStatus();
            } else if (ch > 0) {
                if (screen == Screen::Clock && ch == 't') DeviceClock::printStatus();
                const char key = ch == 127 ? Keypad::Delete : static_cast<char>(editingText() ? raw : ch);
                handleKey({key, 0, 0}, InputSource::Usb);
            }
        } else if (screen == Screen::Calculator) {
            if (ch == '?') {
                calculator.printStatus();
            } else if (ch > 0) {
                handleKey({static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        } else if (screen == Screen::Contacts) {
            if (ch == '?' && !contactsMenu.editing()) {
                contactsMenu.printStatus();
            } else if (ch > 0) {
                const char key = ch == 127 ? Keypad::Delete : static_cast<char>(contactsMenu.editing() ? raw : ch);
                handleKey({key, key, key}, InputSource::Usb);
            }
        } else if (isMeshScreen(screen)) {
            if (ch == 'j' && !meshMenu.editing()) {
                MeshRadio::printStatus();
            } else if (ch > 0) {
                const char key = ch == 127 ? Keypad::Delete : static_cast<char>(meshMenu.editing() ? raw : ch);
                handleKey({key, key, key}, InputSource::Usb);
            }
        } else if (screen == Screen::PowerOff) {
            if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Phone) {
            if (ch == '?') phoneMenu.printStatus();
            else handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Messages) {
            if (ch == '?') printMessagesStatus();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Weather && ch == '?') {
            Weather::printStatus("App");
        } else if (screen == Screen::Weather && (ch == 127 || ch == Keypad::Delete)) {
            handleKey({Keypad::Delete, 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Sms) {
            if (ch == '?' && !smsMenu.editing()) smsMenu.printStatus();
            else {
                const char key = ch == 127 ? Keypad::Delete : static_cast<char>(smsMenu.editing() ? raw : ch);
                handleKey({key, key, key}, InputSource::Usb);
            }
        } else if (screen == Screen::Notifications) {
            if (ch == '?') notifications.printStatus();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Cellular || (screen == Screen::Diagnostics && ch == 'l')) {
            handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Diagnostics && ch == 'm') {
            printCellularDetails();
        } else if (screen == Screen::SimPin || (screen == Screen::Diagnostics && ch == 's')) {
            handleKey({static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Storage || (screen == Screen::Diagnostics && ch == 'k')) {
            if (ch == '?') StorageInfo::report();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::BatteryLog || (screen == Screen::Diagnostics && raw == 'B')) {
            if (ch == '?' && graphVisible) BatteryHistory::reportGraph();
            else if (ch == '?') BatteryHistory::report();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::DisplayTest || (screen == Screen::Diagnostics && ch == 'v')) {
            if (ch == '?') displayTest.report();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::NetworkDiagnostics || (screen == Screen::Diagnostics && ch == 'c')) {
            if (ch > 0) {
                const char key = ch == 127 ? Keypad::Delete : static_cast<char>(networkDiagnostics.editing() ? raw : ch);
                handleKey({key, 0, 0}, InputSource::Usb);
            }
        } else if (screen == Screen::ManualClock || (screen == Screen::Ntp && ntpMenu.editing()) ||
            (screen == Screen::WeatherPlace && weatherMenu.editing()) ||
            (isReaderScreen(screen) && webReader.editing())) {
            if (ch > 0) {
                const char key = ch == 127 ? Keypad::Delete : static_cast<char>(isReaderScreen(screen) ? raw : ch);
                handleKey({key, 0, 0}, InputSource::Usb);
            }
        } else if (ch == 't' && screen != Screen::Gemini) {
            DeviceClock::printStatus();
        } else if (screen == Screen::TileOrder || isReaderScreen(screen)) {
            if (ch == '?' && isReaderScreen(screen)) {
                webReader.printStatus();
            } else if (ch > 0) {
                handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        } else if (isFileScreen(screen)) {
            if (ch == '?') {
                files.printStatus();
            } else if (ch == 'x') {
                audio.printStatus();
            } else if (ch == 'u') {
                handleKey({'x', 0, 0}, InputSource::Usb);
            } else if (ch == 'y') {
                CardRecordings::printStatus();
            } else if (ch > 0) {
                handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        } else if (screen == Screen::Export) {
            if (ch == '?') exportMenu.printStatus();
            else if (ch > 0) handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Settings && (ch == 'q' || ch == 'p' || ch == '?')) {
            if (ch == '?') {
                settings.printPage();
            } else {
                handleKey({static_cast<char>(ch), 0, 0}, InputSource::Usb);
            }
        } else if (ch == 'p' && screen != Screen::Recorder) {
            settings.printStatus();
        } else if (ch == 'z') {
            printLockSleepStatus();
        } else if (ch == 'j') {
            MeshRadio::printStatus();
        } else if (ch == 'o' && !isAudioScreen(screen)) {
            Weather::printStatus();
            Weather::printSource();
        } else if (ch == ' ' && !editingText()) {
            handleKey({' ', 0, 0}, InputSource::Usb);
        } else if (screen == Screen::Locked && ch != 'b') {
            if (ch == Keypad::Unlock) {
                handleKey({Keypad::Unlock, 0, 0}, InputSource::Usb);
            } else if (ch == 'i') {
                wifi.printStatus();
            } else if (ch == 'n') {
                Gps::printStatus();
            }
        } else if (ch == 'r' && !isAudioScreen(screen)) {
            if (wifi.page() == WifiMenu::Page::Networks) {
                wifi.startScan();
            }
            refreshDiagnostics();
        } else if (ch == 'i') {
            wifi.printStatus();
        } else if (ch == 'n') {
            Gps::printStatus();
        } else if (ch == 'x') {
            audio.printStatus();
        } else if (ch == 'y') {
            CardRecordings::printStatus();
        } else if (isAudioScreen(screen) &&
                   (ch == 'e' || ch == 'a' || ch == 'd' || ch == 'h' || ch == 'l' || ch == 'o' ||
                    ch == 'p' || ch == 'r' || ch == 's' || ch == 'w' || ch == '\n' || ch == '\b' || ch == 127)) {
            handleKey({ch == 127 ? Keypad::Delete : static_cast<char>(ch), 0, 0}, InputSource::Usb);
        } else if (ch == 'b') {
            updateStatusBar(true);
            printStatusBar();
            Serial.print("Battery gauge | Average: ");
            if (power.currentKnown) Serial.printf("%+d mA", power.averageCurrentMa);
            else Serial.print("-- mA");
            Serial.printf(" | Remaining: %s mAh | Raw SoC: %s%% | Full reference: %s mAh",
                          batteryValue(power.remainingMah).c_str(), batteryValue(power.gaugePercent).c_str(),
                          batteryValue(power.fullReferenceMah > 0 ? power.fullReferenceMah : -1).c_str());
            Serial.printf(" | Voltage: %s mV | Full: %s mAh | Design: %s mAh | Level: %s%%\n",
                          batteryValue(power.voltageMv).c_str(), batteryValue(power.fullChargeMah).c_str(),
                          batteryValue(power.designMah).c_str(), batteryValue(power.batteryPercent).c_str());
            Serial.printf("Battery estimate | Remaining: %s mAh\n", batteryValue(power.estimatedMah).c_str());
            Serial.printf("Battery guard | %s | Low: %d mV | Urgent: %d mV\n",
                          batteryGuard.pending() ? "Confirming" : "Idle", BatteryGuard::LowMv, BatteryGuard::UrgentMv);
            if (power.calibrationSamples >= 0) {
                Serial.printf("Battery capacity | Default: %d mAh | Calibrated: %d mAh | Last full charge: %s mAh\n",
                              BatteryCalibration::DefaultMah, power.fullReferenceMah, batteryValue(power.lastFullMah).c_str());
                Serial.printf("Battery integration | %s | Discharged: %s mAh | Last discharge: %s mAh | Cycles: %d/%d\n",
                              power.fromFull ? "From full" : "Provisional", batteryValue(power.dischargeMah).c_str(),
                              batteryValue(power.lastDischargeMah).c_str(), power.dischargeSamples, BatteryCalibration::Window);
                Serial.printf("Battery calibration | Samples: %d/%d | Phase: %s | Settled: %s | Saved: %s\n",
                              power.calibrationSamples, BatteryCalibration::Window, power.calibrationPhase,
                              power.calibrationSettled ? "yes" : "no", power.calibrationSaved ? "yes" : "no");
                printCycleStatus();
            }
        } else if (screen == Screen::Home || screen == Screen::Settings || screen == Screen::Ntp ||
                   screen == Screen::WeatherPlace) {
            if (ch == 'h' || ch == 'g' || ch == 'd' || ch == 'u' || ch == 'm' || ch == 'c' || ch == 'w' || ch == 's' ||
                 ch == 'k' || ch == 'v' || ch == 'f' || ch == 'e' || ch == 'a' || ch == 'l' ||
                 ch == '\n' || ch == '\b' || ch == 127) {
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
    Wire.begin(Board::I2cSda, Board::I2cScl);
    checkBootBattery();
    MeshRadio::beginIdentity();
    BoardIO::setExpanderOutput(Board::KeypadReset, true);
    delay(10);
    keypadReady = keypad.begin(Board::KeypadAddress, &Wire) &&
                  keypad.matrix(Board::KeypadRows, Board::KeypadColumns);
    if (keypadReady) {
        keypad.flush();
        pinMode(Board::KeypadInterrupt, INPUT_PULLUP);
        const int config = BoardIO::readRegister(Board::KeypadAddress, TCA8418_REG_CFG);
        // Retain CPU power with this Arduino/PSRAM build. Light sleep still gates its clocks.
        keypadWakeReady = config >= 0 &&
                          BoardIO::writeRegister(Board::KeypadAddress, TCA8418_REG_CFG,
                                                 config | TCA8418_REG_CFG_KE_IEN) &&
                          esp_sleep_enable_ext0_wakeup(KeypadWakePin, 0) == ESP_OK &&
                          esp_sleep_pd_config(ESP_PD_DOMAIN_CPU, ESP_PD_OPTION_ON) == ESP_OK &&
                          esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON) == ESP_OK;
        if (!keypadWakeReady) {
            Serial.println("Lock sleep: keypad wake unavailable.");
        }
    }

    Weather::begin();
    settings.begin();
    homeLayout.begin();
    DeviceClock::begin();
    OrganizerStore::begin();
    notepad.begin();
    calendar.begin();
    audio.begin();
    notifications.begin();
    Contacts::begin();
    phoneHistory.begin();
    smsMenu.begin();
    TouchInput::begin();
    startSharedSpi();
    CardRecordings::mount();
    CardRecordings::printStatus();
    MeshRadio::begin();
    display.init(0, true, 2, false);
    display.setRotation(0);
    display.setTextColor(GxEPD_BLACK);
    display.setTextWrap(false);
    display.epd2.setBusyCallback([](const void*) {
        audio.update();
        files.video().pumpAudio();
        MeshRadio::poll();
        delay(1);
    });

    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    Serial.printf("%s %s\n", FirmwareName, FirmwareVersion);
    if (settings.wifiEnabled()) wifi.begin();
    else wifi.setEnabled(false);
    updateClockDisplay(true);
    updateStatusBar(true);
    drawSplash();
    refreshDiagnostics(modemSupplyAlreadyOn());
    Serial.println("UI | Home at boot");
}

void loop()
{
    Gps::update();
    audio.update();
    MeshRadio::update();
    if (!wifiSuspended) {
        wifi.update();
    }
    DeviceClock::update(!wifiSuspended && wifi.page() == WifiMenu::Page::Connected, Gps::utcNow());
    settings.update();
    if (screen == Screen::Bluetooth && BluetoothMenu::update()) redraw = true;
    pollInputs();
    handleTouch();
    if (powerOffChoice == PowerOffChoice::Shutdown) powerOff();
    if (cellularRefreshPending) refreshCellular();
    if (phoneRefreshPending) refreshPhone();
    updatePhone();
    updateSms();
    const uint32_t meshAlerts = MeshRadio::alertCount();
    if (meshAlerts != noticedMeshAlerts) {
        noticedMeshAlerts = meshAlerts;
        notifications.receive(NotificationSettings::Source::LoRa);
    }
    if (screen != Screen::Locked || !lockSleep.powerSaving) {
        notifications.update(phoneMenu.call() == PhoneMenu::Call::Incoming, phoneMenu.busy() || modemAudioRouted);
    }
    updateModemTime();
    calendar.update(DeviceClock::utcNow());
    clockTools.update();
    weatherMenu.update();
    webReader.update();
    networkDiagnostics.update();
    const bool weatherChanged = Weather::update(screen != Screen::Locked && wifi.page() == WifiMenu::Page::Connected);
    if (weatherChanged) {
        if (screen == Screen::Home) {
            readoutRedraw = true;
        } else if (screen == Screen::Locked || screen == Screen::Weather) {
            redraw = true;
        }
    }
    audio.updateStorage();
    if (wifi.takeRedraw() && screen == Screen::Wifi) {
        fullRedraw |= displayedPage != wifi.page();
        redraw = true;
    }
    if (settings.takeRedraw() && screen == Screen::Settings) {
        redraw = true;
    }
    if (notifications.takeRedraw() && screen == Screen::Notifications) {
        redraw = true;
    }
    if (ntpMenu.takeRedraw() && screen == Screen::Ntp) {
        redraw = true;
    }
    if (manualClockMenu.takeRedraw() && screen == Screen::ManualClock) {
        redraw = true;
    }
    if (weatherMenu.takeRedraw() && screen == Screen::WeatherPlace) {
        redraw = true;
    }
    if (audio.takeRedraw() && (isAudioScreen(screen) || isFileScreen(screen))) {
        redraw = true;
    }
    if (files.takeRedraw() && isFileScreen(screen)) {
        redraw = true;
    }
    if (exportMenu.takeRedraw() && screen == Screen::Export) redraw = true;
    if (homeLayout.takeRedraw() && screen == Screen::TileOrder) {
        redraw = true;
    }
    if (webReader.takeRedraw() && isReaderScreen(screen)) {
        redraw = true;
    }
    if (networkDiagnostics.takeRedraw() && screen == Screen::NetworkDiagnostics) {
        redraw = true;
    }
    if (simPinMenu.takeRedraw() && screen == Screen::SimPin) {
        redraw = true;
    }
    if (phoneMenu.takeRedraw() && (screen == Screen::Phone || showingCallOverlay())) {
        redraw = true;
    }
    if (smsMenu.takeRedraw() && screen == Screen::Sms) {
        redraw = true;
    }
    const uint32_t meshRevision = MeshRadio::revision();
    if (meshRevision != displayedMeshRevision) {
        displayedMeshRevision = meshRevision;
        if (screen == Screen::Locked || screen == Screen::Diagnostics ||
            (screen == Screen::Mesh && !meshMenu.editing())) {
            redraw = true;
        }
    }
    if (meshMenu.takeRedraw() && isMeshScreen(screen)) {
        redraw = true;
    }
    if (contactsMenu.takeRedraw() && screen == Screen::Contacts) {
        redraw = true;
    }
    if (notepad.takeRedraw() && screen == Screen::Notepad) redraw = true;
    if (calendar.takeRedraw() && (screen == Screen::Calendar || screen == Screen::Reminders)) redraw = true;
    if (clockTools.takeRedraw() && screen == Screen::Clock) redraw = true;
    if (clockTools.takeReadoutRedraw() && screen == Screen::Clock) readoutRedraw = true;
    if (screen == Screen::Diagnostics) {
        updateGpsDiagnostics();
    }
    if (screen == Screen::Diagnostics || screen == Screen::Cellular) {
        updateLteDiagnostics();
    }
    updateClockDisplay();
    const int64_t nowUs = esp_timer_get_time();
    const bool logDue = nowUs >= BatteryHistory::deadline();
    updateStatusBar(logDue);
    checkRunningBattery();
    if (logDue) {
        // SD shares SPI with e-paper and LoRa. Only access it here, outside BUSY callbacks.
        BatteryHistory::sample(nowUs, DeviceClock::utcNow(), power);
        if (screen == Screen::BatteryLog && graphVisible) {
            refreshBatteryGraph(BatteryHistory::graph().hours, BatteryHistory::graph().metric);
        } else if (screen == Screen::BatteryLog && !BatteryHistory::page().newer) {
            BatteryHistory::load();
            redraw = true;
        }
    }
    renderIfNeeded();
    MeshRadio::flushInbox();
    sleepWhileLocked();
    delay(10);
}
