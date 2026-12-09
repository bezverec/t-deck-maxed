#include "reader_http.h"

#include <Arduino.h>
#include <esp_http_client.h>
#include <esp_tls.h>
#include <mbedtls/ssl.h>
#include <array>
#include <strings.h>

extern "C" esp_err_t esp_crt_bundle_attach(void* config);
#ifndef MBEDTLS_HAVE_TIME_DATE
extern "C" int esp_crt_verify_callback(void* context, mbedtls_x509_crt* cert, int depth, uint32_t* flags);
#endif

namespace {
constexpr uint32_t TimeoutMs = 8000;
constexpr char Agent[] = "T-Deck-MAXed/0.29.01 (https://github.com/bezverec/t-deck-maxed)";

#ifndef MBEDTLS_HAVE_TIME_DATE
std::array<int, 6> certificateTime(const mbedtls_x509_time& value)
{
    return {value.year, value.mon, value.day, value.hour, value.min, value.sec};
}

int verifyCertificate(void* context, mbedtls_x509_crt* cert, int depth, uint32_t* flags)
{
    const int result = esp_crt_verify_callback(context, cert, depth, flags);
    if (result != 0) return result;

    const time_t epoch = time(nullptr);
    tm utc{};
    if (!gmtime_r(&epoch, &utc)) {
        *flags |= MBEDTLS_X509_BADCERT_OTHER;
        return 0;
    }
    const std::array<int, 6> now{utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min,
                                 utc.tm_sec};
    if (now < certificateTime(cert->valid_from)) *flags |= MBEDTLS_X509_BADCERT_FUTURE;
    if (now > certificateTime(cert->valid_to)) *flags |= MBEDTLS_X509_BADCERT_EXPIRED;
    return 0;
}
#endif

esp_err_t attachCertificates(void* config)
{
    const auto result = esp_crt_bundle_attach(config);
#ifndef MBEDTLS_HAVE_TIME_DATE
    // The pinned Arduino SDK disables mbedTLS date checks. Keep its trust check and add validity.
    if (result == ESP_OK && config) {
        mbedtls_ssl_conf_verify(static_cast<mbedtls_ssl_config*>(config), verifyCertificate, nullptr);
    }
#endif
    return result;
}

struct Transfer {
    Transfer(ReaderHttp::Response& response, const std::atomic<bool>& cancelled, size_t limit)
        : response(response), cancelled(cancelled), limit(limit), started(millis()) {}

    ReaderHttp::Response& response;
    const std::atomic<bool>& cancelled;
    const size_t limit;
    const uint32_t started;
    bool hasType = false;
    bool unsupported = false;
    bool overflow = false;

    bool expired() const { return millis() - started >= TimeoutMs; }
};

struct HeadTransfer {
    explicit HeadTransfer(ReaderHttp::Headers& headers) : headers(headers) {}

    ReaderHttp::Headers& headers;
    esp_err_t tlsError = ESP_OK;
    int tlsCode = 0;
    int verifyFlags = 0;
};

struct Exchange {
    esp_err_t error = ESP_FAIL;
    int status = 0;
    int contentLength = -1;
    bool complete = false;
};

bool matchesType(const char* value, const char* type)
{
    const size_t length = strlen(type);
    if (strncasecmp(value, type, length) != 0) return false;
    value += length;
    while (*value == ' ' || *value == '\t') ++value;
    return *value == '\0' || *value == ';';
}

ReaderHttp::Type contentType(const char* value)
{
    using ReaderHttp::Type;
    if (matchesType(value, "application/json")) return Type::Json;
    if (matchesType(value, "text/plain")) return Type::PlainText;
    if (matchesType(value, "text/html") || matchesType(value, "application/xhtml+xml")) return Type::Html;
    return Type::Unknown;
}

esp_err_t collect(esp_http_client_event_t* event)
{
    auto& transfer = *static_cast<Transfer*>(event->user_data);
    if (transfer.cancelled.load() || transfer.expired() || transfer.overflow) return ESP_FAIL;

    auto& response = transfer.response;
    if (event->event_id == HTTP_EVENT_ON_HEADER) {
        if (strcasecmp(event->header_key, "Content-Type") == 0) {
            transfer.unsupported |= transfer.hasType;
            transfer.hasType = true;
            response.type = contentType(event->header_value);
        } else if (strcasecmp(event->header_key, "Content-Encoding") == 0) {
            transfer.unsupported |= strcasecmp(event->header_value, "identity") != 0;
        }
    } else if (event->event_id == HTTP_EVENT_ON_DATA) {
        const size_t count = event->data_len;
        if (count > transfer.limit - response.length) {
            transfer.overflow = true;
            return ESP_FAIL;
        }
        memcpy(response.body.get() + response.length, event->data, count);
        response.length += count;
    }
    return ESP_OK;
}

esp_err_t collectHeaders(esp_http_client_event_t* event)
{
    auto& transfer = *static_cast<HeadTransfer*>(event->user_data);
    if (event->event_id == HTTP_EVENT_ON_HEADER &&
        strcasecmp(event->header_key, "Content-Type") == 0) {
        const char* value = event->header_value;
        value += strspn(value, " \t");
        const size_t length = strcspn(value, "; \t");
        constexpr char Token[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$&^_.+-/";
        if (length < sizeof(transfer.headers.contentType) && strspn(value, Token) >= length) {
            memcpy(transfer.headers.contentType, value, length);
            transfer.headers.contentType[length] = '\0';
        }
    } else if ((event->event_id == HTTP_EVENT_DISCONNECTED || event->event_id == HTTP_EVENT_ERROR) &&
               event->data) {
        int code = 0;
        int flags = 0;
        const auto error = esp_tls_get_and_clear_last_error(
            static_cast<esp_tls_error_handle_t>(event->data), &code, &flags);
        if (error != ESP_OK) transfer.tlsError = error;
        if (code) transfer.tlsCode = code;
        transfer.verifyFlags |= flags;
    }
    return ESP_OK;
}

const char* exchange(esp_http_client_config_t& config, const char* accept, uint32_t started,
                     const std::atomic<bool>& cancelled, const bool* overflow, Exchange& output)
{
    config.user_agent = Agent;
    config.timeout_ms = TimeoutMs;
    // The pinned SDK propagates DNS and TLS errors only from its synchronous connect path.
    // HEAD already runs on the diagnostic worker task, so the UI stays responsive.
    config.is_async = config.method == HTTP_METHOD_GET;
    config.disable_auto_redirect = true;
    config.max_authorization_retries = -1;
    config.crt_bundle_attach = attachCertificates;
    const auto client = esp_http_client_init(&config);
    if (!client) return "Could not start HTTPS request.";

    output.error = esp_http_client_set_header(client, "Accept", accept);
    if (output.error == ESP_OK) output.error = esp_http_client_set_header(client, "Accept-Encoding", "identity");
    if (output.error == ESP_OK) {
        while (!cancelled.load() && millis() - started < TimeoutMs && !(overflow && *overflow)) {
            output.error = esp_http_client_perform(client);
            // ESP-IDF sets the status once the HEAD response headers have been parsed.
            if (config.method == HTTP_METHOD_HEAD && esp_http_client_get_status_code(client) >= 200) break;
            if (output.error != ESP_ERR_HTTP_EAGAIN && output.error != ESP_ERR_HTTP_CONNECTING) break;
            delay(10);
        }
    }
    output.status = esp_http_client_get_status_code(client);
    output.contentLength = esp_http_client_get_content_length(client);
    output.complete = config.method == HTTP_METHOD_GET && esp_http_client_is_complete_data_received(client);
    esp_http_client_cleanup(client);
    if (cancelled.load()) return "Request cancelled.";
    if (millis() - started >= TimeoutMs) return "Request timed out.";
    return nullptr;
}
}

namespace ReaderHttp {
const char* get(const char* url, const char* accept, size_t limit,
                const std::atomic<bool>& cancelled, Response& response)
{
    response = {};
    response.body.reset(new (std::nothrow) char[limit + 1]);
    if (!response.body) return "Not enough memory for request.";

    Transfer transfer{response, cancelled, limit};
    esp_http_client_config_t config{};
    config.url = url;
    config.method = HTTP_METHOD_GET;
    config.event_handler = collect;
    config.user_data = &transfer;
    Exchange result;
    if (const auto error = exchange(config, accept, transfer.started, cancelled, &transfer.overflow, result)) {
        return error;
    }
    if (result.status >= 300 && result.status < 400) return "Redirect blocked.";
    if (transfer.overflow) return "Response is too large.";
    if (result.error != ESP_OK || !result.complete || result.status != 200) {
        Serial.printf("Web | HTTPS request failed | %s | HTTP %d\n", esp_err_to_name(result.error), result.status);
        return "Could not load data over HTTPS.";
    }
    if (transfer.unsupported || response.type == Type::Unknown) return "Unsupported response.";
    response.body[response.length] = '\0';
    return nullptr;
}

const char* head(const char* url, const std::atomic<bool>& cancelled, Headers& headers)
{
    headers = {};
    HeadTransfer transfer{headers};
    esp_http_client_config_t config{};
    config.url = url;
    config.method = HTTP_METHOD_HEAD;
    config.event_handler = collectHeaders;
    config.user_data = &transfer;
    Exchange result;
    const uint32_t started = millis();
    const auto error = exchange(config, "*/*", started, cancelled, nullptr, result);
    headers.elapsedMs = millis() - started;
    if (error) return error;
    if (result.status >= 200 && result.status <= 599) {
        headers.status = result.status;
        headers.contentLength = result.contentLength;
        return nullptr;
    }
    // The pinned SDK can report certificate bundle failures as an mbedTLS code without verify flags.
    if (transfer.verifyFlags || transfer.tlsCode == -MBEDTLS_ERR_X509_CERT_VERIFY_FAILED ||
        transfer.tlsCode == -MBEDTLS_ERR_X509_FATAL_ERROR) return "TLS certificate check failed.";
    if (transfer.tlsError == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME) return "DNS lookup failed.";
    if (transfer.tlsError == ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED) return "TLS handshake failed.";
    if (transfer.tlsError == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT) return "Connection timed out.";
    if (result.error == ESP_ERR_HTTP_CONNECT) return "Connection failed.";
    return "Could not read HTTPS headers.";
}
}
