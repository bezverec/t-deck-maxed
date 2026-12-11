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
constexpr uint16_t Port = 1965;
constexpr uint32_t Timeout = 8000;
constexpr int32_t ConnectTimeout = 3500;
constexpr size_t MaxHeader = 1024;
constexpr size_t MaxBody = 8192;

void capsuleKey(unsigned slot, char (&key)[16])
{
    // Keep the original manually configured capsule in slot zero across upgrades.
    if (slot == 0) strcpy(key, "capsule-v1");
    else snprintf(key, sizeof(key), "capsule-%u", slot);
}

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
        // Fetch checks the exact leaf pin before sending a URL. Gemini capsules may be self-signed.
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

struct Connection {
    Transfer transfer;
    WiFiClient tcp;
    int socket = -1;
    std::unique_ptr<Tls> tls;

    explicit Connection(const std::atomic<bool>& cancelled) : transfer{cancelled, millis()} {}

    const char* handshake(const char* host, uint8_t (&pin)[Gemini::PinBytes])
    {
        if (transfer.cancelled.load() || !tcp.connect(host, Port, ConnectTimeout)) {
            return transfer.error(0, "Could not connect to capsule.");
        }
        socket = tcp.fd();
        tls.reset(new (std::nothrow) Tls);
        if (!tls || !tls->setup(socket, host)) return "Could not start Gemini TLS.";
        const int connected = transfer.run([&] { return mbedtls_ssl_handshake(&tls->context); });
        if (connected != 0) return transfer.error(connected, "Gemini TLS handshake failed.");

        const auto* certificate = mbedtls_ssl_get_peer_cert(&tls->context);
        if (!certificate || mbedtls_sha256_ret(certificate->raw.p, certificate->raw.len, pin, 0) != 0) {
            return "Could not read capsule certificate.";
        }
        return nullptr;
    }

    bool datesValid() const
    {
        return !ReaderTls::dateFlags(*mbedtls_ssl_get_peer_cert(&tls->context), time(nullptr));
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

char* readGemtextLink(char* url, char* end, const ReaderWeb::Address& base, ReaderWeb::Page& page)
{
    while (url < end && space(*url)) ++url;
    char* urlEnd = url;
    while (urlEnd < end && !space(*urlEnd)) ++urlEnd;
    char* label = urlEnd;
    while (label < end && space(*label)) ++label;
    char* text = label < end ? label : url;
    if (url != urlEnd && page.linkCount < ReaderWeb::MaxLinks) {
        const char separator = *urlEnd;
        *urlEnd = '\0';
        ReaderWeb::Address target;
        if (ReaderWeb::resolveLink(base, url, target)) {
            char title[sizeof(ReaderWeb::Link::title)];
            const char lineEnd = *end;
            *end = '\0';
            Reader::displayText(text, title, sizeof(title));
            *end = lineEnd;
            ReaderWeb::addLink(page, target, title);
        }
        *urlEnd = separator;
    }
    return text;
}

void gemtextToText(char* source, const ReaderWeb::Address& address, ReaderWeb::Page& page)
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
                    text = readGemtextLink(text + 2, end, address, page);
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

bool TrustStore::load()
{
    Preferences prefs;
    if (!prefs.begin(Storage, false)) return false;
    for (unsigned i = 0; i < Capacity; ++i) {
        char key[16];
        capsuleKey(i, key);
        auto& capsule = capsules_[i];
        capsule = {};
        if (prefs.isKey(key) && (prefs.getBytesLength(key) != sizeof(capsule) ||
            prefs.getBytes(key, &capsule, sizeof(capsule)) != sizeof(capsule) ||
            !normalizeHost(capsule.host, capsule.host))) return false;
    }
    return true;
}

const Capsule* TrustStore::find(const char* host) const
{
    for (const auto& capsule : capsules_) {
        if (*capsule.host && strcmp(host, capsule.host) == 0) return &capsule;
    }
    return nullptr;
}

const Capsule* TrustStore::first() const
{
    return at(0);
}

const Capsule* TrustStore::at(unsigned index) const
{
    for (const auto& capsule : capsules_) {
        if (*capsule.host && index-- == 0) return &capsule;
    }
    return nullptr;
}

unsigned TrustStore::count() const
{
    unsigned saved = 0;
    for (const auto& capsule : capsules_) saved += *capsule.host != '\0';
    return saved;
}

bool TrustStore::full() const
{
    for (const auto& capsule : capsules_) {
        if (!*capsule.host) return false;
    }
    return true;
}

bool TrustStore::save(const Capsule& capsule)
{
    char host[HostBytes];
    if (!normalizeHost(capsule.host, host) || strcmp(host, capsule.host) != 0) return false;
    const auto* existing = find(host);
    unsigned slot = existing ? existing - capsules_ : 0;
    while (slot < Capacity && !existing && *capsules_[slot].host) ++slot;
    if (slot == Capacity) return false;
    char key[16];
    capsuleKey(slot, key);
    Preferences prefs;
    if (!prefs.begin(Storage, false) || prefs.putBytes(key, &capsule, sizeof(capsule)) != sizeof(capsule)) return false;
    capsules_[slot] = capsule;
    return true;
}

bool TrustStore::remove(const char* host)
{
    const auto* existing = find(host);
    if (!existing) return false;
    const unsigned slot = existing - capsules_;
    char key[16];
    capsuleKey(slot, key);
    Preferences prefs;
    if (!prefs.begin(Storage, false) || !prefs.remove(key)) return false;
    capsules_[slot] = {};
    return true;
}

const char* probe(const char* host, const std::atomic<bool>& cancelled, Capsule& candidate)
{
    candidate = {};
    if (!normalizeHost(host, candidate.host)) return "Invalid capsule hostname.";
    Connection connection(cancelled);
    if (const auto error = connection.handshake(candidate.host, candidate.pin)) return error;
    if (!connection.datesValid()) return "Certificate dates invalid.";
    return nullptr;
}

const char* fetch(const ReaderWeb::Address& address, const Capsule& capsule, const std::atomic<bool>& cancelled,
                  ReaderWeb::Page& page, bool& certificateChanged)
{
    certificateChanged = false;
    if (!*address.host || !*capsule.host || strcmp(address.host, capsule.host) != 0) return "Domain is not approved.";
    page.linkCount = 0;
    Connection connection(cancelled);
    uint8_t actual[PinBytes];
    if (const auto error = connection.handshake(capsule.host, actual)) return error;
    certificateChanged = memcmp(actual, capsule.pin, sizeof(actual)) != 0;
    if (certificateChanged) return "Certificate fingerprint mismatch.";
    if (!connection.datesValid()) return "Certificate dates invalid.";
    const auto& transfer = connection.transfer;
    const auto& tls = connection.tls;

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
    if (gemtext) gemtextToText(body.get(), address, page);
    else Reader::displayText(body.get(), page.text, sizeof(page.text));
    if (!page.title[0]) snprintf(page.title, sizeof(page.title), "%s", capsule.host);
    return page.text[strspn(page.text, " \t\r\n")] ? nullptr : "No readable text in this page.";
}
}
