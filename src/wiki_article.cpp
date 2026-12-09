#include "wiki_article.h"

#include <Arduino.h>
#include <cJSON.h>
#include <esp_http_client.h>
#include <memory>
#include <strings.h>

#include "reader_pages.h"

extern "C" esp_err_t esp_crt_bundle_attach(void* config);

namespace {
constexpr size_t MaxBody = 8 * 1024;
constexpr uint32_t RequestTimeoutMs = 8000;
constexpr int MaxJsonDepth = 12;
constexpr char ArticleEndpoint[] = "/w/api.php?action=query&prop=extracts%7Clinks&exintro=1&explaintext=1"
                                   "&exchars=1200&plnamespace=0&pllimit=6&format=json&formatversion=2&redirects=1&titles=";
constexpr char SearchEndpoint[] = "/w/api.php?action=query&list=prefixsearch&psnamespace=0&pslimit=6"
                                  "&format=json&formatversion=2&pssearch=";
constexpr char Agent[] = "T-Deck-MAXed/0.24.00 (https://github.com/bezverec/t-deck-maxed)";
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

struct Response {
    Response(const std::atomic<bool>& cancel, uint32_t start, char* buffer)
        : cancelled(cancel), started(start), body(buffer) {}

    const std::atomic<bool>& cancelled;
    const uint32_t started;
    char* body;
    size_t length = 0;
    bool json = false;
    bool encoded = false;
    bool overflow = false;

    bool expired() const { return millis() - started >= RequestTimeoutMs; }
};

bool validTitle(const char* title)
{
    if (!title || !*title || strnlen(title, Wiki::TitleBytes) == Wiki::TitleBytes) {
        return false;
    }
    for (const unsigned char* ch = reinterpret_cast<const unsigned char*>(title); *ch; ++ch) {
        if (*ch < ' ' || *ch == 0x7f || *ch == '|') {
            return false;
        }
    }
    return true;
}

void encodeTitle(const char* title, char* out)
{
    constexpr char Hex[] = "0123456789ABCDEF";
    for (const unsigned char* ch = reinterpret_cast<const unsigned char*>(title); *ch; ++ch) {
        if ((*ch >= 'a' && *ch <= 'z') || (*ch >= 'A' && *ch <= 'Z') ||
            (*ch >= '0' && *ch <= '9') || *ch == '-' || *ch == '_') {
            *out++ = *ch;
        } else {
            *out++ = '%';
            *out++ = Hex[*ch >> 4];
            *out++ = Hex[*ch & 15];
        }
    }
    *out = '\0';
}

esp_err_t collect(esp_http_client_event_t* event)
{
    auto& response = *static_cast<Response*>(event->user_data);
    if (response.cancelled.load() || response.expired()) {
        return ESP_FAIL;
    }
    if (event->event_id == HTTP_EVENT_ON_HEADER) {
        if (strcasecmp(event->header_key, "Content-Type") == 0) {
            constexpr char JsonType[] = "application/json";
            response.json = strncasecmp(event->header_value, JsonType, sizeof(JsonType) - 1) == 0 &&
                            strchr("; \t", event->header_value[sizeof(JsonType) - 1]);
        } else if (strcasecmp(event->header_key, "Content-Encoding") == 0) {
            response.encoded |= strcasecmp(event->header_value, "identity") != 0;
        }
    } else if (event->event_id == HTTP_EVENT_ON_DATA) {
        const size_t count = event->data_len;
        if (count > MaxBody - response.length) {
            response.overflow = true;
            return ESP_FAIL;
        }
        memcpy(response.body + response.length, event->data, count);
        response.length += count;
    }
    return ESP_OK;
}

bool limitedDepth(const char* text, size_t length)
{
    int depth = 0;
    bool quoted = false;
    bool escaped = false;
    for (size_t i = 0; i < length; ++i) {
        const char ch = text[i];
        if (ch == '\0') return false;
        if (quoted) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') quoted = false;
        } else if (ch == '"') {
            quoted = true;
        } else if (ch == '{' || ch == '[') {
            if (++depth > MaxJsonDepth) return false;
        } else if (ch == '}' || ch == ']') {
            if (--depth < 0) return false;
        }
    }
    return depth == 0 && !quoted;
}

const char* readArticle(const cJSON* root, Wiki::Article& article)
{
    const auto* query = cJSON_GetObjectItemCaseSensitive(root, "query");
    const auto* pages = cJSON_GetObjectItemCaseSensitive(query, "pages");
    const auto* page = cJSON_GetArrayItem(pages, 0);
    const auto* title = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(page, "title"));
    const auto* text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(page, "extract"));
    if (!cJSON_IsArray(pages) || cJSON_GetArraySize(pages) != 1 || !validTitle(title) || !text || !*text) {
        return "No article excerpt found.";
    }
    strlcpy(article.title, title, sizeof(article.title));
    Reader::displayText(text, article.text, sizeof(article.text));
    if (!article.text[0]) {
        return "No readable text in this article.";
    }
    article.linkCount = 0;
    const auto* links = cJSON_GetObjectItemCaseSensitive(page, "links");
    if (!cJSON_IsArray(links)) return nullptr;
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, links) {
        const auto* target = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "title"));
        const auto* ns = cJSON_GetObjectItemCaseSensitive(item, "ns");
        if (validTitle(target) && cJSON_IsNumber(ns) && ns->valueint == 0 && strcmp(title, target) != 0) {
            strlcpy(article.links[article.linkCount++], target, Wiki::TitleBytes);
            if (article.linkCount == Wiki::MaxLinks) break;
        }
    }
    return nullptr;
}

unsigned readTitles(const cJSON* items, Wiki::SearchResults& results)
{
    unsigned count = 0;
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, items) {
        const auto* title = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "title"));
        const auto* ns = cJSON_GetObjectItemCaseSensitive(item, "ns");
        if (validTitle(title) && cJSON_IsNumber(ns) && ns->valueint == 0) {
            strlcpy(results.titles[count++], title, Wiki::TitleBytes);
            if (count == Wiki::MaxLinks) break;
        }
    }
    return count;
}

const char* requestJson(const char* endpoint, const char* value, const std::atomic<bool>& cancelled, Json& root)
{
    char encoded[3 * Wiki::TitleBytes];
    encodeTitle(value, encoded);
    static_assert(sizeof(SearchEndpoint) <= sizeof(ArticleEndpoint), "Increase the HTTP URL buffer");
    char url[sizeof(Wiki::Host) + sizeof(ArticleEndpoint) + sizeof(encoded) + 10];
    snprintf(url, sizeof(url), "https://%s%s%s", Wiki::Host, endpoint, encoded);
    const std::unique_ptr<char[]> body(new (std::nothrow) char[MaxBody + 1]);
    if (!body) return "Not enough memory for request.";

    Response response{cancelled, millis(), body.get()};
    esp_http_client_config_t config{};
    config.url = url;
    config.user_agent = Agent;
    config.timeout_ms = RequestTimeoutMs;
    config.is_async = true;
    config.disable_auto_redirect = true;
    config.max_authorization_retries = -1;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = collect;
    config.user_data = &response;
    const auto client = esp_http_client_init(&config);
    if (!client) return "Could not start HTTPS request.";

    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_err_t result = ESP_FAIL;
    while (!cancelled.load() && !response.expired() && !response.overflow) {
        result = esp_http_client_perform(client);
        if (result != ESP_ERR_HTTP_EAGAIN && result != ESP_ERR_HTTP_CONNECTING) break;
        delay(10);
    }
    const int status = esp_http_client_get_status_code(client);
    const bool complete = esp_http_client_is_complete_data_received(client);
    esp_http_client_cleanup(client);

    if (cancelled.load()) return "Request cancelled.";
    if (response.expired()) return "Request timed out.";
    if (response.overflow) return "Response is too large.";
    if (status >= 300 && status < 400) return "Redirect blocked.";
    if (result != ESP_OK || !complete || status != 200) {
        Serial.printf("Web | HTTPS request failed | %s | HTTP %d\n", esp_err_to_name(result), status);
        return "Could not load data over HTTPS.";
    }
    if (!response.json || response.encoded) return "Unsupported response.";
    response.body[response.length] = '\0';
    if (!limitedDepth(response.body, response.length)) return "Invalid response data.";
    root.reset(cJSON_ParseWithLengthOpts(response.body, response.length + 1, nullptr, true));
    return root ? nullptr : "Invalid response data.";
}
}

namespace Wiki {
const char* fetch(const char* title, const std::atomic<bool>& cancelled, Article& article)
{
    if (!validTitle(title)) return "Unsupported article title.";
    Json root(nullptr, cJSON_Delete);
    const auto error = requestJson(ArticleEndpoint, title, cancelled, root);
    return error ? error : readArticle(root.get(), article);
}

const char* search(const char* query, const std::atomic<bool>& cancelled, SearchResults& results)
{
    if (!validTitle(query) || strnlen(query, QueryBytes) == QueryBytes) return "Enter a shorter search.";
    Json root(nullptr, cJSON_Delete);
    if (const auto error = requestJson(SearchEndpoint, query, cancelled, root)) return error;
    const auto* items = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(root.get(), "query"), "prefixsearch");
    if (!cJSON_IsArray(items)) return "Search results unavailable.";
    results.count = readTitles(items, results);
    return nullptr;
}
}
