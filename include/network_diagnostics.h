#pragma once

#include <Adafruit_GFX.h>
#include <ping/ping_sock.h>

#include "reader_http.h"
#include "web_address_input.h"

class NetworkDiagnostics {
public:
    void open();
    void close();
    void update();
    bool editing() const { return editing_; }
    bool handleKey(Keypad::Key key, bool physical, bool shifted);
    bool handleTap(int x, int y);
    bool takeRedraw();
    void draw(Adafruit_GFX& display) const;

private:
    enum class Test { None, Ping, Https };

    struct PingResult {
        uint32_t sent = 0;
        uint32_t received = 0;
        uint32_t sumMs = 0;

        uint32_t loss() const { return 100 * (sent - received) / sent; }
        uint32_t average() const { return sumMs / received; }
    };

    static void pingReply(esp_ping_handle_t handle, void* context);
    static void pingTimeout(esp_ping_handle_t handle, void* context);
    static void pingComplete(esp_ping_handle_t handle, void* context);
    static void httpsTask(void* context);

    bool back();
    bool busy() const { return test_ != Test::None && !cancelled_.load(); }
    bool canStart();
    void startPing();
    void editAddress();
    void startHttps();
    void report(const char* notice);

    WebAddressInput address_;
    bool editing_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
    Test test_ = Test::None;
    std::atomic<bool> done_{false};
    std::atomic<bool> cancelled_{false};

    esp_ping_handle_t pingSession_ = nullptr;
    PingResult pendingPing_;
    PingResult ping_;
    ReaderWeb::Address pendingAddress_;
    ReaderHttp::Headers pendingHeaders_;
    const char* pendingError_ = nullptr;
    const char* host_ = nullptr;
    ReaderHttp::Headers headers_;
};
