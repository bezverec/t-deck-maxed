#include "mesh_radio.h"

#include <Arduino.h>
#include <Preferences.h>
#include <RadioLib.h>
#include <SPI.h>
#include <esp_random.h>
#include <esp_mac.h>

#include "board_io.h"
#include "board_pins.h"

namespace MeshRadio {
namespace {
constexpr float FrequencyMHz = 869.525f;
constexpr float BandwidthKHz = 250.0f;
constexpr uint8_t SyncWord = 0x2b;
constexpr uint8_t PreambleSymbols = 16;
constexpr uint8_t InboxSize = 12;
constexpr uint8_t SenderCount = 24;
constexpr uint32_t DuplicateLifetimeMs = 10 * 60000UL;
constexpr uint32_t RetryMs = 15000;
constexpr char Namespace[] = "tdeck-mesh";
constexpr char SettingsKey[] = "settings-v2";
constexpr char LegacySettingsKey[] = "settings-v1";
constexpr size_t LegacyFields = offsetof(Settings, externalAntenna);
constexpr size_t LegacySize = (LegacyFields + alignof(Settings) - 1) / alignof(Settings) * alignof(Settings);

Module module(Board::RadioCs, Board::RadioIrq, Board::RadioReset, Board::RadioBusy, SPI);
SX1262 radio(&module);
Settings config{};
bool suspended = false;
bool powered = false;
bool listening = false;
bool transmitting = false;
bool triedStart = false;
int16_t error = 0;
uint32_t lastStart = 0;
uint32_t localNode = 0;
uint32_t rxFrames = 0;
uint32_t crcErrors = 0;
uint32_t sent = 0;
uint32_t changes = 0;
uint32_t nextTx = 0;
uint32_t txDeadline = 0;
uint32_t txStartedAt = 0;
uint32_t txDelay = 0;
uint32_t nextAnnouncement = 0;
uint8_t attempts = 0;
size_t pendingLength = 0;
uint8_t pending[MeshPacket::MaxFrame];
const char* notice = "";

Message inbox[InboxSize]{};
uint8_t newest = InboxSize - 1;
uint8_t messages = 0;
struct Sender {
    uint32_t id;
    char name[MeshPacket::MaxName + 1];
};
Sender senders[SenderCount]{};
uint8_t nextSender = 0;
struct Seen {
    uint32_t from;
    uint32_t id;
    uint32_t at;
};
Seen seen[48]{};
uint8_t nextSeen = 0;

bool reached(uint32_t now, uint32_t deadline)
{
    return static_cast<int32_t>(now - deadline) >= 0;
}

void changeNotice(const char* text)
{
    notice = text;
    ++changes;
}

void cancelTransmission()
{
    if (pendingLength || transmitting) {
        pendingLength = 0;
        transmitting = false;
        changeNotice("Send cancelled");
    }
}

void stopRadio()
{
    cancelTransmission();
    if (powered) {
        radio.sleep();
        BoardIO::writeExpanderPin(Board::RadioPower, false);
    }
    powered = listening = false;
    triedStart = false;
}

bool listen()
{
    error = radio.startReceive();
    listening = error == RADIOLIB_ERR_NONE;
    return listening;
}

void startRadio()
{
    if (suspended || !config.enabled) {
        return;
    }
    stopRadio();
    triedStart = true;
    lastStart = millis();
    if (!BoardIO::setExpanderOutput(Board::RadioAntenna, !config.externalAntenna) ||
        !BoardIO::setExpanderOutput(Board::RadioPower, true)) {
        error = RADIOLIB_ERR_UNKNOWN;
        ++changes;
        return;
    }
    powered = true;
    delay(10);
    // Board TCXO voltage, as in the vendor firmware.
    const auto modem = profile(config.preset);
    error = radio.begin(modem.frequencyMHz, modem.bandwidthKHz, modem.spreadingFactor, modem.codingRate,
                        modem.syncWord, config.power, modem.preambleSymbols, 2.4f);
    if (error == RADIOLIB_ERR_NONE) {
        error = radio.setRxBoostedGainMode(config.boosted);
    }
    if (error == RADIOLIB_ERR_NONE) {
        listen();
    }
    ++changes;
}

void rememberSender(const MeshPacket::Received& packet)
{
    const char* name = packet.text[0] ? packet.text : packet.shortName;
    Sender* entry = nullptr;
    for (auto& sender : senders) {
        if (sender.id == packet.from) {
            if (strcmp(sender.name, name) == 0) {
                return;
            }
            entry = &sender;
            break;
        }
    }
    if (!entry) {
        entry = &senders[nextSender];
        nextSender = (nextSender + 1) % SenderCount;
    }
    const uint32_t previous = entry->id;
    entry->id = packet.from;
    strlcpy(entry->name, name, sizeof(entry->name));
    for (const auto& item : inbox) {
        if (item.from == packet.from || (previous && item.from == previous)) {
            ++changes;
            break;
        }
    }
}

void accept(MeshPacket::Received& packet, int16_t rssi)
{
    const uint32_t now = millis();
    for (const auto& entry : seen) {
        if (entry.from == packet.from && entry.id == packet.id && now - entry.at < DuplicateLifetimeMs) {
            return;
        }
    }
    seen[nextSeen] = {packet.from, packet.id, now};
    nextSeen = (nextSeen + 1) % (sizeof(seen) / sizeof(seen[0]));
    if (packet.type == MeshPacket::Type::NodeInfo) {
        rememberSender(packet);
        return;
    }
    newest = (newest + 1) % InboxSize;
    if (messages < InboxSize) {
        ++messages;
    }
    auto& incoming = inbox[newest];
    incoming.from = packet.from;
    incoming.rssi = rssi;
    incoming.preset = config.preset;
    strlcpy(incoming.text, packet.text, sizeof(incoming.text));
    ++changes;
    // Keep received message contents out of the serial log.
    Serial.printf("Mesh | Text received | %s | RSSI %d dBm | Inbox %u\n",
                  channelName(incoming.preset), rssi, messages);
}

const char* cannotQueue()
{
    if (!config.enabled || !config.transmit) {
        return "Enable TX in LoRa settings";
    }
    if (suspended || (!listening && !transmitting)) {
        return "Radio unavailable";
    }
    if (pendingLength || transmitting) {
        return "Send already queued";
    }
    const uint32_t now = millis();
    if (txDelay && now - txStartedAt < txDelay) {
        return "Wait for TX interval";
    }
    return nullptr;
}

const char* queue(size_t length)
{
    if (!length) {
        return "Cannot encode packet";
    }
    pendingLength = length;
    attempts = 0;
    nextTx = millis() + 100 + esp_random() % 451;
    changeNotice("Queued");
    return nullptr;
}

void trySend(uint32_t now)
{
    const int16_t scan = radio.scanChannel();
    if (scan != RADIOLIB_CHANNEL_FREE) {
        listen();
        if (++attempts >= 5 || scan != RADIOLIB_LORA_DETECTED) {
            pendingLength = 0;
            changeNotice(scan == RADIOLIB_LORA_DETECTED ? "Channel busy, try later" : "Channel check failed");
        } else {
            nextTx = millis() + 400 + esp_random() % 1201;
        }
        return;
    }
    const uint32_t airtimeMs = (radio.getTimeOnAir(pendingLength) + 999) / 1000;
    const int16_t result = radio.startTransmit(pending, pendingLength);
    pendingLength = 0;
    if (result != RADIOLIB_ERR_NONE) {
        listen();
        changeNotice("Transmit failed");
        return;
    }
    transmitting = true;
    listening = false;
    txDeadline = now + airtimeMs * 2 + 500;
    txStartedAt = now;
    // Leave at least nine packet times of silence after each transmission (10% duty cycle).
    txDelay = max(config.minSendSeconds * 1000UL, airtimeMs * 10UL);
    changeNotice("Sending");
}

bool valid(const Settings& candidate)
{
    const size_t nameLength = strnlen(candidate.name, sizeof(candidate.name));
    const size_t shortLength = strnlen(candidate.shortName, sizeof(candidate.shortName));
    return nameLength && nameLength <= MeshPacket::MaxName && shortLength && shortLength <= MeshPacket::MaxCallsign &&
           (candidate.preset == Preset::MediumFast || candidate.preset == Preset::LongFast) &&
           candidate.enabled <= 1 && candidate.transmit <= 1 && candidate.boosted <= 1 &&
           candidate.externalAntenna <= 1 && candidate.ignoreMqtt <= 1 &&
           candidate.lockPreview <= 1 && candidate.hops <= 7 && candidate.power >= 5 && candidate.power <= 20 &&
           candidate.minSendSeconds >= 30 && candidate.minSendSeconds <= 300 &&
           (candidate.announceMinutes == 0 || (candidate.announceMinutes >= 30 && candidate.announceMinutes <= 360));
}

void scheduleAnnouncement()
{
    nextAnnouncement = millis() + config.announceMinutes * 60000UL;
}

bool load(Preferences& prefs, Settings& candidate)
{
    if (!prefs.begin(Namespace, true)) {
        return false;
    }
    if (prefs.isKey(SettingsKey)) {
        return prefs.getBytesLength(SettingsKey) == sizeof(candidate) &&
               prefs.getBytes(SettingsKey, &candidate, sizeof(candidate)) == sizeof(candidate);
    }
    uint8_t legacy[LegacySize];
    if (prefs.getBytesLength(LegacySettingsKey) == LegacySize &&
        prefs.getBytes(LegacySettingsKey, legacy, sizeof(legacy)) == sizeof(legacy)) {
        memcpy(&candidate, legacy, LegacyFields);
        return true;
    }
    return false;
}
}

const char* channelName(Preset preset)
{
    return preset == Preset::MediumFast ? "MediumFast" : "LongFast";
}

Profile profile(Preset preset)
{
    return {FrequencyMHz, BandwidthKHz, static_cast<uint8_t>(preset == Preset::MediumFast ? 9 : 11),
            5, SyncWord, PreambleSymbols};
}

void begin()
{
    uint8_t mac[6]{};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        for (size_t i = 2; i < sizeof(mac); ++i) {
            localNode = (localNode << 8) | mac[i];
        }
    }
    if (localNode < 4 || localNode == MeshPacket::Broadcast) {
        localNode = (esp_random() & 0x7fffffff) | 0x40000000;
        Preferences identity;
        if (identity.begin(Namespace, false)) {
            const uint32_t stored = identity.getUInt("node", 0);
            if (stored >= 4 && stored != MeshPacket::Broadcast) {
                localNode = stored;
            } else {
                identity.putUInt("node", localNode);
            }
        }
    }
    Preferences prefs;
    Settings candidate{};
    if (load(prefs, candidate) && valid(candidate)) {
        config = candidate;
    }
    pinMode(Board::RadioIrq, INPUT);
    scheduleAnnouncement();
    startRadio();
    printStatus();
}

const Settings& settings()
{
    return config;
}

bool save(const Settings& candidate)
{
    if (!valid(candidate)) {
        return false;
    }
    Preferences prefs;
    if (!prefs.begin(Namespace, false) || prefs.putBytes(SettingsKey, &candidate, sizeof(candidate)) != sizeof(candidate)) {
        return false;
    }
    const bool reconfigure = config.enabled != candidate.enabled || config.preset != candidate.preset ||
                             config.power != candidate.power || config.boosted != candidate.boosted ||
                             config.externalAntenna != candidate.externalAntenna;
    const bool reschedule = config.announceMinutes != candidate.announceMinutes ||
                            config.transmit != candidate.transmit || config.enabled != candidate.enabled;
    config = candidate;
    if (!config.enabled || reconfigure) {
        stopRadio();
        startRadio();
    } else if (!config.transmit && (pendingLength || transmitting)) {
        stopRadio();
        startRadio();
    }
    if (reschedule) {
        scheduleAnnouncement();
    }
    ++changes;
    printStatus();
    return true;
}

void setSuspended(bool pause)
{
    if (suspended == pause) {
        return;
    }
    suspended = pause;
    if (pause) {
        stopRadio();
    } else {
        startRadio();
    }
    ++changes;
}

void poll()
{
    if (transmitting && (digitalRead(Board::RadioIrq) == HIGH || reached(millis(), txDeadline))) {
        const uint16_t flags = radio.getIrqFlags();
        const int16_t result = radio.finishTransmit();
        transmitting = false;
        if ((flags & RADIOLIB_SX126X_IRQ_TX_DONE) && result == RADIOLIB_ERR_NONE) {
            ++sent;
            changeNotice("Sent");
            Serial.printf("Mesh | TX complete | %s\n", channelName(config.preset));
        } else {
            changeNotice("Transmit timed out");
        }
        listen();
    }
    if (!listening || digitalRead(Board::RadioIrq) == LOW) {
        return;
    }
    uint8_t frame[MeshPacket::MaxFrame];
    const size_t length = radio.getPacketLength();
    const int16_t result = radio.readData(frame, sizeof(frame));
    const int16_t rssi = lroundf(radio.getRSSI());
    listen();
    if (result != RADIOLIB_ERR_NONE) {
        ++crcErrors;
        return;
    }
    ++rxFrames;
    MeshPacket::Received packet{};
    if (MeshPacket::decode(frame, length, channelName(config.preset), localNode, packet) &&
        !(config.ignoreMqtt && packet.viaMqtt)) {
        accept(packet, rssi);
    }
}

void update()
{
    poll();
    if (suspended || !config.enabled) {
        return;
    }
    const uint32_t now = millis();
    if (!listening && !transmitting && (!triedStart || now - lastStart >= RetryMs)) {
        startRadio();
        return;
    }
    if (listening && pendingLength && reached(now, nextTx)) {
        if (radio.getIrqFlags() & (RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_RX_DONE)) {
            // Give an already arriving packet a chance to finish before starting CAD.
            if (++attempts < 5) {
                nextTx = now + 650;
            } else {
                pendingLength = 0;
                changeNotice("Channel busy, try later");
            }
            return;
        }
        trySend(now);
    } else if (listening && !pendingLength && config.transmit &&
               config.announceMinutes && reached(now, nextAnnouncement)) {
        const char* errorMessage = queueNodeInfo();
        nextAnnouncement = now + (errorMessage ? 60000UL : config.announceMinutes * 60000UL);
    }
}

const char* status()
{
    if (!config.enabled) {
        return "Off";
    }
    if (suspended) {
        return "Paused by Power saver";
    }
    if (transmitting) {
        return "Sending";
    }
    return listening ? "Listening" : "Radio unavailable";
}

void printStatus()
{
    Serial.printf("Mesh | %s | EU_868 %.3f MHz | %s | TX %s | Hops %u | Min gap %u s | Node info %u min | %u dBm | Boost %s | Preview %s\n",
                  status(), FrequencyMHz, channelName(config.preset), config.transmit ? "on" : "off",
                  config.hops, config.minSendSeconds, config.announceMinutes, config.power,
                  config.boosted ? "on" : "off", config.lockPreview ? "on" : "off");
    Serial.printf("Mesh | Frames %lu | RX errors %lu | Inbox %u | Sent %lu | Radio code %d\n",
                  static_cast<unsigned long>(rxFrames), static_cast<unsigned long>(crcErrors), messages,
                  static_cast<unsigned long>(sent), error);
    const auto modem = profile(config.preset);
    Serial.printf("Mesh profile | BW %.0f kHz | SF %u | CR 4/%u | Sync 0x%02x | Preamble %u | Antenna %s | MQTT %s\n",
                  modem.bandwidthKHz, modem.spreadingFactor, modem.codingRate, modem.syncWord,
                  modem.preambleSymbols, config.externalAntenna ? "external" : "internal",
                  config.ignoreMqtt ? "ignored" : "allowed");
}

unsigned messageCount()
{
    return messages;
}

uint32_t revision()
{
    return changes;
}

const Message* message(unsigned offset)
{
    return offset < messages ? &inbox[(newest + InboxSize - offset) % InboxSize] : nullptr;
}

void senderName(uint32_t from, char* text, size_t length)
{
    for (const auto& sender : senders) {
        if (sender.id == from) {
            strlcpy(text, sender.name, length);
            return;
        }
    }
    snprintf(text, length, "!%08lx", static_cast<unsigned long>(from));
}

const char* queueText(const char* text)
{
    if (const char* reason = cannotQueue()) {
        return reason;
    }
    return queue(MeshPacket::encodeText(pending, channelName(config.preset), localNode, esp_random(),
                                        config.hops, text));
}

const char* queueNodeInfo()
{
    if (const char* reason = cannotQueue()) {
        return reason;
    }
    return queue(MeshPacket::encodeNodeInfo(pending, channelName(config.preset), localNode, esp_random(),
                                            config.hops, config.name, config.shortName));
}

const char* sendStatus()
{
    return notice;
}
}
