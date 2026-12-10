#include "gemini_reader.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFiClient.h>
#include <errno.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <memory>
#include <strings.h>

#include "reader_pages.h"
#include "reader_tls.h"

namespace {
constexpr char Storage[] = "tdeck-gemini";
constexpr char CapsuleKey[] = "capsule-v1";
constexpr uint16_t Port = 1965;
constexpr uint32_t Timeout = 8000;
constexpr int32_t ConnectTimeout = 3500;
constexpr size_t MaxHeader = 1024;
constexpr size_t MaxBody = 8192;

char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch; }
bool digit(char ch) { return ch >= '0' && ch <= '9'; }
bool space(char ch) { return ch == ' ' || ch == '\t'; }

int hex(char ch)
{
    if (digit(ch)) return ch - '0';
    const char folded = lower(ch);
    return folded >= 'a' && folded <= 'f' ? folded - 'a' + 10 : -1;
}

int sendTls(void* context, const unsigned char* bytes, size_t count)
{
    const int result = send(*static_cast<int*>(context), bytes, count, MSG_DONTWAIT);
    if (result >= 0) return result;
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ?
            MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
}

int receiveTls(void* context, unsigned char* bytes, size_t count)
{
    const int result = recv(*static_cast<int*>(context), bytes, count, MSG_DONTWAIT);
    if (result >= 0) return result;
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ?
            MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
}

struct Tls {
    mbedtls_ssl_context context;
    mbedtls_ssl_config config;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;

    Tls()
    {
        mbedtls_ssl_init(&context);
        mbedtls_ssl_config_init(&config);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
    }

    ~Tls()
    {
        mbedtls_ssl_free(&context);
        mbedtls_ssl_config_free(&config);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
    }

    bool setup(int& socket, const char* host)
    {
        if (mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0) != 0 ||
            mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0) return false;
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random);
        mbedtls_ssl_conf_min_version(&config, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
        // The configured leaf pin is mandatory. The CA store may reject a self-signed capsule.
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_OPTIONAL);
        if (mbedtls_ssl_setup(&context, &config) != 0) return false;
        in_addr ipv4{};
        if (inet_pton(AF_INET, host, &ipv4) != 1 && mbedtls_ssl_set_hostname(&context, host) != 0) return false;
        mbedtls_ssl_set_bio(&context, &socket, sendTls, receiveTls, nullptr);
        return true;
    }
};

struct Transfer {
    const std::atomic<bool>& cancelled;
    uint32_t started;

    template <class Operation>
    int run(Operation operation) const
    {
        while (!cancelled.load() && millis() - started < Timeout) {
            const int result = operation();
            if (result != MBEDTLS_ERR_SSL_WANT_READ && result != MBEDTLS_ERR_SSL_WANT_WRITE) return result;
            delay(5);
        }
        return MBEDTLS_ERR_SSL_TIMEOUT;
    }

    const char* error(int result, const char* fallback) const
    {
        if (cancelled.load()) return "Request cancelled.";
        return result == MBEDTLS_ERR_SSL_TIMEOUT || millis() - started >= Timeout ? "Request timed out." : fallback;
    }
};

const char* readHeader(Tls& tls, const Transfer& transfer, char (&header)[MaxHeader + 1])
{
    for (size_t i = 0; i < MaxHeader; ++i) {
        unsigned char byte = 0;
        const int result = transfer.run([&] { return mbedtls_ssl_read(&tls.context, &byte, 1); });
        if (result != 1) return transfer.error(result, "Incomplete Gemini header.");
        if (byte == '\r') {
            const int next = transfer.run([&] { return mbedtls_ssl_read(&tls.context, &byte, 1); });
            if (next != 1) return transfer.error(next, "Incomplete Gemini header.");
            if (byte != '\n') return "Invalid Gemini header.";
            header[i] = '\0';
            return nullptr;
        }
        if (byte < 32 || byte == 127) return "Invalid Gemini header.";
        header[i] = static_cast<char>(byte);
    }
    return "Gemini header is too large.";
}

bool matchesToken(const char* start, const char* end, const char* expected)
{
    while (start < end && space(*start)) ++start;
    while (end > start && space(end[-1])) --end;
    return static_cast<size_t>(end - start) == strlen(expected) && strncasecmp(start, expected, end - start) == 0;
}

const char* textType(const char* header, bool& gemtext)
{
    if (header[0] < '1' || header[0] > '6' || !digit(header[1]) || (header[2] && header[2] != ' ')) {
        return "Invalid Gemini status.";
    }
    switch (header[0]) {
    case '1': return "Gemini input is unsupported.";
    case '3': return "Gemini redirect blocked.";
    case '4': return "Gemini temporary failure.";
    case '5': return "Gemini resource unavailable.";
    case '6': return "Client certificate required.";
    }
    if (header[2] != ' ') return "Missing Gemini media type.";
    const char* meta = header + 3;
    const char* parameter = meta + strcspn(meta, ";");
    gemtext = matchesToken(meta, parameter, "text/gemini");
    if (!gemtext && !matchesToken(meta, parameter, "text/plain")) return "Expected Gemtext or plain text.";
    while (*parameter) {
        const char* start = parameter + 1;
        parameter = start + strcspn(start, ";");
        const char* equal = static_cast<const char*>(memchr(start, '=', parameter - start));
        if (!equal || !matchesToken(start, equal, "charset")) continue;
        const char* value = equal + 1;
        if (!matchesToken(value, parameter, "UTF-8") && !matchesToken(value, parameter, "\"UTF-8\"") &&
            (gemtext || (!matchesToken(value, parameter, "US-ASCII") &&
                         !matchesToken(value, parameter, "\"US-ASCII\"")))) return "Unsupported Gemini charset.";
    }
    return nullptr;
}

void gemtextToText(char* source, ReaderWeb::Page& page)
{
    char* out = source;
    char* line = source;
    if (strncmp(source, "\xef\xbb\xbf", 3) == 0) line += 3;
    bool preformatted = false;
    while (*line) {
        char* next = strchr(line, '\n');
        char* end = next ? next : line + strlen(line);
        if (end > line && end[-1] == '\r') --end;
        if (end - line >= 3 && memcmp(line, "```", 3) == 0) {
            preformatted = !preformatted;
        } else {
            char* text = line;
            if (!preformatted) {
                if (end - text >= 2 && memcmp(text, "=>", 2) == 0) {
                    text += 2;
                    while (text < end && space(*text)) ++text;
                    char* label = text;
                    while (label < end && !space(*label)) ++label;
                    while (label < end && space(*label)) ++label;
                    if (label < end) text = label;
                } else {
                    while (text < end && *text == '#' && text - line < 3) ++text;
                    if (text > line && text < end && *text == ' ') {
                        const bool title = text == line + 1 && !page.title[0];
                        ++text;
                        if (title) {
                            const char saved = *end;
                            *end = '\0';
                            Reader::displayText(text, page.title, sizeof(page.title));
                            *end = saved;
                        }
                    } else {
                        text = line;
                    }
                }
            }
            const size_t count = end - text;
            memmove(out, text, count);
            out += count;
            if (next) *out++ = '\n';
        }
        if (!next) break;
        line = next + 1;
    }
    *out = '\0';
    Reader::displayText(source, page.text, sizeof(page.text));
}
}

namespace Gemini {
bool normalizeHost(const char* input, char (&host)[HostBytes])
{
    const size_t length = strnlen(input, HostBytes);
    if (!length || length == HostBytes) return false;
    size_t label = 0;
    bool numeric = true;
    for (size_t i = 0; i < length; ++i) {
        const char ch = lower(input[i]);
        if (ch == '.') {
            if (!label || input[i - 1] == '-') return false;
            label = 0;
            continue;
        }
        if (!(digit(ch) || (ch >= 'a' && ch <= 'z') || (ch == '-' && label))) return false;
        numeric &= digit(ch);
        if (++label > 63) return false;
    }
    if (!label || input[length - 1] == '-') return false;
    in_addr ipv4{};
    if (numeric && inet_pton(AF_INET, input, &ipv4) != 1) return false;
    for (size_t i = 0; i < length; ++i) host[i] = lower(input[i]);
    host[length] = '\0';
    return true;
}

bool parsePin(const char* input, uint8_t (&pin)[PinBytes])
{
    const size_t length = strlen(input);
    const bool separated = length == PinBytes * 3 - 1;
    if (!separated && length != PinBytes * 2) return false;
    for (size_t i = 0; i < PinBytes; ++i) {
        const size_t offset = i * (separated ? 3 : 2);
        const int high = hex(input[offset]);
        const int low = hex(input[offset + 1]);
        if (high < 0 || low < 0 || (separated && i + 1 < PinBytes && input[offset + 2] != ':')) return false;
        pin[i] = high * 16 + low;
    }
    return true;
}

void load(Capsule& capsule)
{
    Preferences prefs;
    Capsule saved{};
    if (prefs.begin(Storage, true) && prefs.getBytesLength(CapsuleKey) == sizeof(saved) &&
        prefs.getBytes(CapsuleKey, &saved, sizeof(saved)) == sizeof(saved) && normalizeHost(saved.host, saved.host)) {
        capsule = saved;
    } else {
        capsule = {};
    }
}

bool save(const Capsule& capsule)
{
    Preferences prefs;
    return prefs.begin(Storage, false) && prefs.putBytes(CapsuleKey, &capsule, sizeof(capsule)) == sizeof(capsule);
}

bool clear()
{
    Preferences prefs;
    return prefs.begin(Storage, false) && (!prefs.isKey(CapsuleKey) || prefs.remove(CapsuleKey));
}

const char* fetch(const ReaderWeb::Address& address, const Capsule& capsule, const std::atomic<bool>& cancelled,
                  ReaderWeb::Page& page)
{
    if (!*address.host || !*capsule.host || strcmp(address.host, capsule.host) != 0) return "Domain is not approved.";
    const Transfer transfer{cancelled, millis()};
    WiFiClient tcp;
    if (cancelled.load() || !tcp.connect(capsule.host, Port, ConnectTimeout)) {
        return transfer.error(0, "Could not connect to capsule.");
    }

    int socket = tcp.fd();
    std::unique_ptr<Tls> tls(new (std::nothrow) Tls);
    if (!tls || !tls->setup(socket, capsule.host)) return "Could not start Gemini TLS.";
    const int connected = transfer.run([&] { return mbedtls_ssl_handshake(&tls->context); });
    if (connected != 0) return transfer.error(connected, "Gemini TLS handshake failed.");

    const auto* certificate = mbedtls_ssl_get_peer_cert(&tls->context);
    uint8_t actual[PinBytes];
    if (!certificate || mbedtls_sha256_ret(certificate->raw.p, certificate->raw.len, actual, 0) != 0 ||
        memcmp(actual, capsule.pin, sizeof(actual)) != 0) return "Certificate fingerprint mismatch.";
    if (ReaderTls::dateFlags(*certificate, time(nullptr))) return "Certificate dates invalid.";

    char request[ReaderWeb::UrlBytes + 3];
    const int written = snprintf(request, sizeof(request), "%s\r\n", address.url);
    if (written <= 2 || static_cast<size_t>(written) >= sizeof(request)) return "Invalid Gemini address.";
    const size_t length = written;
    for (size_t sent = 0; sent < length;) {
        const int count = transfer.run([&] {
            return mbedtls_ssl_write(&tls->context, reinterpret_cast<const unsigned char*>(request + sent), length - sent);
        });
        if (count <= 0) return transfer.error(count, "Could not send Gemini request.");
        sent += count;
    }

    char header[MaxHeader + 1];
    if (const auto error = readHeader(*tls, transfer, header)) return error;
    bool gemtext = false;
    if (const auto error = textType(header, gemtext)) return error;

    std::unique_ptr<char[]> body(new (std::nothrow) char[MaxBody + 1]);
    if (!body) return "Not enough memory for request.";
    size_t size = 0;
    for (;;) {
        const int count = transfer.run([&] {
            return mbedtls_ssl_read(&tls->context, reinterpret_cast<unsigned char*>(body.get() + size), MaxBody + 1 - size);
        });
        if (count == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) break;
        if (count <= 0) return transfer.error(count, "Incomplete Gemini response.");
        size += count;
        if (size > MaxBody) return "Gemini response is too large.";
    }
    transfer.run([&] { return mbedtls_ssl_close_notify(&tls->context); });
    if (memchr(body.get(), '\0', size)) return "Unsupported text encoding.";
    body[size] = '\0';
    snprintf(page.host, sizeof(page.host), "%s", address.host);
    page.title[0] = '\0';
    if (gemtext) gemtextToText(body.get(), page);
    else Reader::displayText(body.get(), page.text, sizeof(page.text));
    if (!page.title[0]) snprintf(page.title, sizeof(page.title), "%s", capsule.host);
    return page.text[strspn(page.text, " \t\r\n")] ? nullptr : "No readable text in this page.";
}
}
