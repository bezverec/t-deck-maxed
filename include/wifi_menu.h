#pragma once

#include <Adafruit_GFX.h>
#include <WiFi.h>
#include <vector>

#include "keypad_layout.h"

class WifiMenu {
public:
    enum class Page { Scanning, Networks, Password, Connecting, Connected, Off };

    void begin();
    bool setEnabled(bool enabled);
    void setAutoReconnect(bool enabled);
    bool suspendForSleep();
    void resumeAfterSleep();
    void startScan(const char* notice = "");
    void update();
    void handleKey(Keypad::Key key, bool shifted);
    void handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    void hidePassword();
    Page page() const { return page_; }
    bool takeRedraw();

private:
    enum class Connection { Manual, Saved, Retry };
    struct Network {
        char ssid[33];
        uint8_t bssid[6];
        int32_t channel;
        int8_t rssi;
        wifi_auth_mode_t auth;
    };
    struct SavedProfile {
        char ssid[33];
        char password[65];
    };
    static constexpr unsigned MaxProfiles = 8;
    struct SavedProfiles {
        uint8_t count = 0;
        SavedProfile entries[MaxProfiles]{};
    };

    enum class Input { Lower, Upper, Symbols, Extra };
    static constexpr int RowsPerPage = 6;

    void finishScan(int16_t count);
    void selectNetwork(bool editPassword = false);
    void loadProfiles();
    bool storeProfiles(const SavedProfiles& profiles);
    bool rememberProfile(const char* ssid, const char* password);
    int savedIndex(const char* ssid) const;
    bool matchesProfile(const Network& network, const SavedProfile& profile) const;
    bool hasSavedSelection() const;
    void connect();
    bool startConnection(const char* ssid, const char* password, Connection connection,
                         int32_t channel = 0, const uint8_t* bssid = nullptr);
    bool startSavedConnection(Connection connection);
    bool connectScannedProfile();
    void stopConnection(const char* notice);
    void resetReconnect();
    void scheduleReconnect();
    void forgetProfile();
    void handlePasswordKey(Keypad::Key key, bool shifted);
    char passwordCharacter(Keypad::Key key, bool shifted) const;
    void clearPassword();
    void openNetworks(const char* notice);

    std::vector<Network> networks_;
    int selected_ = 0;
    int firstVisible_ = 0;
    Page page_ = Page::Networks;
    Input input_ = Input::Lower;
    char password_[65] = {};
    size_t passwordLength_ = 0;
    bool passwordVisible_ = false;
    bool lastCharacterVisible_ = false;
    uint32_t lastCharacterAt_ = 0;
    String activeSsid_;
    IPAddress ip_;
    const char* notice_ = "";
    uint32_t started_ = 0;
    int16_t scanResult_ = WIFI_SCAN_FAILED;
    Connection connection_ = Connection::Manual;
    SavedProfiles profiles_;
    bool reconnectScan_ = false;
    unsigned nextProfile_ = 0;
    bool autoReconnect_ = true;
    uint32_t retrySince_ = 0;
    uint32_t retryWait_ = 0;
    uint32_t nextRetryWait_ = 0;
    bool redraw_ = true;
};
