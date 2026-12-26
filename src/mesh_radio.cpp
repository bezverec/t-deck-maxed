#include "mesh_radio.h"

#include <Arduino.h>
#include <Preferences.h>
#include <RadioLib.h>
#include <SPI.h>
#include <bootloader_random.h>
#include <esp_random.h>
#include <esp_mac.h>
#include <mbedtls/hmac_drbg.h>
#include <mbedtls/platform_util.h>

#include "board_io.h"
#include "board_pins.h"
#include "mesh_inbox.h"
#include "mesh_delivery.h"
#include "mesh_text.h"
#include "organizer_store.h"

#include <cmath>

namespace MeshRadio {
namespace {
constexpr float BandStartMHz = 869.4f;
constexpr uint32_t AckTimeoutMs = 30000;
constexpr uint8_t SyncWord = 0x2b;
constexpr uint8_t PreambleSymbols = 16;
constexpr uint8_t SenderCount = 24;
constexpr uint32_t DuplicateLifetimeMs = 10 * 60000UL;
constexpr uint32_t RetryMs = 15000;
constexpr char Namespace[] = "tdeck-mesh";
constexpr char SettingsKey[] = "settings-v3";
constexpr char OldSettingsKey[] = "settings-v2";
constexpr char LegacySettingsKey[] = "settings-v1";
constexpr char PrivateKeyName[] = "x25519-v1";
constexpr char PeersKey[] = "peers-v1";
constexpr char PeersFile[] = "/mesh-peers-v2.bin";
constexpr char SecondaryKey[] = "secondary-v1";
constexpr char MuteKey[] = "mute-v1";
constexpr size_t LegacyFields = offsetof(Settings, externalAntenna);
constexpr size_t LegacySize = (LegacyFields + alignof(Settings) - 1) / alignof(Settings) * alignof(Settings);
constexpr size_t OldFields = offsetof(Settings, publicRelay);
constexpr size_t OldSize = (OldFields + alignof(Settings) - 1) / alignof(Settings) * alignof(Settings);

Module module(Board::RadioCs, Board::RadioIrq, Board::RadioReset, Board::RadioBusy, SPI);
SX1262 radio(&module);
Settings config{};
MeshChannel::Secondary secondaryChannel{};
uint8_t muteMask = 0;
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
uint32_t pendingAlerts = 0;
uint32_t nextTx = 0;
uint32_t txDeadline = 0;
uint32_t txStartedAt = 0;
uint32_t txDelay = 0;
uint32_t lastAirTime = 0;
uint32_t airTimeDelay = 0;
uint32_t nextAnnouncement = 0;
uint8_t attempts = 0;
size_t pendingLength = 0;
enum class Transmission { User, Direct, Ack, Relay };
Transmission txKind = Transmission::User;
uint8_t pending[MeshPacket::MaxFrame];
const char* notice = "";
uint32_t ackSent = 0;
uint32_t relayed = 0;
uint32_t ackSkipped = 0;
struct Acknowledgement {
    uint32_t to;
    uint32_t id;
    uint32_t queuedAt;
    uint8_t hops;
    bool proof;
};
Acknowledgement ackQueue[4]{};
uint32_t relayFrom = 0;
uint32_t relayId = 0;
struct DirectSend {
    uint32_t to;
    uint32_t id;
    uint32_t sentAt;
};
DirectSend directSend{};

Inbox inbox;
Reactions reactions;
SentHistory sentHistory;
Message queuedMessage{};
uint32_t queuedReactionTo = 0;
struct Sender {
    uint32_t id;
    char name[MeshPacket::MaxName + 1];
};
Sender senders[SenderCount]{};
uint8_t nextSender = 0;
struct Peer {
    uint32_t node;
    MeshCrypto::Key publicKey;
    char name[MeshPacket::MaxName + 1];
};
struct PeerBook {
    Peer items[PeerCapacity];
    uint8_t next;
};
PeerBook peers{};
static_assert(sizeof(PeerBook) == 2436, "Preserve the peers-v1 layout");
bool peersDirty = false;
bool peerStoreError = false;
bool peerMigration = false;
bool peerFile = false;
uint32_t nextPeerWrite = 0;
mbedtls_hmac_drbg_context drbg;
const MeshCrypto::Random Random{mbedtls_hmac_drbg_random, &drbg};
bool identityReady = false;
MeshCrypto::Key privateKey{};
MeshCrypto::Key publicKey{};
uint32_t sharedWith = 0;
MeshCrypto::Key sharedPeer{};
MeshCrypto::Key sharedSecret{};
struct Seen {
    uint32_t from;
    uint32_t id;
    uint32_t at;
    uint32_t ackAt;
    bool relayOffered;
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
    if (sentHistory.set(queuedMessage.packetId, Delivery::Cancelled)) ++changes;
    queuedMessage.packetId = 0;
    for (auto& ack : ackQueue) ack = {};
    if (directSend.id) {
        sentHistory.set(directSend.id, Delivery::Cancelled);
        directSend = {};
        changeNotice("Direct send cancelled");
    }
    if (pendingLength || transmitting) {
        pendingLength = 0;
        transmitting = false;
        if (txKind == Transmission::User) {
            changeNotice("Send cancelled");
        }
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
    const auto modem = profile(config.preset, config.frequencySlot);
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

Peer* findPeer(uint32_t node)
{
    for (auto& peer : peers.items) {
        if (peer.node == node && node != 0) {
            return &peer;
        }
    }
    return nullptr;
}

const MeshCrypto::Key* keyFor(uint32_t node)
{
    const Peer* peer = findPeer(node);
    if (!identityReady || !peer) {
        return nullptr;
    }
    if (sharedWith == node && sharedPeer == peer->publicKey) {
        return &sharedSecret;
    }
    MeshCrypto::wipe(sharedSecret);
    sharedWith = 0;
    if (!MeshCrypto::sharedKey(privateKey, peer->publicKey, sharedSecret, Random)) {
        return nullptr;
    }
    sharedWith = node;
    sharedPeer = peer->publicKey;
    return &sharedSecret;
}

bool rememberPeer(uint32_t node, const MeshPacket::Received& packet, const char* name)
{
    if (peerStoreError && packet.hasPublicKey) return false;
    auto* entry = findPeer(node);
    if (entry && (!packet.hasPublicKey || entry->publicKey != packet.publicKey)) {
        // Keep the first known key for this node while it remains in the peer book.
        return false;
    }
    if (packet.hasPublicKey && !entry && MeshCrypto::validPublicKey(packet.publicKey)) {
        entry = &peers.items[peers.next];
        peers.next = (peers.next + 1) % PeerCapacity;
        *entry = {node, packet.publicKey, {}};
        strlcpy(entry->name, name, sizeof(entry->name));
        if (!peersDirty) {
            nextPeerWrite = millis() + 2000;
            peersDirty = true;
        }
        ++changes;
    }
    return true;
}

void rememberSender(uint32_t from, const MeshPacket::Received& packet)
{
    const char* name = packet.text[0] ? packet.text : packet.shortName;
    if (!rememberPeer(from, packet, name)) {
        return;
    }
    Sender* entry = nullptr;
    for (auto& sender : senders) {
        if (sender.id == from) {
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
    entry->id = from;
    strlcpy(entry->name, name, sizeof(entry->name));
    for (unsigned i = 0; i < inbox.size(); ++i) {
        const uint32_t sender = inbox.message(i)->from;
        if (sender == from || (previous && sender == previous)) {
            ++changes;
            break;
        }
    }
}

Seen* findSeen(const MeshPacket::Header& header, uint32_t now)
{
    for (auto& entry : seen) {
        if (entry.from == header.from && entry.id == header.id && now - entry.at < DuplicateLifetimeMs) {
            return &entry;
        }
    }
    return nullptr;
}

Seen& rememberPacket(const MeshPacket::Header& header, uint32_t now)
{
    auto& entry = seen[nextSeen];
    entry = {header.from, header.id, now, 0, false};
    nextSeen = (nextSeen + 1) % (sizeof(seen) / sizeof(seen[0]));
    return entry;
}

void rememberMessage(const MeshPacket::Header& header, const MeshPacket::Received& packet, const Signal& signal,
                     uint32_t channelToken)
{
    Message incoming{};
    incoming.from = header.from;
    incoming.signal = signal;
    incoming.delivery = Delivery::Received;
    incoming.preset = config.preset;
    incoming.direct = header.to == localNode;
    incoming.peer = incoming.direct ? header.from : MeshPacket::Broadcast;
    incoming.encrypted = header.encryptedDirect();
    incoming.reaction = packet.reaction;
    incoming.packetId = header.id;
    incoming.slot = profile(config.preset, config.frequencySlot).slot;
    incoming.channelToken = channelToken;
    if (packet.reaction && packet.replyId) {
        const char* text = packet.text;
        if (reactions.add(incoming, packet.replyId, MeshText::next(text))) {
            ++changes;
            Serial.println("Mesh | Reaction received");
        }
        return;
    }
    incoming.unread = !packet.reaction;
    if (incoming.unread && alertsFor(incoming)) ++pendingAlerts;
    strlcpy(incoming.text, packet.text, sizeof(incoming.text));
    inbox.add(incoming, header.id);
    ++changes;
    // Keep received message contents out of the serial log.
    Serial.printf("Mesh | %s received | %s | RSSI %d dBm | Inbox %u\n",
                  channelToken ? "Private text" : incoming.encrypted ? "Encrypted DM" : incoming.direct ? "Channel DM" : "Text",
                  channelName(incoming.preset), signal.rssi, inbox.size());
}

void stageMessage(uint32_t packetId, uint32_t peer, const char* text, uint32_t reactionTo,
                  uint32_t channelToken = 0)
{
    queuedMessage = {};
    queuedMessage.from = localNode;
    queuedMessage.packetId = packetId;
    queuedMessage.peer = peer;
    queuedMessage.direct = peer != MeshPacket::Broadcast;
    queuedMessage.encrypted = queuedMessage.direct;
    queuedMessage.preset = config.preset;
    queuedMessage.slot = profile(config.preset, config.frequencySlot).slot;
    queuedMessage.channelToken = channelToken;
    queuedMessage.delivery = Delivery::Queued;
    strlcpy(queuedMessage.text, text, sizeof(queuedMessage.text));
    queuedReactionTo = reactionTo;
    if (!reactionTo) sentHistory.add(queuedMessage, pending, pendingLength);
}

void recordSentMessage()
{
    if (!queuedMessage.packetId) return;
    if (queuedReactionTo) {
        const char* text = queuedMessage.text;
        reactions.add(queuedMessage, queuedReactionTo, MeshText::next(text));
        Serial.println("Mesh | Reaction transmitted");
    } else {
        sentHistory.set(queuedMessage.packetId, queuedMessage.direct ? Delivery::AwaitingAck : Delivery::Transmitted);
        if (queuedMessage.channelToken) Serial.println("Mesh | Private text transmitted");
    }
    queuedMessage.packetId = 0;
    ++changes;
}

const char* cannotQueue()
{
    if (!config.enabled || !config.transmit) {
        return "Enable TX in LoRa settings";
    }
    if (suspended || (!listening && !transmitting)) {
        return "Radio unavailable";
    }
    if (pendingLength || transmitting || directSend.id) {
        return "Send already queued";
    }
    const uint32_t now = millis();
    if (now - lastAirTime < airTimeDelay || now - txStartedAt < txDelay) {
        return "Wait for TX interval";
    }
    return nullptr;
}

bool userTransmission()
{
    return txKind == Transmission::User || txKind == Transmission::Direct;
}

const char* queue(size_t length, Transmission kind = Transmission::User)
{
    if (!length) {
        return "Cannot encode packet";
    }
    pendingLength = length;
    queuedMessage.packetId = 0;
    txKind = kind;
    attempts = 0;
    nextTx = millis() + 100 + esp_random() % 451;
    if (userTransmission()) {
        changeNotice("Queued");
    }
    return nullptr;
}

void sendFailed(const char* status)
{
    if (sentHistory.set(queuedMessage.packetId, Delivery::Failed)) ++changes;
    queuedMessage.packetId = 0;
    if (userTransmission()) changeNotice(status);
    if (txKind == Transmission::Direct) directSend = {};
    if (txKind == Transmission::Ack) ++ackSkipped;
}

void trySend(uint32_t now)
{
    const int16_t scan = radio.scanChannel();
    if (scan != RADIOLIB_CHANNEL_FREE) {
        listen();
        if (++attempts >= 5 || scan != RADIOLIB_LORA_DETECTED) {
            pendingLength = 0;
            sendFailed(scan == RADIOLIB_LORA_DETECTED ? "Channel busy, try later" : "Channel check failed");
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
        sendFailed("Transmit failed");
        return;
    }
    transmitting = true;
    sentHistory.set(queuedMessage.packetId, Delivery::Sending);
    listening = false;
    txDeadline = now + airtimeMs * 2 + 500;
    // Leave at least nine packet times of silence after each transmission (10% duty cycle).
    lastAirTime = now;
    airTimeDelay = airtimeMs * 10;
    if (userTransmission()) {
        txStartedAt = now;
        txDelay = config.minSendSeconds * 1000UL;
        changeNotice("Sending");
    }
}

bool valid(const Settings& candidate)
{
    const size_t nameLength = strnlen(candidate.name, sizeof(candidate.name));
    const size_t shortLength = strnlen(candidate.shortName, sizeof(candidate.shortName));
    return nameLength && nameLength <= MeshPacket::MaxName && shortLength && shortLength <= MeshPacket::MaxCallsign &&
           candidate.preset < Preset::Count && candidate.frequencySlot <= slotCount(candidate.preset) &&
           candidate.enabled <= 1 && candidate.transmit <= 1 && candidate.boosted <= 1 &&
           candidate.externalAntenna <= 1 && candidate.ignoreMqtt <= 1 && candidate.publicRelay <= 1 &&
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
    if (prefs.isKey(OldSettingsKey)) {
        uint8_t previous[OldSize];
        if (prefs.getBytesLength(OldSettingsKey) != sizeof(previous) ||
            prefs.getBytes(OldSettingsKey, previous, sizeof(previous)) != sizeof(previous)) return false;
        memcpy(&candidate, previous, OldFields);
        return true;
    }
    uint8_t legacy[LegacySize];
    if (prefs.getBytesLength(LegacySettingsKey) == LegacySize &&
        prefs.getBytes(LegacySettingsKey, legacy, sizeof(legacy)) == sizeof(legacy)) {
        memcpy(&candidate, legacy, LegacyFields);
        return true;
    }
    return false;
}

bool validPeers()
{
    if (peers.next >= PeerCapacity) return false;
    for (const auto& peer : peers.items) {
        if (!peer.node) continue;
        if (peer.node < 4 || peer.node == MeshPacket::Broadcast ||
            !memchr(peer.name, '\0', sizeof(peer.name))) return false;
    }
    return true;
}

void releaseLegacyPeers()
{
    Preferences prefs;
    if (prefs.begin(Namespace, false)) {
        peerMigration = prefs.isKey(PeersKey) && !prefs.remove(PeersKey);
    }
}

void savePeers(uint32_t now, bool force = false)
{
    if (peerStoreError || !peersDirty || (!force && !reached(now, nextPeerWrite))) return;
    if (validPeers() && OrganizerStore::writeRecord(PeersFile, &peers, sizeof(peers))) {
        peersDirty = false;
        peerFile = true;
        // Only release the old blob after an exact readback at the final path.
        if (peerMigration) releaseLegacyPeers();
        Serial.printf("Mesh peers | Verified %u | LittleFS\n", peerCount());
    } else {
        nextPeerWrite = now + 60000;
        Serial.println("Mesh | Could not save peer keys");
    }
}

void loadPeers()
{
    const auto result = OrganizerStore::readRecord(PeersFile, &peers, sizeof(peers));
    if (result == OrganizerStore::Load::Valid && validPeers()) {
        peerFile = true;
        // Resume cleanup if power was lost after the atomic rename.
        releaseLegacyPeers();
        return;
    }
    peers = {};
    Preferences prefs;
    if (result == OrganizerStore::Load::Missing && prefs.begin(Namespace, true)) {
        if (!prefs.isKey(PeersKey)) return;
        if (prefs.getBytes(PeersKey, &peers, sizeof(peers)) == sizeof(peers) && validPeers()) {
            prefs.end();
            peerMigration = peersDirty = true;
            savePeers(millis(), true);
            return;
        }
    }
    // Never overwrite unreadable pinned keys with an empty or partial cache.
    peers = {};
    peerStoreError = true;
    Serial.println("Mesh peers | Storage unavailable");
}

uint8_t responseHops(const MeshPacket::Header& header)
{
    const uint8_t travelled = header.startHops >= header.hops ? header.startHops - header.hops : config.hops;
    return min(travelled, config.hops);
}

void rememberAck(const MeshPacket::Header& header, bool proof, uint32_t now)
{
    if (!config.transmit) {
        ++ackSkipped;
        return;
    }
    Acknowledgement* free = nullptr;
    for (auto& ack : ackQueue) {
        if (ack.id == header.id && ack.to == header.from) return;
        if (!free && (!ack.id || now - ack.queuedAt >= AckTimeoutMs)) free = &ack;
    }
    if (free) *free = {header.from, header.id, now, responseHops(header), proof};
    else ++ackSkipped;
}

void stageAck(uint32_t now)
{
    if (!config.transmit || !listening || pendingLength || transmitting || now - lastAirTime < airTimeDelay) return;
    for (auto& ack : ackQueue) {
        if (!ack.id) continue;
        if (now - ack.queuedAt >= AckTimeoutMs) {
            ++ackSkipped;
            ack = {};
            continue;
        }
        const auto* key = ack.proof ? keyFor(ack.to) : nullptr;
        if (ack.proof && !key) {
            ++ackSkipped;
            ack = {};
            continue;
        }
        const size_t size = MeshPacket::encodeAck(pending, channelName(config.preset), localNode, ack.to,
                                                   esp_random(), ack.hops, ack.id, key);
        ack = {};
        if (queue(size, Transmission::Ack)) ++ackSkipped;
        return;
    }
}

void acceptReceipt(const MeshPacket::Header& header, const MeshPacket::Received& packet, const Signal& signal)
{
    if (!directSend.sentAt || header.from != directSend.to || packet.requestId != directSend.id) return;
    if (packet.routingError) {
        sentHistory.set(directSend.id, Delivery::RoutingError, &signal);
        changeNotice("Peer reported a routing error");
        directSend = {};
        return;
    }
    const auto* key = packet.hasAckProof ? keyFor(header.from) : nullptr;
    const bool proven = header.encryptedDirect() || (key && MeshPacket::verifyAck(packet, header, *key));
    if (packet.hasAckProof && !proven) return;
    sentHistory.set(directSend.id, proven ? Delivery::VerifiedAck : Delivery::UnverifiedAck, &signal);
    directSend = {};
    changeNotice(proven ? "Delivered to peer" : "Peer ACK (unverified)");
    Serial.println(proven ? "Mesh | Direct ACK verified" : "Mesh | Direct ACK without proof");
    if (header.wantAck && header.id) rememberAck(header, header.encryptedDirect(), millis());
}

const char* queueNodeInfoTo(uint32_t to, uint32_t requestId, uint8_t hops)
{
    if (const char* reason = cannotQueue()) {
        return reason;
    }
    return queue(MeshPacket::encodeNodeInfo(pending, channelName(config.preset), localNode, esp_random(),
                                            hops, config.name, config.shortName,
                                            identityReady ? &publicKey : nullptr, to, requestId));
}

void accept(uint8_t* frame, size_t length, const MeshPacket::Header& header,
            const MeshPacket::Received& packet, const Signal& signal, uint32_t channelToken)
{
    if (packet.type == MeshPacket::Type::Routing) {
        acceptReceipt(header, packet, signal);
        return;
    }
    const uint32_t now = millis();
    Seen* seenBefore = findSeen(header, now);
    auto& seenEntry = seenBefore ? *seenBefore : rememberPacket(header, now);
    if (packet.type == MeshPacket::Type::NodeInfo) {
        if (!seenBefore) {
            rememberSender(header.from, packet);
            if (identityReady && header.to == localNode && packet.wantResponse && !packet.requestId) {
                queueNodeInfoTo(header.from, header.id, responseHops(header));
            }
        }
        return;
    }

    if (!seenBefore && !inbox.contains(header.from, header.id)) {
        rememberMessage(header, packet, signal, channelToken);
    }
    if (header.to == MeshPacket::Broadcast && header.hops < header.startHops) seenEntry.relayOffered = true;
    if (!channelToken && !seenEntry.relayOffered && config.transmit && config.publicRelay && !pendingLength &&
        now - lastAirTime >= airTimeDelay && MeshPacket::relayPublicText(frame, header, localNode)) {
        memcpy(pending, frame, length);
        relayFrom = header.from;
        relayId = header.id;
        queue(length, Transmission::Relay);
        seenEntry.relayOffered = true;
        nextTx += 400;  // Give other nodes a chance to relay first.
    }
    if (header.to == localNode && header.wantAck && header.id &&
        (!seenEntry.ackAt || now - seenEntry.ackAt >= 3000)) {
        rememberAck(header, header.encryptedDirect(), now);
        seenEntry.ackAt = now;
    }
}
}

void beginIdentity()
{
    // Seed before the ADC or wireless drivers start. Actual keys and nonces come from this DRBG.
    uint8_t entropy[48];
    bootloader_random_enable();
    esp_fill_random(entropy, sizeof(entropy));
    bootloader_random_disable();
    mbedtls_hmac_drbg_init(&drbg);
    const auto* hash = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const bool seeded = hash && mbedtls_hmac_drbg_seed_buf(&drbg, hash, entropy, sizeof(entropy)) == 0;
    mbedtls_platform_zeroize(entropy, sizeof(entropy));

    Preferences prefs;
    if (seeded && prefs.begin(Namespace, false)) {
        if (prefs.isKey(PrivateKeyName)) {
            identityReady = prefs.getBytesLength(PrivateKeyName) == privateKey.size() &&
                            prefs.getBytes(PrivateKeyName, privateKey.data(), privateKey.size()) == privateKey.size() &&
                            MeshCrypto::publicKey(privateKey, publicKey, Random);
        } else {
            identityReady = Random.fill(Random.context, privateKey.data(), privateKey.size()) == 0 &&
                            MeshCrypto::publicKey(privateKey, publicKey, Random) &&
                            prefs.putBytes(PrivateKeyName, privateKey.data(), privateKey.size()) == privateKey.size();
        }
    }
    if (!identityReady) {
        MeshCrypto::wipe(privateKey);
    }
}

const char* channelName(Preset preset)
{
    constexpr const char* Names[] = {"MediumFast", "LongFast", "ShortFast", "ShortSlow", "MediumSlow", "LongMod", "LongSlow"};
    return Names[static_cast<unsigned>(preset < Preset::Count ? preset : Preset::MediumFast)];
}

uint8_t slotCount(Preset preset)
{
    return preset == Preset::LongModerate || preset == Preset::LongSlow ? 2 : 1;
}

Profile profile(Preset preset, uint8_t slot)
{
    constexpr uint8_t Sf[] = {9, 11, 7, 8, 10, 11, 12};
    const uint8_t slots = slotCount(preset);
    if (!slot || slot > slots) {
        uint32_t hash = 5381;
        for (const char* name = channelName(preset); *name; ++name) hash = hash * 33 + *name;
        slot = hash % slots + 1;
    }
    const float bandwidth = 250.0f / slots;
    return {BandStartMHz + (slot - 0.5f) * bandwidth / 1000, bandwidth,
            Sf[static_cast<unsigned>(preset < Preset::Count ? preset : Preset::MediumFast)],
            static_cast<uint8_t>(slots == 2 ? 8 : 5), SyncWord, PreambleSymbols, slot};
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
    Preferences channels;
    if (channels.begin(Namespace, true)) {
        if (channels.isKey(SecondaryKey) &&
            (channels.getBytes(SecondaryKey, &secondaryChannel, sizeof(secondaryChannel)) != sizeof(secondaryChannel) ||
             !secondaryChannel.token || !MeshChannel::validName(secondaryChannel.name) ||
             !MeshPacket::validGroupKey(secondaryChannel.key))) {
            secondaryChannel = {};
        }
        muteMask = channels.getUChar(MuteKey, 0) & 3;
    }
    loadPeers();
    inbox.begin();
    pinMode(Board::RadioIrq, INPUT);
    scheduleAnnouncement();
    startRadio();
    printStatus();
}

const Settings& settings()
{
    return config;
}

const MeshChannel::Secondary& secondary()
{
    return secondaryChannel;
}

static bool updateSecondary(const MeshChannel::Secondary& next)
{
    if (transmitting && queuedMessage.packetId && queuedMessage.channelToken) return false;
    Preferences prefs;
    if (!prefs.begin(Namespace, false)) return false;
    if (next.token) {
        if (prefs.putBytes(SecondaryKey, &next, sizeof(next)) != sizeof(next)) return false;
    } else if (prefs.isKey(SecondaryKey) && !prefs.remove(SecondaryKey)) {
        return false;
    }
    if (pendingLength && queuedMessage.packetId && queuedMessage.channelToken) {
        pendingLength = 0;
        sentHistory.set(queuedMessage.packetId, Delivery::Cancelled);
        queuedMessage = {};
        changeNotice("Private send cancelled");
    }
    secondaryChannel = next;
    ++changes;
    Serial.println(next.token ? "Mesh | Private channel saved" : "Mesh | Private channel removed");
    return true;
}

bool saveSecondary(const char* name, const MeshPacket::GroupKey& key)
{
    if (!MeshChannel::validName(name) || !MeshPacket::validGroupKey(key)) return false;
    if (secondaryChannel.token && strcmp(name, secondaryChannel.name) == 0 &&
        key.size == secondaryChannel.key.size && memcmp(key.bytes, secondaryChannel.key.bytes, key.size) == 0) {
        Serial.println("Mesh | Private channel saved");
        return true;
    }
    MeshChannel::Secondary next{};
    strlcpy(next.name, name, sizeof(next.name));
    next.key = key;
    next.token = esp_random();
    if (!next.token || next.token == secondaryChannel.token) return false;
    return updateSecondary(next);
}

bool removeSecondary()
{
    return updateSecondary({});
}

bool channelMuted(bool secondary)
{
    return muteMask & (secondary ? 2 : 1);
}

bool setChannelMuted(bool secondary, bool muted)
{
    const uint8_t bit = secondary ? 2 : 1;
    const uint8_t next = muted ? muteMask | bit : muteMask & ~bit;
    if (next == muteMask) return true;
    Preferences prefs;
    if (!prefs.begin(Namespace, false) || prefs.putUChar(MuteKey, next) != sizeof(next)) return false;
    muteMask = next;
    ++changes;
    return true;
}

bool alertsFor(const Message& message)
{
    return message.direct || !channelMuted(message.channelToken != 0);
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
                             config.externalAntenna != candidate.externalAntenna ||
                             config.frequencySlot != candidate.frequencySlot;
    const bool reschedule = config.announceMinutes != candidate.announceMinutes ||
                            config.transmit != candidate.transmit || config.enabled != candidate.enabled;
    config = candidate;
    if (!config.enabled || reconfigure) {
        stopRadio();
        startRadio();
    } else if (!config.transmit) {
        if (transmitting) {
            stopRadio();
            startRadio();
        } else {
            cancelTransmission();
        }
    } else if (!config.publicRelay && pendingLength && txKind == Transmission::Relay) {
        pendingLength = 0;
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
            recordSentMessage();
            if (txKind == Transmission::Ack) {
                ++ackSent;
                Serial.println("Mesh | ACK sent");
            } else if (txKind == Transmission::Relay) {
                ++relayed;
                Serial.println("Mesh | Public text relayed");
            } else if (txKind == Transmission::Direct) {
                directSend.sentAt = millis();
                changeNotice("Waiting for peer ACK");
                Serial.println("Mesh | Direct TX complete");
            } else {
                changeNotice("Sent");
                Serial.printf("Mesh | TX complete | %s\n", channelName(config.preset));
            }
        } else {
            sendFailed("Transmit timed out");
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
    const float snr = radio.getSNR();
    listen();
    if (result != RADIOLIB_ERR_NONE) {
        ++crcErrors;
        return;
    }
    ++rxFrames;
    MeshPacket::Header header{};
    if (!MeshPacket::readHeader(frame, length, header) || (config.ignoreMqtt && header.viaMqtt) ||
        (header.to != MeshPacket::Broadcast && header.to != localNode)) {
        return;
    }
    Signal signal;
    signal.rssi = rssi;
    signal.snrQuarter = std::isfinite(snr) ? lroundf(snr * 4) : Signal::UnknownSnr;
    signal.hops = receivedHops(header);
    signal.available = true;
    if (header.from == localNode) {
        if (sentHistory.observeRelay(header, frame, length, signal)) {
            ++changes;
            Serial.println("Mesh | Broadcast relay heard");
        }
        return;
    }
    if (pendingLength && txKind == Transmission::Relay && header.from == relayFrom && header.id == relayId &&
        header.hops < header.startHops) {
        pendingLength = 0;
    }
    const auto* directKey = header.encryptedDirect() ? keyFor(header.from) : nullptr;
    MeshPacket::Received packet{}, privatePacket{};
    const bool publicMatch = MeshPacket::decode(frame, length, header, channelName(config.preset), localNode,
                                                packet, directKey);
    const bool privateMatch = secondaryChannel.token && header.to == MeshPacket::Broadcast &&
                              MeshPacket::decode(frame, length, header, secondaryChannel.name, localNode,
                                                 privatePacket, nullptr, &secondaryChannel.key);
    // The on-air hash is eight bits. Drop a frame if both keys yield a valid packet.
    if (publicMatch && !privateMatch) {
        accept(frame, length, header, packet, signal, 0);
    } else if (privateMatch && !publicMatch && privatePacket.type == MeshPacket::Type::Text) {
        accept(frame, length, header, privatePacket, signal, secondaryChannel.token);
    }
}

void update()
{
    poll();
    const uint32_t now = millis();
    savePeers(now);
    if (suspended || !config.enabled) {
        return;
    }
    if (!listening && !transmitting && (!triedStart || now - lastStart >= RetryMs)) {
        startRadio();
        return;
    }
    if (directSend.sentAt && now - directSend.sentAt >= AckTimeoutMs) {
        sentHistory.set(directSend.id, Delivery::NoAck);
        directSend = {};
        changeNotice("Sent, no peer ACK");
    }
    stageAck(now);
    if (listening && pendingLength && reached(now, nextTx)) {
        if (radio.getIrqFlags() & (RADIOLIB_SX126X_IRQ_HEADER_VALID | RADIOLIB_SX126X_IRQ_RX_DONE)) {
            // Give an already arriving packet a chance to finish before starting CAD.
            if (++attempts < 5) {
                nextTx = now + 650;
            } else {
                pendingLength = 0;
                sendFailed("Channel busy, try later");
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
    printPeerStatus();
    const auto modem = profile(config.preset, config.frequencySlot);
    Serial.printf("Mesh | %s | EU_868 %.3f MHz | %s | TX %s | Hops %u | Min gap %u s | Node info %u min | %u dBm | Boost %s | Preview %s\n",
                  status(), modem.frequencyMHz, channelName(config.preset), config.transmit ? "on" : "off",
                  config.hops, config.minSendSeconds, config.announceMinutes, config.power,
                  config.boosted ? "on" : "off", config.lockPreview ? "on" : "off");
    Serial.printf("Mesh | Frames %lu | RX errors %lu | Inbox %u | Sent %lu | Radio code %d\n",
                  static_cast<unsigned long>(rxFrames), static_cast<unsigned long>(crcErrors), inbox.size(),
                  static_cast<unsigned long>(sent), error);
    Serial.printf("Mesh profile | BW %.0f kHz | SF %u | CR 4/%u | Sync 0x%02x | Preamble %u | Antenna %s | MQTT %s\n",
                  modem.bandwidthKHz, modem.spreadingFactor, modem.codingRate, modem.syncWord,
                  modem.preambleSymbols, config.externalAntenna ? "external" : "internal",
                  config.ignoreMqtt ? "ignored" : "allowed");
    Serial.printf("Mesh PKI | Identity %s | Known peers %u\n", identityReady ? "ready" : "unavailable", peerCount());
    Serial.printf("Mesh | Private channel | %s\n", secondaryChannel.token ? "Configured" : "Off");
    Serial.printf("Mesh mute | Public: %s | Private: %s\n", channelMuted(false) ? "On" : "Off",
                  channelMuted(true) ? "On" : "Off");
    Serial.printf("Mesh delivery | Slot %u (%s) | ACK %s | Sent %lu | Skipped %lu | Public relay %s | Relayed %lu\n",
                  modem.slot, config.frequencySlot ? "fixed" : "auto", config.transmit ? "enabled" : "TX off",
                  static_cast<unsigned long>(ackSent), static_cast<unsigned long>(ackSkipped),
                  config.publicRelay ? "on" : "off", static_cast<unsigned long>(relayed));
}

void printPeerStatus()
{
    Serial.printf("Mesh peers | Count %u | Store %s | Pending %s | Legacy %s\n", peerCount(),
                  peerStoreError ? "error" : peerFile ? "LittleFS" : peerMigration ? "NVS" : "empty",
                  peersDirty ? "yes" : "no", peerMigration ? "yes" : "no");
}

unsigned messageCount()
{
    return inbox.size();
}

unsigned unreadCount()
{
    return inbox.unreadCount();
}

uint32_t alertCount()
{
    return pendingAlerts;
}

void markRead(unsigned offset)
{
    inbox.markRead(offset);
}

void flushInbox(bool force)
{
    inbox.flush(force);
}

void flushPeers()
{
    savePeers(millis(), true);
}

uint32_t revision()
{
    return changes;
}

const Message* message(unsigned offset)
{
    return inbox.message(offset);
}

unsigned sentMessageCount()
{
    return sentHistory.size();
}

const Message* sentMessage(unsigned offset)
{
    return sentHistory.at(offset);
}

unsigned reactionGlyphs(const Message& message, uint32_t* glyphs, unsigned capacity)
{
    return reactions.glyphs(message, glyphs, capacity);
}

bool canReact(const Message& message)
{
    return message.packetId && !message.reaction && message.from != localNode && message.preset == config.preset &&
           (message.slot ? message.slot == profile(config.preset, config.frequencySlot).slot :
                           slotCount(config.preset) == 1) &&
           (!message.direct || message.encrypted) &&
           (!message.channelToken || message.channelToken == secondaryChannel.token);
}

void senderName(uint32_t from, char* text, size_t length)
{
    for (const auto& sender : senders) {
        if (sender.id == from && sender.name[0]) {
            strlcpy(text, sender.name, length);
            return;
        }
    }
    if (const auto* peer = findPeer(from)) {
        if (peer->name[0]) {
            strlcpy(text, peer->name, length);
            return;
        }
    }
    snprintf(text, length, "!%08lx", static_cast<unsigned long>(from));
}

unsigned peerCount()
{
    unsigned count = 0;
    for (const auto& peer : peers.items) {
        count += peer.node != 0;
    }
    return count;
}

uint32_t peerNode(unsigned index)
{
    for (const auto& peer : peers.items) {
        if (peer.node && index-- == 0) {
            return peer.node;
        }
    }
    return 0;
}

bool peerPublicKey(uint32_t node, MeshCrypto::Key& key)
{
    const Peer* peer = findPeer(node);
    if (!peer) {
        return false;
    }
    key = peer->publicKey;
    return true;
}

static const char* queueTextPacket(const char* text, uint32_t reactionTo, uint32_t channelToken)
{
    if (channelToken && channelToken != secondaryChannel.token) return "Private channel unavailable";
    if (const char* reason = cannotQueue()) {
        return reason;
    }
    const uint32_t id = esp_random();
    if (!id) return "Retry sending";
    const char* name = channelToken ? secondaryChannel.name : channelName(config.preset);
    const auto* key = channelToken ? &secondaryChannel.key : nullptr;
    const auto* reason = queue(MeshPacket::encodeText(pending, name, localNode, id, config.hops, text, reactionTo, key));
    if (!reason) stageMessage(id, MeshPacket::Broadcast, text, reactionTo, channelToken);
    return reason;
}

const char* queueText(const char* text, uint32_t channelToken)
{
    return queueTextPacket(text, 0, channelToken);
}

const char* queueNodeInfo()
{
    return queueNodeInfoTo(MeshPacket::Broadcast, 0, config.hops);
}

static const char* queueDirectPacket(uint32_t to, const MeshCrypto::Key& expectedKey, const char* text,
                                     uint32_t reactionTo)
{
    if (const char* reason = cannotQueue()) {
        return reason;
    }
    if (!identityReady) {
        return "Device key unavailable";
    }
    const Peer* peer = findPeer(to);
    if (!peer || peer->publicKey != expectedKey) {
        return "Choose the peer again";
    }
    const auto* shared = keyFor(to);
    if (!shared) {
        return "Peer key unavailable";
    }
    uint32_t packetRandom[2];
    if (Random.fill(Random.context, reinterpret_cast<uint8_t*>(packetRandom), sizeof(packetRandom)) != 0) {
        return "Random generator unavailable";
    }
    if (!packetRandom[0]) {
        return "Retry sending";
    }
    const auto* reason = queue(MeshPacket::encodeDirect(pending, localNode, to, packetRandom[0], config.hops, text,
                                                       *shared, packetRandom[1], reactionTo), Transmission::Direct);
    if (!reason) {
        directSend = {to, packetRandom[0], 0};
        stageMessage(packetRandom[0], to, text, reactionTo);
    }
    return reason;
}

const char* queueDirect(uint32_t to, const MeshCrypto::Key& expectedKey, const char* text)
{
    return queueDirectPacket(to, expectedKey, text, 0);
}

const char* queueReaction(const Message& message, const char* text)
{
    if (!canReact(message)) return "Reaction unavailable for message";
    if (message.direct) {
        MeshCrypto::Key key;
        if (!peerPublicKey(message.peer, key)) return "Peer key unavailable";
        return queueDirectPacket(message.peer, key, text, message.packetId);
    }
    return queueTextPacket(text, message.packetId, message.channelToken);
}

const char* sendStatus()
{
    return notice;
}
}
