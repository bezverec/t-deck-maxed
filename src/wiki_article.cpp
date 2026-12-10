#include "wiki_article.h"

#include <Arduino.h>
#include <cJSON.h>
#include <memory>

#include "reader_http.h"
#include "reader_pages.h"

namespace {
constexpr size_t MaxBody = 8 * 1024;
constexpr int MaxJsonDepth = 12;
constexpr char ArticleEndpoint[] = "/w/api.php?action=query&prop=extracts%7Clinks&exintro=1&explaintext=1"
                                   "&exchars=1200&plnamespace=0&pllimit=6&format=json&formatversion=2&redirects=1&titles=";
constexpr char SearchEndpoint[] = "/w/api.php?action=query&list=prefixsearch&psnamespace=0&pslimit=6"
                                  "&format=json&formatversion=2&pssearch=";
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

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

const char* requestJson(const char* host, const char* endpoint, const char* value,
                        const std::atomic<bool>& cancelled, Json& root)
{
    char encoded[3 * Wiki::TitleBytes];
    encodeTitle(value, encoded);
    static_assert(sizeof(SearchEndpoint) <= sizeof(ArticleEndpoint) && sizeof(Wiki::EnglishHost) <= sizeof(Wiki::Host),
                  "Increase the HTTP URL buffer");
    char url[sizeof(Wiki::Host) + sizeof(ArticleEndpoint) + sizeof(encoded) + 10];
    snprintf(url, sizeof(url), "https://%s%s%s", host, endpoint, encoded);
    ReaderHttp::Response response;
    if (const auto error = ReaderHttp::get(url, "application/json", MaxBody, cancelled, response)) return error;
    if (response.type != ReaderHttp::Type::Json) return "Unsupported response.";
    if (!limitedDepth(response.body.get(), response.length)) return "Invalid response data.";
    root.reset(cJSON_ParseWithLengthOpts(response.body.get(), response.length + 1, nullptr, true));
    return root ? nullptr : "Invalid response data.";
}
}

namespace Wiki {
const char* fetch(const char* title, const std::atomic<bool>& cancelled, Article& article, Language language)
{
    if (!validTitle(title)) return "Unsupported article title.";
    Json root(nullptr, cJSON_Delete);
    const auto error = requestJson(language == Language::English ? EnglishHost : Host, ArticleEndpoint, title,
                                   cancelled, root);
    return error ? error : readArticle(root.get(), article);
}

const char* search(const char* query, const std::atomic<bool>& cancelled, SearchResults& results)
{
    if (!validTitle(query) || strnlen(query, QueryBytes) == QueryBytes) return "Enter a shorter search.";
    Json root(nullptr, cJSON_Delete);
    if (const auto error = requestJson(Host, SearchEndpoint, query, cancelled, root)) return error;
    const auto* items = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(root.get(), "query"), "prefixsearch");
    if (!cJSON_IsArray(items)) return "Search results unavailable.";
    results.count = readTitles(items, results);
    return nullptr;
}
}
