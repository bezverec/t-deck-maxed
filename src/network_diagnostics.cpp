#include "network_diagnostics.h"

#include <Arduino.h>
#include <WiFi.h>

#include "device_clock.h"
#include "ui_layout.h"

namespace {
constexpr Ui::Rect PingButton{12, 72, 216, 32};
constexpr Ui::Rect HttpsButton{12, 151, 216, 32};
constexpr Ui::Rect InsertHttps{12, 119, 216, 30};
constexpr Ui::Rect BackButton{12, 267, 72, 30};
constexpr Ui::Rect SendButton{151, 267, 77, 30};
constexpr unsigned ProbeCount = 4;

void line(Adafruit_GFX& display, int y, const char* text)
{
    display.setCursor(12, y);
    display.print(text);
}
}

void NetworkDiagnostics::open()
{
    address_.reset();
    editing_ = false;
    ping_ = {};
    headers_ = {};
    host_ = nullptr;
    notice_ = "";
    redraw_ = true;
}

void NetworkDiagnostics::close()
{
    cancelled_.store(true);
    address_.reset();
}

void NetworkDiagnostics::report(const char* notice)
{
    notice_ = notice;
    redraw_ = true;
    Serial.printf("Net | %s\n", notice);
}

bool NetworkDiagnostics::canStart()
{
    if (test_ != Test::None) {
        report("Finishing previous test.");
        return false;
    }
    if (WiFi.status() != WL_CONNECTED) {
        report("Connect to Wi-Fi first.");
        return false;
    }
    return true;
}

void NetworkDiagnostics::pingReply(esp_ping_handle_t handle, void* context)
{
    auto& menu = *static_cast<NetworkDiagnostics*>(context);
    uint32_t elapsed = 0;
    esp_ping_get_profile(handle, ESP_PING_PROF_TIMEGAP, &elapsed, sizeof(elapsed));
    menu.pendingPing_.sumMs += elapsed;
    pingTimeout(handle, context);
}

void NetworkDiagnostics::pingTimeout(esp_ping_handle_t handle, void* context)
{
    if (static_cast<NetworkDiagnostics*>(context)->cancelled_.load()) esp_ping_stop(handle);
}

void NetworkDiagnostics::pingComplete(esp_ping_handle_t handle, void* context)
{
    auto& menu = *static_cast<NetworkDiagnostics*>(context);
    auto& result = menu.pendingPing_;
    esp_ping_get_profile(handle, ESP_PING_PROF_REQUEST, &result.sent, sizeof(result.sent));
    esp_ping_get_profile(handle, ESP_PING_PROF_REPLY, &result.received, sizeof(result.received));
    menu.done_.store(true);
}

void NetworkDiagnostics::startPing()
{
    if (!canStart()) return;
    ping_ = {};
    const IPAddress gateway = WiFi.gatewayIP();
    if (uint32_t(gateway) == 0) {
        report("Wi-Fi has no IPv4 gateway.");
        return;
    }

    esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
    config.count = ProbeCount;
    config.interval_ms = 250;
    config.timeout_ms = 700;
    IP_ADDR4(&config.target_addr, gateway[0], gateway[1], gateway[2], gateway[3]);
    esp_ping_callbacks_t callbacks{};
    callbacks.cb_args = this;
    callbacks.on_ping_success = pingReply;
    callbacks.on_ping_timeout = pingTimeout;
    callbacks.on_ping_end = pingComplete;
    if (esp_ping_new_session(&config, &callbacks, &pingSession_) != ESP_OK) {
        report("Could not start ping.");
        return;
    }

    pendingPing_ = {};
    done_.store(false);
    cancelled_.store(false);
    test_ = Test::Ping;
    if (esp_ping_start(pingSession_) != ESP_OK) {
        esp_ping_delete_session(pingSession_);
        pingSession_ = nullptr;
        test_ = Test::None;
        report("Could not start ping.");
        return;
    }
    report("Pinging Wi-Fi gateway...");
}

void NetworkDiagnostics::editAddress()
{
    editing_ = true;
    address_.resetKeyboard();
    notice_ = "";
    redraw_ = true;
}

void NetworkDiagnostics::httpsTask(void* context)
{
    auto& menu = *static_cast<NetworkDiagnostics*>(context);
    menu.pendingError_ = ReaderHttp::head(menu.pendingAddress_.url, menu.cancelled_, menu.pendingHeaders_);
    menu.done_.store(true);
    vTaskDelete(nullptr);
}

void NetworkDiagnostics::startHttps()
{
    if (busy() || !canStart()) return;
    headers_ = {};
    host_ = nullptr;
    if (address_.overflowed()) {
        report("Address is too long.");
        return;
    }
    if (const auto error = ReaderWeb::parseAddress(address_.value(), pendingAddress_)) {
        report(error);
        return;
    }
    if (DeviceClock::reading().source == DeviceClock::Source::Unsynced) {
        report("Set date/time or sync the clock.");
        return;
    }

    done_.store(false);
    cancelled_.store(false);
    if (xTaskCreate(httpsTask, "https-test", 10240, this, 1, nullptr) != pdPASS) {
        report("Could not start HTTPS test.");
        return;
    }
    test_ = Test::Https;
    report("Requesting HTTPS headers...");
}

void NetworkDiagnostics::update()
{
    if (test_ == Test::None || !done_.load()) return;
    const Test finished = test_;
    test_ = Test::None;
    if (finished == Test::Ping) {
        esp_ping_delete_session(pingSession_);
        pingSession_ = nullptr;
    }
    if (cancelled_.load()) return;
    redraw_ = true;
    notice_ = "";

    if (finished == Test::Ping) {
        ping_ = pendingPing_;
        if (!ping_.sent) {
            report("Could not send ping packets.");
            return;
        }
        Serial.printf("Net | Ping gateway | Replies %u/%u | Loss %u%%",
                      unsigned(ping_.received), unsigned(ping_.sent), unsigned(ping_.loss()));
        if (ping_.received) Serial.printf(" | Average %u ms", unsigned(ping_.average()));
        Serial.println();
        return;
    }

    if (pendingError_) {
        report(pendingError_);
        return;
    }
    editing_ = false;
    host_ = pendingAddress_.host;
    headers_ = pendingHeaders_;
    Serial.printf("Net | HTTPS HEAD | %s | HTTP %d | %u ms | %s | Length %d\n",
                  host_, headers_.status, unsigned(headers_.elapsedMs),
                  headers_.contentType[0] ? headers_.contentType : "Type unavailable", headers_.contentLength);
}

bool NetworkDiagnostics::back()
{
    if (busy()) {
        cancelled_.store(true);
        report("Test cancelled.");
    } else if (editing_) {
        editing_ = false;
        notice_ = "";
        redraw_ = true;
    } else {
        return true;
    }
    return false;
}

bool NetworkDiagnostics::handleKey(Keypad::Key key, bool physical, bool shifted)
{
    if (key.normal == Keypad::Alt || key.normal == 27 || (!editing_ && key.normal == Keypad::Delete)) {
        return back();
    }
    if (busy()) return false;
    if (editing_) {
        if (key.normal == Keypad::Enter) {
            startHttps();
        } else {
            const char ch = physical ? address_.keyboard(key, shifted) : key.normal;
            if (address_.edit(ch)) notice_ = address_.overflowed() ? "Address is too long." : "";
            redraw_ = true;
        }
    } else if (key.normal == 'p' || key.normal == Keypad::Enter) {
        startPing();
    } else if (key.normal == 'u') {
        editAddress();
    }
    return false;
}

bool NetworkDiagnostics::handleTap(int x, int y)
{
    if (BackButton.contains(x, y)) return back();
    if (busy()) return false;
    if (editing_) {
        if (SendButton.contains(x, y)) startHttps();
        if (InsertHttps.contains(x, y) && !*address_.value()) {
            address_.insertPrefix();
            redraw_ = true;
        }
    } else if (PingButton.contains(x, y)) {
        startPing();
    } else if (HttpsButton.contains(x, y)) {
        editAddress();
    }
    return false;
}

bool NetworkDiagnostics::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

void NetworkDiagnostics::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (editing_) {
        line(display, 56, "Enter an approved HTTPS address");
        display.drawRect(12, 78, 216, 32, GxEPD_BLACK);
        const char* value = address_.value();
        const size_t length = strlen(value);
        display.setCursor(18, 90);
        display.print(value + (length > 34 ? length - 34 : 0));
        if (!length) Ui::button(display, InsertHttps, "Insert https://");
        line(display, 160, "Shift: numbers and punctuation");
        line(display, 175, address_.modeLabel());
        line(display, 199, "example.com");
        line(display, 212, "www.iana.org");
        line(display, 225, "www.rfc-editor.org");
        if (!busy()) Ui::button(display, SendButton, "Send HEAD");
        line(display, 307, "Enter Send   Alt Back");
    } else {
        line(display, 53, "Wi-Fi gateway");
        Ui::button(display, PingButton, "P Ping gateway");
        if (ping_.sent) {
            display.setCursor(12, 114);
            display.printf("%u/%u replies   %u%% loss", unsigned(ping_.received),
                           unsigned(ping_.sent), unsigned(ping_.loss()));
            if (ping_.received) {
                display.setCursor(12, 129);
                display.printf("Average: %u ms", unsigned(ping_.average()));
            }
        }
        Ui::button(display, HttpsButton, "U HTTPS headers");
        if (headers_.status) {
            line(display, 192, host_);
            display.setCursor(12, 207);
            display.printf("HTTP %d   %u ms%s", headers_.status, unsigned(headers_.elapsedMs),
                           headers_.status >= 300 && headers_.status < 400 && headers_.status != 304
                               ? "   Redirect" : "");
            if (*headers_.contentType) line(display, 222, headers_.contentType);
            if (headers_.contentLength >= 0) {
                display.setCursor(12, 237);
                display.printf("Content-Length: %d bytes", headers_.contentLength);
            }
        }
        line(display, 307, "P Ping   U HTTPS   Del Back");
    }
    line(display, 252, notice_);
    Ui::button(display, BackButton, busy() ? "Cancel" : "Back");
}
