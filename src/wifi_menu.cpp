#include "wifi_menu.h"

#include <GxEPD2.h>
#include <Preferences.h>
#include <algorithm>
#include <ctype.h>
#include <esp_wifi.h>

namespace {
constexpr int Left = 12;
constexpr char ProfileNamespace[] = "tdeck-wifi";
constexpr char ProfileKey[] = "profile-v1";

struct SavedProfile {
    char ssid[33];
    char password[65];
};

bool validPassword(const char* password, size_t length)
{
    if (length == 64) {
        return std::all_of(password, password + length, [](unsigned char ch) {
            return isxdigit(ch) != 0;
        });
    }
    return length >= 8 && length < 64;
}

bool loadProfile(SavedProfile& profile)
{
    Preferences storage;
    return storage.begin(ProfileNamespace) && storage.isKey(ProfileKey) &&
           storage.getBytes(ProfileKey, &profile, sizeof(profile)) == sizeof(profile) &&
           profile.ssid[0] != '\0' && profile.ssid[sizeof(profile.ssid) - 1] == '\0' &&
           profile.password[sizeof(profile.password) - 1] == '\0' &&
           (profile.password[0] == '\0' || validPassword(profile.password, strlen(profile.password)));
}

bool saveProfile(const char* ssid, const char* password)
{
    // Keep the SSID and password together so that each save commits a complete profile.
    SavedProfile profile{};
    strlcpy(profile.ssid, ssid, sizeof(profile.ssid));
    strlcpy(profile.password, password, sizeof(profile.password));
    Preferences storage;
    return storage.begin(ProfileNamespace) &&
           storage.putBytes(ProfileKey, &profile, sizeof(profile)) == sizeof(profile);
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

void WifiMenu::begin()
{
    SavedProfile profile{};
    if (!loadProfile(profile)) {
        startScan();
        return;
    }

    Serial.println("Wi-Fi: trying saved profile.");
    if (!startConnection(profile.ssid, profile.password, true)) {
        startScan("Saved Wi-Fi unavailable.");
    }
}

void WifiMenu::startScan(const char* notice)
{
    if (page_ == Page::Scanning || page_ == Page::Connecting) {
        return;
    }
    if (page_ == Page::Connected) {
        WiFi.disconnect(true, true);
    }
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
    if (count < 0) {
        // Reset the scan state after an SDK timeout so that R can try again.
        WiFi.mode(WIFI_OFF);
        openNetworks("Scan failed. Press R to retry.");
        Serial.println("Wi-Fi scan failed");
    } else {
        openNetworks(networks_.empty() ? "No networks found." : notice_);
        Serial.printf("Wi-Fi scan: %d APs, %u networks\n", count,
                      static_cast<unsigned int>(networks_.size()));
    }
}

void WifiMenu::update()
{
    if (page_ == Page::Scanning) {
        if (scanResult_ == WIFI_SCAN_RUNNING) {
            scanResult_ = WiFi.scanComplete();
        }
        if (scanResult_ != WIFI_SCAN_RUNNING || millis() - started_ >= 15000) {
            finishScan(scanResult_);
        }
        return;
    }
    if (page_ != Page::Connecting && page_ != Page::Connected) {
        return;
    }

    const IPAddress address = WiFi.localIP();
    const bool ready = WiFi.status() == WL_CONNECTED && address != IPAddress();
    if (page_ == Page::Connecting && ready) {
        if (!usingSavedProfile_) {
            const bool saved = saveProfile(activeSsid_.c_str(), password_);
            notice_ = saved ? "Network saved." : "Could not save network.";
            Serial.println(saved ? "Wi-Fi profile saved." : "Wi-Fi profile save failed.");
        }
        clearPassword();
        ip_ = address;
        page_ = Page::Connected;
        redraw_ = true;
        printStatus();
    } else if (page_ == Page::Connecting && millis() - started_ >= 20000) {
        Serial.println("Wi-Fi connection timed out.");
        abortConnection(usingSavedProfile_ ? "Saved Wi-Fi unavailable." :
                        passwordLength_ ? "Check password and signal." : "Connection timed out.");
    } else if (page_ == Page::Connected && !ready) {
        WiFi.disconnect(true, true);
        openNetworks("Connection lost.");
        if (networks_.empty()) {
            startScan("Connection lost.");
        }
        Serial.println("Wi-Fi connection lost.");
    } else if (page_ == Page::Connected && ip_ != address) {
        ip_ = address;
        redraw_ = true;
    }
}

void WifiMenu::printStatus() const
{
    if (page_ == Page::Connected) {
        Serial.printf("Wi-Fi connected (%s). IP: %s\n",
                      usingSavedProfile_ ? "saved profile" : "manual", ip_.toString().c_str());
    } else {
        Serial.println("Wi-Fi: no assigned IP.");
    }
}

void WifiMenu::openNetworks(const char* notice)
{
    notice_ = notice;
    page_ = Page::Networks;
    redraw_ = true;
}

void WifiMenu::clearPassword()
{
    memset(password_, 0, sizeof(password_));
    passwordLength_ = 0;
    input_ = Input::Lower;
}

void WifiMenu::selectNetwork()
{
    const Network& network = networks_[selected_];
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
    const Network& network = networks_[selected_];
    if (!startConnection(network.ssid, password_, false, network.channel, network.bssid)) {
        notice_ = "Could not start connection.";
        redraw_ = true;
    }
}

bool WifiMenu::startConnection(const char* ssid, const char* password, bool automatic,
                               int32_t channel, const uint8_t* bssid)
{
    const bool open = password[0] == '\0';
    WiFi.setMinSecurity(open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK);
    if (WiFi.begin(ssid, open ? nullptr : password, channel, bssid) == WL_CONNECT_FAILED) {
        WiFi.disconnect(true, true);
        return false;
    }
    activeSsid_ = ssid;
    usingSavedProfile_ = automatic;
    started_ = millis();
    notice_ = "";
    page_ = Page::Connecting;
    redraw_ = true;
    return true;
}

void WifiMenu::abortConnection(const char* notice)
{
    WiFi.disconnect(true, true);
    if (usingSavedProfile_) {
        openNetworks(notice);
        startScan(notice);
    } else if (passwordLength_ == 0) {
        openNetworks(notice);
    } else {
        notice_ = notice;
        page_ = Page::Password;
        redraw_ = true;
    }
}

void WifiMenu::forgetProfile()
{
    Preferences storage;
    const bool erased = storage.begin(ProfileNamespace) &&
                        (!storage.isKey(ProfileKey) || storage.remove(ProfileKey));
    notice_ = erased ? "Saved network cleared." : "Could not clear saved network.";
    redraw_ = true;
}

void WifiMenu::handlePasswordKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    switch (ch) {
    case Keypad::Enter:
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
    default:
        char typed = ch;
        if (input_ == Input::Symbols || input_ == Input::Extra) {
            typed = input_ == Input::Symbols ? key.symbol : key.extra;
        } else if (shifted) {
            typed = key.symbol;
        } else if (input_ == Input::Upper) {
            typed = static_cast<char>(toupper(static_cast<unsigned char>(ch)));
        }
        if (typed < ' ' || typed > '~') {
            return;
        }
        if (passwordLength_ == sizeof(password_) - 1) {
            notice_ = "Password is at the limit.";
        } else {
            password_[passwordLength_++] = typed;
            password_[passwordLength_] = '\0';
            notice_ = "";
        }
        break;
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
            abortConnection("");
        }
        return;
    case Page::Connected:
        if (key.normal == Keypad::Delete) {
            WiFi.disconnect(true, true);
            openNetworks("Disconnected.");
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
    if (networks_.empty()) {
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

void WifiMenu::draw(Adafruit_GFX& display, bool keypadReady) const
{
    display.setTextSize(2);
    line(display, 12, "Wi-Fi");
    display.drawFastHLine(Left, 35, display.width() - 2 * Left, GxEPD_BLACK);
    display.setTextSize(1);
    line(display, 268, notice_);
    display.drawFastHLine(Left, 286, display.width() - 2 * Left, GxEPD_BLACK);

    const bool haveSelection = !networks_.empty();
    switch (page_) {
    case Page::Scanning:
        line(display, 54, "Scanning 2.4 GHz...");
        break;
    case Page::Networks:
        line(display, 46, String(networks_.size()) + " networks");
        if (haveSelection) {
            display.setCursor(168, 46);
            display.print(String(selected_ + 1) + "/" + String(networks_.size()));
        }
        for (int i = firstVisible_; i < static_cast<int>(networks_.size()) &&
                                  i < firstVisible_ + RowsPerPage; ++i) {
            const Network& network = networks_[i];
            const int y = 63 + (i - firstVisible_) * 31;
            if (i == selected_) {
                display.fillRect(Left, y, display.width() - 2 * Left, 28, GxEPD_BLACK);
                display.setTextColor(GxEPD_WHITE);
            }
            display.setCursor(Left + 5, y + 4);
            display.print(displayName(network.ssid, 33));
            display.setCursor(Left + 5, y + 16);
            display.printf("%s   %d dBm", authLabel(network.auth), static_cast<int>(network.rssi));
            display.setTextColor(GxEPD_BLACK);
        }
        line(display, 294, "W/S Move   Enter Select");
        line(display, 307, "R Scan   D Tests   F Forget");
        break;
    case Page::Password: {
        const Network& network = networks_[selected_];
        line(display, 52, displayName(network.ssid, 36));
        line(display, 78, "Wi-Fi password");
        String mask;
        if (passwordLength_ > 30) {
            mask = "...";
        }
        for (size_t i = 0; i < passwordLength_ && i < 30; ++i) {
            mask += '*';
        }
        display.drawRect(Left, 96, display.width() - 2 * Left, 28, GxEPD_BLACK);
        display.setCursor(Left + 5, 106);
        display.print(mask);
        line(display, 136, String(passwordLength_) + " characters");
        switch (input_) {
        case Input::Lower: line(display, 153, "Mode: abc"); break;
        case Input::Upper: line(display, 153, "Mode: ABC"); break;
        case Input::Symbols:
            line(display, 153, "Mode: 123 / symbols");
            line(display, 183, "Q-P: #123()_-+@");
            line(display, 196, "A-L: *456/:;'\"");
            line(display, 209, "Z-$: 789?!,.=  Mic: 0");
            break;
        case Input::Extra:
            line(display, 153, "Mode: more symbols");
            line(display, 183, "Q-P: %&<>[\\]^{}");
            line(display, 196, "A-L: |`~$12345");
            line(display, 209, "Z-$: 67890!?+  Mic: 0");
            break;
        }
        line(display, 231, "Alt Case / next symbol set");
        line(display, 245, "Sym Numbers and symbols");
        line(display, 294, "Enter Connect   Del Erase");
        line(display, 307, "Shift+Del Back");
        break;
    }
    case Page::Connecting:
        line(display, 55, displayName(activeSsid_.c_str(), 36));
        line(display, 86, usingSavedProfile_ ? "Connecting to saved network..." :
                                              "Connecting and waiting for IP...");
        line(display, 294, "Del Cancel");
        break;
    case Page::Connected:
        line(display, 54, "Connected to");
        line(display, 71, displayName(activeSsid_.c_str(), 36));
        line(display, 105, "IP address");
        display.setTextSize(2);
        line(display, 124, ip_.toString());
        display.setTextSize(1);
        line(display, 294, "R Change network   D Diagnostics");
        line(display, 307, "Del Disconnect   F Forget saved");
        break;
    }
    if (!keypadReady) {
        line(display, 254, "Keypad unavailable. USB: r");
    }
}
