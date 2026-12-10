#include "wifi_menu.h"

#include <GxEPD2.h>
#include <Preferences.h>
#include <algorithm>
#include <ctype.h>
#include <esp_wifi.h>

#include "ui_layout.h"

namespace {
constexpr int Left = 12;
constexpr char ProfileNamespace[] = "tdeck-wifi";
constexpr char LegacyProfileKey[] = "profile-v1";
constexpr char ProfilesKey[] = "profiles-v2";
constexpr Ui::Rect Previous{12, 271, 46, 32};
constexpr Ui::Rect Next{64, 271, 46, 32};
constexpr Ui::Rect Scan{116, 271, 46, 32};
constexpr Ui::Rect ForgetFromList{168, 271, 60, 32};
constexpr Ui::Rect JoinSaved{136, 41, 92, 20};
constexpr Ui::Rect EditSaved{68, 41, 64, 20};
constexpr Ui::Rect Case{12, 206, 45, 28};
constexpr Ui::Rect Symbols{61, 206, 45, 28};
constexpr Ui::Rect Space{110, 206, 68, 28};
constexpr Ui::Rect Zero{182, 206, 46, 28};
constexpr Ui::Rect Back{12, 265, 100, 34};
constexpr Ui::Rect PasswordBack{12, 265, 60, 34};
constexpr Ui::Rect RevealPassword{80, 265, 80, 34};
constexpr Ui::Rect Join{168, 265, 60, 34};
constexpr uint32_t LastCharacterMs = 1500;
constexpr uint32_t FirstRetryMs = 5000;
constexpr uint32_t MaxRetryMs = 300000;
constexpr uint32_t ConnectTimeoutMs = 20000;
constexpr Ui::Rect Rescan{12, 163, 104, 32};
constexpr Ui::Rect Disconnect{124, 163, 104, 32};
constexpr Ui::Rect Forget{12, 205, 216, 32};

Ui::Rect networkRow(int row)
{
    return {Left, 63 + row * 31, 216, 28};
}

Ui::Rect passwordCell(int row, int column)
{
    return {Left + column * 22, 111 + row * 29, 19, 26};
}

Keypad::Key passwordKey(int row, int column)
{
    return Keypad::decode((row + 1) * Board::KeypadColumns - column);
}

bool validPassword(const char* password, size_t length)
{
    if (length == 64) {
        return std::all_of(password, password + length, [](unsigned char ch) {
            return isxdigit(ch) != 0;
        });
    }
    return length >= 8 && length < 64;
}

void line(Adafruit_GFX& display, int y, const String& text)
{
    display.setCursor(Left, y);
    display.print(text);
}

String displayName(const char* ssid, unsigned int maxLength)
{
    String name(ssid);
    for (unsigned int i = 0; i < name.length(); ++i) {
        const auto ch = static_cast<unsigned char>(name[i]);
        if (ch < 32 || ch > 126) {
            name.setCharAt(i, '?');
        }
    }
    if (name.length() > maxLength) {
        return name.substring(0, maxLength - 3) + "...";
    }
    return name;
}

const char* authLabel(wifi_auth_mode_t auth)
{
    switch (auth) {
    case WIFI_AUTH_OPEN: return "Open";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK:
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA3_PSK:
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA3";
    default: return "Unsupported";
    }
}

bool personalNetwork(wifi_auth_mode_t auth)
{
    return auth == WIFI_AUTH_WPA_PSK || auth == WIFI_AUTH_WPA2_PSK ||
           auth == WIFI_AUTH_WPA_WPA2_PSK || auth == WIFI_AUTH_WPA3_PSK ||
           auth == WIFI_AUTH_WPA2_WPA3_PSK;
}
}

void WifiMenu::loadProfiles()
{
    profiles_ = {};
    Preferences storage;
    if (!storage.begin(ProfileNamespace)) return;
    const auto valid = [](const SavedProfile& profile) {
        return profile.ssid[0] && profile.ssid[sizeof(profile.ssid) - 1] == '\0' &&
               profile.password[sizeof(profile.password) - 1] == '\0' &&
               (!profile.password[0] || validPassword(profile.password, strlen(profile.password)));
    };
    if (storage.isKey(ProfilesKey)) {
        SavedProfiles saved{};
        if (storage.getBytes(ProfilesKey, &saved, sizeof(saved)) != sizeof(saved) ||
            saved.count > MaxProfiles) return;
        for (unsigned i = 0; i < saved.count; ++i) {
            if (valid(saved.entries[i]) && savedIndex(saved.entries[i].ssid) < 0) {
                profiles_.entries[profiles_.count++] = saved.entries[i];
            }
        }
    } else {
        SavedProfile legacy{};
        if (storage.isKey(LegacyProfileKey) &&
            storage.getBytes(LegacyProfileKey, &legacy, sizeof(legacy)) == sizeof(legacy) && valid(legacy)) {
            profiles_.entries[profiles_.count++] = legacy;
            storage.end();
            storeProfiles(profiles_);
        }
    }
}

bool WifiMenu::storeProfiles(const SavedProfiles& profiles)
{
    Preferences storage;
    if (!storage.begin(ProfileNamespace) ||
        storage.putBytes(ProfilesKey, &profiles, sizeof(profiles)) != sizeof(profiles)) return false;
    profiles_ = profiles;
    if (storage.isKey(LegacyProfileKey)) storage.remove(LegacyProfileKey);
    return true;
}

int WifiMenu::savedIndex(const char* ssid) const
{
    for (unsigned i = 0; i < profiles_.count; ++i) {
        if (strcmp(ssid, profiles_.entries[i].ssid) == 0) return i;
    }
    return -1;
}

bool WifiMenu::rememberProfile(const char* ssid, const char* password)
{
    const int index = savedIndex(ssid);
    if (index == 0 && strcmp(password, profiles_.entries[0].password) == 0) return true;
    SavedProfiles next = profiles_;
    const unsigned last = index >= 0 ? static_cast<unsigned>(index) : std::min<unsigned>(next.count, MaxProfiles - 1);
    std::move_backward(next.entries, next.entries + last, next.entries + last + 1);
    next.entries[0] = {};
    strlcpy(next.entries[0].ssid, ssid, sizeof(next.entries[0].ssid));
    strlcpy(next.entries[0].password, password, sizeof(next.entries[0].password));
    if (index < 0 && next.count < MaxProfiles) ++next.count;
    return storeProfiles(next);
}

bool WifiMenu::matchesProfile(const Network& network, const SavedProfile& profile) const
{
    return strcmp(network.ssid, profile.ssid) == 0 &&
           (profile.password[0] ? personalNetwork(network.auth) : network.auth == WIFI_AUTH_OPEN);
}

bool WifiMenu::hasSavedSelection() const
{
    return !networks_.empty() && savedIndex(networks_[selected_].ssid) >= 0;
}

void WifiMenu::begin()
{
    loadProfiles();
    resetReconnect();
    if (!startSavedConnection(Connection::Saved)) {
        startScan(profiles_.count ? "Looking for saved Wi-Fi." : "");
        reconnectScan_ = autoReconnect_ && profiles_.count;
    }
}

bool WifiMenu::setEnabled(bool enabled)
{
    if (enabled == (page_ != Page::Off)) return true;
    if (enabled) {
        openNetworks("");
        begin();
    } else {
        if (!WiFi.mode(WIFI_OFF)) return false;
        resetReconnect();
        reconnectScan_ = false;
        WiFi.scanDelete();
        clearPassword();
        networks_.clear();
        activeSsid_ = "";
        ip_ = IPAddress();
        notice_ = "";
        page_ = Page::Off;
        redraw_ = true;
    }
    return true;
}

void WifiMenu::setAutoReconnect(bool enabled)
{
    if (enabled == autoReconnect_) return;
    autoReconnect_ = enabled;
    resetReconnect();
    if (enabled && page_ == Page::Networks) {
        scheduleReconnect();
    } else if (!enabled && page_ == Page::Connecting && connection_ == Connection::Retry) {
        stopConnection("Auto reconnect off.");
    } else if (!enabled && page_ == Page::Scanning) {
        reconnectScan_ = false;
    }
}

bool WifiMenu::suspendForSleep()
{
    return page_ == Page::Off || WiFi.mode(WIFI_OFF);
}

void WifiMenu::resumeAfterSleep()
{
    switch (page_) {
    case Page::Connected:
        openNetworks("");
        begin();
        break;
    case Page::Connecting:
        if (connection_ == Connection::Retry) {
            openNetworks("Connection lost.");
            scheduleReconnect();
        } else if (connection_ == Connection::Saved) {
            openNetworks("");
            begin();
        } else {
            page_ = Page::Password;
            connect();
        }
        break;
    case Page::Scanning: {
        const bool retry = reconnectScan_;
        WiFi.scanDelete();
        openNetworks("");
        startScan();
        reconnectScan_ = retry;
        break;
    }
    case Page::Networks:
    case Page::Password:
    case Page::Off:
        break;
    }
}

void WifiMenu::startScan(const char* notice)
{
    if (page_ == Page::Off || page_ == Page::Scanning || page_ == Page::Connecting) {
        return;
    }
    if (page_ == Page::Connected) {
        resetReconnect();
        WiFi.disconnect(true, true);
    }
    reconnectScan_ = false;
    clearPassword();
    networks_.clear();
    selected_ = firstVisible_ = 0;
    notice_ = notice;
    page_ = Page::Scanning;
    started_ = millis();
    scanResult_ = WiFi.mode(WIFI_STA) ? WiFi.scanNetworks(true, false, true, 300) : WIFI_SCAN_FAILED;
    redraw_ = true;
}

void WifiMenu::finishScan(int16_t count)
{
    for (int i = 0; i < count; ++i) {
        const auto* ap = static_cast<const wifi_ap_record_t*>(WiFi.getScanInfoByIndex(i));
        if (!ap || ap->ssid[0] == 0) {
            continue;
        }
        Network network{};
        memcpy(network.ssid, ap->ssid, sizeof(network.ssid) - 1);
        memcpy(network.bssid, ap->bssid, sizeof(network.bssid));
        network.channel = ap->primary;
        network.rssi = ap->rssi;
        network.auth = ap->authmode;
        const auto existing = std::find_if(networks_.begin(), networks_.end(), [&](const Network& item) {
            return item.auth == network.auth && strcmp(item.ssid, network.ssid) == 0;
        });
        if (existing == networks_.end()) {
            networks_.push_back(network);
        } else if (network.rssi > existing->rssi) {
            *existing = network;
        }
    }
    WiFi.scanDelete();
    std::sort(networks_.begin(), networks_.end(), [](const Network& a, const Network& b) {
        return a.rssi > b.rssi;
    });
    // Scanning does not need the radio between the scan and an explicit join.
    WiFi.mode(WIFI_OFF);
    if (count < 0) {
        openNetworks("Scan failed. Try again.");
        Serial.println("Wi-Fi scan failed");
    } else {
        openNetworks(networks_.empty() ? "No networks found." : notice_);
        Serial.printf("Wi-Fi scan: %d APs, %u networks\n", count,
                      static_cast<unsigned int>(networks_.size()));
    }
    if (reconnectScan_) {
        reconnectScan_ = false;
        if (autoReconnect_ && !connectScannedProfile()) scheduleReconnect();
    }
}

void WifiMenu::update()
{
    const uint32_t now = millis();
    if (page_ == Page::Password && lastCharacterVisible_ &&
        now - lastCharacterAt_ >= LastCharacterMs) {
        lastCharacterVisible_ = false;
        redraw_ = true;
    }
    if (page_ == Page::Scanning) {
        if (scanResult_ == WIFI_SCAN_RUNNING) {
            scanResult_ = WiFi.scanComplete();
        }
        if (scanResult_ != WIFI_SCAN_RUNNING || now - started_ >= 15000) {
            finishScan(scanResult_);
        }
        return;
    }
    if (page_ == Page::Networks && retryWait_ && now - retrySince_ >= retryWait_) {
        retryWait_ = 0;
        startScan("Looking for saved Wi-Fi.");
        reconnectScan_ = true;
        return;
    }
    if (page_ != Page::Connecting && page_ != Page::Connected) {
        return;
    }

    const IPAddress address = WiFi.localIP();
    const auto status = WiFi.status();
    const bool ready = status == WL_CONNECTED && address != IPAddress();
    if (page_ == Page::Connecting && ready) {
        if (connection_ == Connection::Manual) {
            const bool saved = rememberProfile(activeSsid_.c_str(), password_);
            notice_ = saved ? "Network saved." : "Could not save network.";
            Serial.println(saved ? "Wi-Fi profile saved." : "Wi-Fi profile save failed.");
        } else {
            const int index = savedIndex(activeSsid_.c_str());
            if (index >= 0) rememberProfile(activeSsid_.c_str(), profiles_.entries[index].password);
        }
        clearPassword();
        resetReconnect();
        ip_ = address;
        page_ = Page::Connected;
        redraw_ = true;
        printStatus();
    } else if (page_ == Page::Connecting && (now - started_ >= ConnectTimeoutMs ||
               (connection_ != Connection::Manual && now - started_ >= 3000 && status == WL_NO_SSID_AVAIL))) {
        Serial.println("Wi-Fi connection did not complete.");
        stopConnection(connection_ != Connection::Manual ? "Saved Wi-Fi unavailable." :
                       passwordLength_ ? "Check password and signal." : "Connection timed out.");
        if (connection_ != Connection::Manual) {
            if (networks_.empty() && connection_ == Connection::Saved) {
                startScan("Saved Wi-Fi unavailable.");
                reconnectScan_ = autoReconnect_ && profiles_.count;
            } else {
                scheduleReconnect();
            }
        }
    } else if (page_ == Page::Connected && !ready) {
        stopConnection("Connection lost.");
        scheduleReconnect();
        Serial.println("Wi-Fi connection lost.");
    } else if (page_ == Page::Connected && ip_ != address) {
        ip_ = address;
        redraw_ = true;
    }
}

void WifiMenu::printStatus() const
{
    if (page_ == Page::Off) {
        Serial.printf("Wi-Fi: disabled | Radio: %s\n", WiFi.getMode() == WIFI_OFF ? "off" : "active");
    } else if (page_ == Page::Connected) {
        Serial.printf("Wi-Fi connected (%s). IP: %s\n",
                      connection_ == Connection::Manual ? "manual" : "saved profile", ip_.toString().c_str());
    } else {
        Serial.println("Wi-Fi: no assigned IP.");
    }
    if (retryWait_) {
        Serial.printf("Wi-Fi reconnect | Scheduled | Radio: %s\n", WiFi.getMode() == WIFI_OFF ? "off" : "active");
    }
}

void WifiMenu::resetReconnect()
{
    retryWait_ = 0;
    nextRetryWait_ = FirstRetryMs;
    nextProfile_ = 0;
    redraw_ = true;
}

void WifiMenu::scheduleReconnect()
{
    if (!autoReconnect_ || !profiles_.count || page_ == Page::Off) return;
    retrySince_ = millis();
    retryWait_ = nextRetryWait_;
    nextRetryWait_ = std::min(retryWait_ * 2, MaxRetryMs);
    Serial.printf("Wi-Fi reconnect | Retry in %lu s\n", static_cast<unsigned long>(retryWait_ / 1000));
    redraw_ = true;
}

void WifiMenu::openNetworks(const char* notice)
{
    notice_ = notice;
    page_ = Page::Networks;
    redraw_ = true;
}

void WifiMenu::clearPassword()
{
    hidePassword();
    memset(password_, 0, sizeof(password_));
    passwordLength_ = 0;
    input_ = Input::Lower;
}

void WifiMenu::hidePassword()
{
    redraw_ |= passwordVisible_ || lastCharacterVisible_;
    passwordVisible_ = false;
    lastCharacterVisible_ = false;
}

void WifiMenu::selectNetwork(bool editPassword)
{
    const Network& network = networks_[selected_];
    const int index = savedIndex(network.ssid);
    if (!editPassword && index >= 0 && matchesProfile(network, profiles_.entries[index])) {
        resetReconnect();
        if (!startConnection(network.ssid, profiles_.entries[index].password, Connection::Saved,
                             network.channel, network.bssid)) {
            openNetworks("Saved Wi-Fi unavailable.");
            scheduleReconnect();
        }
        return;
    }
    if (network.auth == WIFI_AUTH_OPEN) {
        clearPassword();
        connect();
    } else if (personalNetwork(network.auth)) {
        clearPassword();
        notice_ = "";
        page_ = Page::Password;
        redraw_ = true;
    } else {
        notice_ = "This security mode is unsupported.";
        redraw_ = true;
    }
}

void WifiMenu::connect()
{
    hidePassword();
    const Network& network = networks_[selected_];
    if (!startConnection(network.ssid, password_, Connection::Manual, network.channel, network.bssid)) {
        notice_ = "Could not start connection.";
        redraw_ = true;
    }
}

bool WifiMenu::startConnection(const char* ssid, const char* password, Connection connection,
                               int32_t channel, const uint8_t* bssid)
{
    const bool open = password[0] == '\0';
    WiFi.setMinSecurity(open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK);
    if (WiFi.begin(ssid, open ? nullptr : password, channel, bssid) == WL_CONNECT_FAILED) {
        WiFi.mode(WIFI_OFF);
        return false;
    }
    activeSsid_ = ssid;
    connection_ = connection;
    started_ = millis();
    notice_ = "";
    page_ = Page::Connecting;
    redraw_ = true;
    return true;
}

bool WifiMenu::startSavedConnection(Connection connection)
{
    if (!profiles_.count) return false;
    const auto& profile = profiles_.entries[0];
    Serial.println("Wi-Fi: trying saved profile.");
    // Leave the channel and BSSID unspecified so the saved SSID can roam.
    return startConnection(profile.ssid, profile.password, connection);
}

bool WifiMenu::connectScannedProfile()
{
    bool visible = false;
    for (unsigned i = 0; i < profiles_.count; ++i) {
        const unsigned index = (nextProfile_ + i) % profiles_.count;
        const auto& profile = profiles_.entries[index];
        const auto network = std::find_if(networks_.begin(), networks_.end(), [&](const Network& item) {
            return matchesProfile(item, profile);
        });
        if (network == networks_.end()) continue;
        visible = true;
        if (startConnection(profile.ssid, profile.password, Connection::Retry, network->channel, network->bssid)) {
            nextProfile_ = (index + 1) % profiles_.count;
            Serial.println("Wi-Fi: retrying a visible saved profile.");
            return true;
        }
    }
    if (!visible && profiles_.count) {
        // A saved AP may stop advertising its name after it was first joined.
        const auto& profile = profiles_.entries[nextProfile_];
        nextProfile_ = (nextProfile_ + 1) % profiles_.count;
        return startConnection(profile.ssid, profile.password, Connection::Retry);
    }
    return false;
}

void WifiMenu::stopConnection(const char* notice)
{
    WiFi.mode(WIFI_OFF);
    ip_ = IPAddress();
    if (connection_ != Connection::Manual || passwordLength_ == 0) {
        openNetworks(notice);
    } else {
        notice_ = notice;
        page_ = Page::Password;
        redraw_ = true;
    }
}

void WifiMenu::forgetProfile()
{
    const char* ssid = page_ == Page::Connected ? activeSsid_.c_str() :
                       networks_.empty() ? "" : networks_[selected_].ssid;
    const int index = savedIndex(ssid);
    if (index < 0) return;
    SavedProfiles next = profiles_;
    std::move(next.entries + index + 1, next.entries + next.count, next.entries + index);
    next.entries[--next.count] = {};
    if (storeProfiles(next)) {
        notice_ = "Saved network cleared.";
        resetReconnect();
        if (page_ == Page::Networks) scheduleReconnect();
    } else {
        notice_ = "Could not clear saved network.";
    }
    redraw_ = true;
}

char WifiMenu::passwordCharacter(Keypad::Key key, bool shifted) const
{
    if (input_ == Input::Symbols || input_ == Input::Extra) {
        return input_ == Input::Symbols ? key.symbol : key.extra;
    }
    if (shifted) {
        return key.symbol;
    }
    return input_ == Input::Upper ? static_cast<char>(toupper(static_cast<unsigned char>(key.normal))) :
                                    key.normal;
}

void WifiMenu::handlePasswordKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    switch (ch) {
    case Keypad::Enter:
        hidePassword();
        if (validPassword(password_, passwordLength_)) {
            connect();
        } else {
            notice_ = "Use 8-63 chars or 64 hex digits.";
        }
        break;
    case Keypad::Delete:
        if (shifted || passwordLength_ == 0) {
            clearPassword();
            openNetworks("");
        } else {
            password_[--passwordLength_] = '\0';
            lastCharacterVisible_ = false;
            notice_ = "";
        }
        break;
    case Keypad::Alt:
        switch (input_) {
        case Input::Lower: input_ = Input::Upper; break;
        case Input::Upper: input_ = Input::Lower; break;
        case Input::Symbols: input_ = Input::Extra; break;
        case Input::Extra: input_ = Input::Symbols; break;
        }
        break;
    case Keypad::Sym:
        input_ = (input_ == Input::Symbols || input_ == Input::Extra) ? Input::Lower : Input::Symbols;
        break;
    default: {
        const char typed = passwordCharacter(key, shifted);
        if (typed < ' ' || typed > '~') {
            return;
        }
        if (passwordLength_ == sizeof(password_) - 1) {
            notice_ = "Password is at the limit.";
        } else {
            password_[passwordLength_++] = typed;
            password_[passwordLength_] = '\0';
            lastCharacterVisible_ = !passwordVisible_;
            lastCharacterAt_ = millis();
            notice_ = "";
        }
        break;
    }
    }
    redraw_ = true;
}

void WifiMenu::handleKey(Keypad::Key key, bool shifted)
{
    switch (page_) {
    case Page::Password:
        handlePasswordKey(key, shifted);
        return;
    case Page::Connecting:
        if (key.normal == Keypad::Delete) {
            resetReconnect();
            stopConnection("");
        }
        return;
    case Page::Connected:
        if (key.normal == Keypad::Delete) {
            resetReconnect();
            stopConnection("Disconnected.");
            if (networks_.empty()) {
                startScan("Disconnected.");
            }
        } else if (key.normal == 'r') {
            startScan();
        } else if (key.normal == 'f') {
            forgetProfile();
        }
        return;
    case Page::Scanning:
    case Page::Off:
        return;
    case Page::Networks:
        break;
    }

    if (key.normal == 'r') {
        startScan();
        return;
    }
    if (key.normal == 'f') {
        forgetProfile();
        return;
    }
    if (key.normal == 'j' && profiles_.count) {
        resetReconnect();
        if (!startSavedConnection(Connection::Saved)) {
            openNetworks("Saved Wi-Fi unavailable.");
            scheduleReconnect();
        }
        return;
    }
    if (networks_.empty()) {
        return;
    }
    if (key.normal == 'e' && hasSavedSelection() && personalNetwork(networks_[selected_].auth)) {
        selectNetwork(true);
        return;
    }

    if (key.normal == 'q' || key.normal == 'p') {
        const int count = static_cast<int>(networks_.size());
        const int next = key.normal == 'q' ? std::max(0, firstVisible_ - RowsPerPage) :
                         firstVisible_ + RowsPerPage < count ? firstVisible_ + RowsPerPage : firstVisible_;
        if (next != firstVisible_) {
            selected_ = firstVisible_ = next;
            redraw_ = true;
        }
        return;
    }
    if (key.normal == Keypad::Enter) {
        selectNetwork();
        return;
    }
    const int next = selected_ + (key.normal == 'w' ? -1 : key.normal == 's' ? 1 : 0);
    if (next != selected_ && next >= 0 && next < static_cast<int>(networks_.size())) {
        selected_ = next;
        firstVisible_ = std::max(selected_ - RowsPerPage + 1, std::min(firstVisible_, selected_));
        notice_ = "";
        redraw_ = true;
    }
}

bool WifiMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

void WifiMenu::handleTap(int x, int y)
{
    switch (page_) {
    case Page::Scanning:
    case Page::Off:
        return;
    case Page::Networks: {
        const int count = static_cast<int>(networks_.size());
        for (int row = 0; row < RowsPerPage && firstVisible_ + row < count; ++row) {
            if (networkRow(row).contains(x, y)) {
                selected_ = firstVisible_ + row;
                selectNetwork();
                return;
            }
        }
        if (Scan.contains(x, y)) {
            startScan();
        } else if (profiles_.count && JoinSaved.contains(x, y)) {
            handleKey({'j', 0, 0}, false);
        } else if (EditSaved.contains(x, y)) {
            handleKey({'e', 0, 0}, false);
        } else if (ForgetFromList.contains(x, y)) {
            forgetProfile();
        } else if (Previous.contains(x, y) || Next.contains(x, y)) {
            handleKey({Previous.contains(x, y) ? 'q' : 'p', 0, 0}, false);
        }
        return;
    }
    case Page::Password:
        if (PasswordBack.contains(x, y)) {
            handlePasswordKey({Keypad::Delete, 0, 0}, true);
        } else if (Join.contains(x, y)) {
            handlePasswordKey({Keypad::Enter, 0, 0}, false);
        } else if (RevealPassword.contains(x, y)) {
            passwordVisible_ = !passwordVisible_;
            lastCharacterVisible_ = false;
            redraw_ = true;
        } else if (Case.contains(x, y)) {
            handlePasswordKey({Keypad::Alt, 0, 0}, false);
        } else if (Symbols.contains(x, y)) {
            handlePasswordKey({Keypad::Sym, 0, 0}, false);
        } else if (Space.contains(x, y)) {
            handlePasswordKey({' ', ' ', ' '}, false);
        } else if (Zero.contains(x, y)) {
            handlePasswordKey({'0', '0', '0'}, false);
        } else {
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < Board::KeypadColumns; ++column) {
                    const Keypad::Key key = passwordKey(row, column);
                    if (key.normal != Keypad::Alt && key.normal != Keypad::Enter &&
                        passwordCell(row, column).contains(x, y)) {
                        handlePasswordKey(key, false);
                        return;
                    }
                }
            }
        }
        return;
    case Page::Connecting:
        if (Back.contains(x, y)) {
            handleKey({Keypad::Delete, 0, 0}, false);
        }
        return;
    case Page::Connected:
        if (Rescan.contains(x, y)) {
            startScan();
        } else if (Disconnect.contains(x, y)) {
            handleKey({Keypad::Delete, 0, 0}, false);
        } else if (Forget.contains(x, y)) {
            forgetProfile();
        }
        return;
    }
}

void WifiMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    const int noticeY = page_ == Page::Networks ? 251 : 246;
    line(display, noticeY, notice_);

    const bool haveSelection = !networks_.empty();
    switch (page_) {
    case Page::Off:
        line(display, 54, "Wi-Fi is off.");
        line(display, 71, "Turn it on in Settings.");
        return;
    case Page::Scanning:
        line(display, 54, "Scanning 2.4 GHz...");
        break;
    case Page::Networks: {
        const bool savedSelection = hasSavedSelection();
        const bool edit = savedSelection && personalNetwork(networks_[selected_].auth);
        line(display, 46, edit ? String(networks_.size()) + " APs" : String(networks_.size()) + " networks");
        if (haveSelection && !edit) {
            display.setCursor(profiles_.count ? 94 : 168, 46);
            display.print(String(selected_ + 1) + "/" + String(networks_.size()));
        } else if (retryWait_) {
            line(display, 76, "Waiting for saved Wi-Fi.");
        }
        if (profiles_.count) Ui::button(display, JoinSaved, "J Join last");
        if (edit) Ui::button(display, EditSaved, "E Edit PW");
        for (int i = firstVisible_; i < static_cast<int>(networks_.size()) &&
                                  i < firstVisible_ + RowsPerPage; ++i) {
            const Network& network = networks_[i];
            const Ui::Rect row = networkRow(i - firstVisible_);
            if (i == selected_) {
                display.fillRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
                display.setTextColor(GxEPD_WHITE);
            } else {
                display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
            }
            display.setCursor(Left + 5, row.y + 4);
            display.print(displayName(network.ssid, 33));
            display.setCursor(Left + 5, row.y + 16);
            display.printf("%s   %d dBm", authLabel(network.auth), static_cast<int>(network.rssi));
            const int index = savedIndex(network.ssid);
            if (index >= 0 && matchesProfile(network, profiles_.entries[index])) {
                display.setCursor(187, row.y + 16);
                display.print("Saved");
            }
            display.setTextColor(GxEPD_BLACK);
        }
        if (firstVisible_ > 0) {
            Ui::button(display, Previous, "Q Prev");
        }
        if (firstVisible_ + RowsPerPage < static_cast<int>(networks_.size())) {
            Ui::button(display, Next, "P Next");
        }
        Ui::button(display, Scan, "Scan");
        if (savedSelection) Ui::button(display, ForgetFromList, "Forget");
        line(display, 309, "W/S Move  Enter Select  H Home");
        break;
    }
    case Page::Password: {
        const Network& network = networks_[selected_];
        line(display, 52, displayName(network.ssid, 36));
        display.drawRect(Left, 67, display.width() - 2 * Left, 22, GxEPD_BLACK);
        if (passwordLength_ == 0) {
            line(display, 74, " Wi-Fi password");
        } else {
            constexpr size_t CharactersPerRow = 32;
            for (size_t i = 0; i < passwordLength_; ++i) {
                if (i % CharactersPerRow == 0) {
                    display.setCursor(Left + 6, 70 + 9 * (i / CharactersPerRow));
                }
                const bool reveal = passwordVisible_ ||
                                    (lastCharacterVisible_ && i + 1 == passwordLength_);
                display.write(reveal ? password_[i] : '*');
            }
        }
        const char* mode = "";
        switch (input_) {
        case Input::Lower: mode = "abc"; break;
        case Input::Upper: mode = "ABC"; break;
        case Input::Symbols: mode = "123 / symbols"; break;
        case Input::Extra: mode = "More symbols"; break;
        }
        line(display, 96, String(mode) + "  |  " + String(passwordLength_) + " chars");
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < Board::KeypadColumns; ++column) {
                const Keypad::Key key = passwordKey(row, column);
                const char label[] = {passwordCharacter(key, false), '\0'};
                const char* text = label;
                switch (key.normal) {
                case Keypad::Delete: text = "<"; break;
                case Keypad::Alt:
                case Keypad::Enter: continue;  // Full-size buttons below the grid.
                }
                Ui::button(display, passwordCell(row, column), text);
            }
        }
        Ui::button(display, Case, input_ == Input::Symbols || input_ == Input::Extra ? "More" : "Case");
        Ui::button(display, Symbols, "Sym");
        Ui::button(display, Space, "Space");
        Ui::button(display, Zero, "0");
        Ui::button(display, PasswordBack, "Back");
        Ui::button(display, RevealPassword, passwordVisible_ ? "Hide" : "Show");
        Ui::button(display, Join, "Join");
        line(display, 309, "Alt Case/More  Sym Symbols");
        break;
    }
    case Page::Connecting:
        line(display, 55, displayName(activeSsid_.c_str(), 36));
        line(display, 86, connection_ != Connection::Manual ? "Connecting to saved network..." :
                                                               "Connecting and waiting for IP...");
        Ui::button(display, Back, "Cancel");
        break;
    case Page::Connected:
        line(display, 54, "Connected to");
        line(display, 71, displayName(activeSsid_.c_str(), 36));
        line(display, 105, "IP address");
        display.setTextSize(2);
        line(display, 124, ip_.toString());
        display.setTextSize(1);
        Ui::button(display, Rescan, "Scan");
        Ui::button(display, Disconnect, "Disconnect");
        Ui::button(display, Forget, "Forget saved network");
        line(display, 309, "R Scan  Del Disconnect  F Forget");
        break;
    }
}
