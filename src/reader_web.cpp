#include "reader_web.h"

#include <cstdio>
#include <cstring>
#include <memory>

#include "gemini_reader.h"
#include "reader_http.h"
#include "reader_pages.h"
#include "wiki_article.h"

namespace {
constexpr size_t MaxBody = 32 * 1024;
constexpr char ArticlePath[] = "/wiki/";

bool whitespace(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f';
}

char lower(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}

bool alphaNumeric(char ch)
{
    return (lower(ch) >= 'a' && lower(ch) <= 'z') || (ch >= '0' && ch <= '9');
}

int hexDigit(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (lower(ch) >= 'a' && lower(ch) <= 'f') return lower(ch) - 'a' + 10;
    return -1;
}

const char* readEnglishArticle(const char* path, const std::atomic<bool>& cancelled, ReaderWeb::Page& page)
{
    char title[Wiki::TitleBytes];
    size_t size = 0;
    while (*path && size + 1 < sizeof(title)) {
        char ch = *path++;
        if (ch == '%') {
            const int high = hexDigit(*path);
            const int low = high < 0 ? -1 : hexDigit(path[1]);
            if (low < 0) return "Invalid URL escape.";
            ch = static_cast<char>(high * 16 + low);
            if (static_cast<unsigned char>(ch) < 32 || ch == 127) return "Invalid URL character.";
            path += 2;
        }
        title[size++] = ch;
    }
    if (*path) return "Article title is too long.";
    title[size] = '\0';
    std::unique_ptr<Wiki::Article> article(new (std::nothrow) Wiki::Article);
    if (!article) return "Not enough memory for request.";
    if (const auto error = Wiki::fetch(title, cancelled, *article, Wiki::Language::English)) return error;
    snprintf(page.host, sizeof(page.host), "%s", Wiki::EnglishHost);
    snprintf(page.title, sizeof(page.title), "%s", article->title);
    snprintf(page.text, sizeof(page.text), "%s", article->text);
    for (unsigned i = 0; i < article->linkCount; ++i) {
        auto& link = page.links[page.linkCount];
        const int prefix = snprintf(link.url, sizeof(link.url), "https://%s/wiki/", Wiki::EnglishHost);
        size_t used = prefix;
        const auto* ch = reinterpret_cast<const unsigned char*>(article->links[i]);
        for (; *ch; ++ch) {
            if (used + 3 >= sizeof(link.url)) break;
            if (alphaNumeric(*ch) || strchr("-._~", *ch)) link.url[used++] = *ch;
            else if (*ch == ' ') link.url[used++] = '_';
            else {
                constexpr char Hex[] = "0123456789ABCDEF";
                link.url[used++] = '%';
                link.url[used++] = Hex[*ch >> 4];
                link.url[used++] = Hex[*ch & 15];
            }
        }
        link.url[used] = '\0';
        if (*ch || used >= ReaderWeb::UrlBytes || strcmp(link.url + prefix, ".") == 0 ||
            strcmp(link.url + prefix, "..") == 0) continue;
        Reader::displayText(article->links[i], link.title, sizeof(link.title));
        ++page.linkCount;
    }
    return nullptr;
}

bool startsWith(const char* text, const char* prefix)
{
    while (*prefix) {
        if (lower(*text++) != *prefix++) return false;
    }
    return true;
}

struct Tag {
    const char* name;
    size_t length;
    bool closing;
    const char* attributes;
    const char* end;

    bool is(const char* value) const
    {
        return strlen(value) == length && startsWith(name, value);
    }
};

Tag readTag(const char*& input)
{
    const bool closing = *input == '/';
    if (closing) ++input;
    const char* name = input;
    while (alphaNumeric(*input) || *input == '-' || *input == ':') ++input;
    const size_t length = input - name;
    const char* attributes = input;
    char quote = '\0';
    while (*input) {
        const char ch = *input++;
        if (quote) {
            if (ch == quote) quote = '\0';
        } else if (ch == '\'' || ch == '"') {
            quote = ch;
        } else if (ch == '>') {
            return {name, length, closing, attributes, input - 1};
        }
    }
    return {name, 0, closing, input, input};
}

char entity(const char*& input, char fallback = '?')
{
    const char* end = input + 1;
    while (end - input <= 10 && (alphaNumeric(*end) || *end == '#')) ++end;
    if (*end != ';') return *input++;

    struct Entity { const char* name; char value; };
    constexpr Entity Entities[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '},
        {"ndash", '-'}, {"mdash", '-'}, {"lsquo", '\''}, {"rsquo", '\''},
        {"ldquo", '"'}, {"rdquo", '"'}, {"hellip", '.'}
    };
    char value = fallback;
    const char* name = input + 1;
    if (*name == '#') {
        ++name;
        const bool hex = lower(*name) == 'x';
        if (hex) ++name;
        unsigned code = 0;
        for (; name < end && code <= 0x10ffff; ++name) {
            const int digit = hexDigit(*name);
            if (digit < 0 || (!hex && digit > 9)) break;
            code = code * (hex ? 16 : 10) + digit;
        }
        if (name == end && code >= 32 && code <= 126) value = static_cast<char>(code);
        if (name == end && code == 160) value = ' ';
    } else {
        for (const auto& candidate : Entities) {
            if (strlen(candidate.name) == static_cast<size_t>(end - name) &&
                strncmp(name, candidate.name, end - name) == 0) {
                value = candidate.value;
                break;
            }
        }
    }
    input = end + 1;
    return value;
}

class Text {
public:
    Text(char* out, size_t capacity) : out_(out), capacity_(capacity) { reset(); }

    void reset()
    {
        *out_ = '\0';
        size_ = 0;
        pending_ = '\0';
        truncated_ = false;
    }

    void separate(char ch)
    {
        if (size_ && (pending_ != '\n' || ch == '\n')) pending_ = ch;
    }

    void append(char ch)
    {
        if (!ch) return;
        if (pending_) write(pending_);
        pending_ = '\0';
        write(ch);
    }

    void finish()
    {
        if (truncated_ && size_ > 3) memcpy(out_ + size_ - 3, "...", 3);
        out_[size_] = '\0';
    }

private:
    void write(char ch)
    {
        if (size_ + 1 < capacity_) out_[size_++] = ch;
        else truncated_ = true;
    }

    char* out_;
    const size_t capacity_;
    size_t size_ = 0;
    char pending_ = '\0';
    bool truncated_ = false;
};

bool readHref(const Tag& tag, char (&href)[ReaderWeb::UrlBytes])
{
    const char* cursor = tag.attributes;
    while (cursor < tag.end) {
        if (whitespace(*cursor) || *cursor == '/') {
            ++cursor;
            continue;
        }
        const char* name = cursor++;
        while (cursor < tag.end && !whitespace(*cursor) && *cursor != '=' && *cursor != '/') ++cursor;
        const bool hrefAttribute = cursor - name == 4 && startsWith(name, "href");
        while (cursor < tag.end && whitespace(*cursor)) ++cursor;
        if (cursor == tag.end || *cursor != '=') continue;
        ++cursor;
        while (cursor < tag.end && whitespace(*cursor)) ++cursor;
        const char quote = (*cursor == '"' || *cursor == '\'') ? *cursor++ : '\0';
        const char* start = cursor;
        while (cursor < tag.end && (quote ? *cursor != quote : !whitespace(*cursor))) ++cursor;
        const char* end = cursor;
        if (quote && cursor < tag.end) ++cursor;
        if (!hrefAttribute) continue;
        while (start < end && whitespace(*start)) ++start;
        while (end > start && whitespace(end[-1])) --end;
        if (start == end || end - start >= sizeof(href)) return false;
        size_t length = 0;
        while (start < end) {
            const char ch = *start == '&' ? entity(start, '\0') : *start++;
            if (!ch || start > end) return false;
            href[length++] = ch;
        }
        href[length] = '\0';
        return true;
    }
    return false;
}

bool block(const Tag& tag)
{
    constexpr const char* Blocks[] = {"p", "br", "li", "tr", "ul", "ol", "dl", "dt", "dd", "div",
                                      "article", "section", "blockquote", "pre", "main",
                                      "h1", "h2", "h3", "h4", "h5", "h6"};
    for (const auto* name : Blocks) {
        if (tag.is(name)) return true;
    }
    return false;
}

void skipElement(const char*& input, const char* name)
{
    // Raw-text elements can contain '<' and quotes before their closing tag.
    const bool raw = strcmp(name, "script") == 0 || strcmp(name, "style") == 0;
    unsigned depth = 1;
    while ((input = strchr(input, '<'))) {
        ++input;
        if (raw && (*input != '/' || !startsWith(input + 1, name))) continue;
        if (!raw && strncmp(input, "!--", 3) == 0) {
            const char* end = strstr(input + 3, "-->");
            if (!end) break;
            input = end + 3;
            continue;
        }
        const auto tag = readTag(input);
        if (!tag.is(name)) continue;
        if (tag.closing) {
            if (--depth == 0) return;
        } else {
            ++depth;
        }
    }
    input = "";
}

void readHtml(const char* input, const ReaderWeb::Address& base, ReaderWeb::Page& page)
{
    Text title(page.title, sizeof(page.title));
    Text body(page.text, sizeof(page.text));
    bool head = false;
    bool inTitle = false;
    char label[sizeof(ReaderWeb::Link::title)];
    Text linkLabel(label, sizeof(label));
    ReaderWeb::Address target;
    bool inLink = false;
    const auto finishLink = [&]() {
        if (!inLink) return;
        inLink = false;
        linkLabel.finish();
        ReaderWeb::addLink(page, target, label);
    };
    constexpr const char* Hidden[] = {"script", "style", "nav", "footer", "form",
                                      "iframe", "object", "template", "svg"};

    while (*input) {
        if (*input != '<') {
            const char ch = whitespace(*input) ? *input++ :
                            *input == '&' ? entity(input) : Reader::nextCharacter(input);
            if (!head || inTitle) {
                auto& text = inTitle ? title : body;
                if (whitespace(ch)) {
                    text.separate(' ');
                    if (inLink) linkLabel.separate(' ');
                } else {
                    text.append(ch);
                    if (inLink) linkLabel.append(ch);
                }
            }
            continue;
        }
        ++input;
        if (strncmp(input, "!--", 3) == 0) {
            const char* end = strstr(input + 3, "-->");
            if (!end) break;
            input = end + 3;
            continue;
        }
        const auto tag = readTag(input);
        if (tag.is("head")) head = !tag.closing;
        if (tag.is("body") && !tag.closing) head = inTitle = false;
        if (tag.is("title")) inTitle = !tag.closing;
        if (!head && tag.is("a")) {
            finishLink();
            char href[ReaderWeb::UrlBytes];
            if (!tag.closing && page.linkCount < ReaderWeb::MaxLinks && readHref(tag, href) &&
                ReaderWeb::resolveLink(base, href, target)) {
                linkLabel.reset();
                inLink = true;
            }
        }
        if (!head && block(tag)) body.separate('\n');
        if (!tag.closing) {
            for (const auto* name : Hidden) {
                if (tag.is(name)) {
                    skipElement(input, name);
                    break;
                }
            }
        }
    }
    finishLink();
    title.finish();
    body.finish();
}
}

namespace ReaderWeb {
namespace {
bool normalizeWebHost(const char* first, const char* last, char (&host)[HostBytes])
{
    if (first == last || last - first >= sizeof(host)) return false;
    const char* label = first;
    bool hasDot = false;
    for (const char* ch = first; ch < last; ++ch) {
        if (*ch == '.') {
            if (ch == label || ch - label > 63 || label[0] == '-' || ch[-1] == '-') return false;
            label = ch + 1;
            hasDot = true;
        } else {
            if (!alphaNumeric(*ch) && *ch != '-') return false;
        }
        host[ch - first] = lower(*ch);
    }
    if (!hasDot || label == last || last - label > 63 || lower(label[0]) < 'a' ||
        lower(label[0]) > 'z' || last[-1] == '-') {
        return false;
    }
    host[last - first] = '\0';
    return strcmp(host + (label - first), "local") != 0 &&
           strcmp(host + (label - first), "localhost") != 0;
}

const char* parseUrl(const char* input, const char* scheme, bool gemini, Address& address)
{
    address.host[0] = '\0';
    if (strlen(input) >= sizeof(address.url)) return "Address is too long.";
    const char* host = input + strlen(scheme);
    const char* path = host + strcspn(host, "/?#");
    char name[HostBytes];
    if (gemini) {
        char capsule[Gemini::HostBytes];
        const size_t length = path - host;
        if (length >= sizeof(capsule)) return "Enter a valid Gemini hostname.";
        memcpy(capsule, host, length);
        capsule[length] = '\0';
        if (!Gemini::normalizeHost(capsule, capsule)) return "Enter a valid Gemini hostname.";
        strcpy(name, capsule);
    } else if (!normalizeWebHost(host, path, name)) {
        return "Enter a valid HTTPS hostname.";
    }

    const char* end = path + strcspn(path, "#");
    for (const char* ch = path; ch < end; ++ch) {
        if (*ch == '%') {
            if (end - ch < 3 || hexDigit(ch[1]) < 0 || hexDigit(ch[2]) < 0) {
                return "Invalid URL escape.";
            }
            const int byte = hexDigit(ch[1]) * 16 + hexDigit(ch[2]);
            if (byte < 32 || byte == 127) return "Invalid URL character.";
            ch += 2;
        } else if (!alphaNumeric(*ch) && !strchr("-._~!$&'()*+,;=:@/?", *ch)) {
            return "Invalid URL character.";
        }
    }
    const int written = snprintf(address.url, sizeof(address.url), "%s%s%s%.*s", scheme, name,
                                 *path == '/' ? "" : "/", static_cast<int>(end - path), path);
    if (written < 0 || static_cast<size_t>(written) >= sizeof(address.url)) return "Address is too long.";
    snprintf(address.host, sizeof(address.host), "%s", name);
    return nullptr;
}

void removeDotSegments(Address& address, size_t schemeLength)
{
    char* path = address.url + schemeLength + strlen(address.host);
    const char* query = path + strcspn(path, "?");
    char normalized[UrlBytes + 1];
    size_t written = 0;
    for (const char* segment = path; segment < query;) {
        const auto slash = static_cast<const char*>(memchr(segment + 1, '/', query - segment - 1));
        const char* end = slash ? slash : query;
        const size_t length = end - segment;
        const bool parent = length == 3 && memcmp(segment, "/..", length) == 0;
        const bool current = length == 2 && memcmp(segment, "/.", length) == 0;
        if (parent) {
            while (written && normalized[written - 1] != '/') --written;
            if (written) --written;
        }
        if (parent || current) {
            if (end == query) normalized[written++] = '/';
        } else {
            memcpy(normalized + written, segment, length);
            written += length;
        }
        segment = end;
    }
    memmove(path + written, query, strlen(query) + 1);
    memcpy(path, normalized, written);
}
}

bool builtInHost(const char* host)
{
    constexpr const char* Hosts[] = {"example.com", "www.iana.org", "www.rfc-editor.org", Wiki::EnglishHost};
    for (const auto* candidate : Hosts) {
        if (strcmp(host, candidate) == 0) return true;
    }
    return false;
}

const char* parseAddress(const char* input, Address& address)
{
    if (const auto error = parseHttpsAddress(input, address)) return error;
    if (builtInHost(address.host)) return nullptr;
    address.host[0] = '\0';
    return "Domain is not approved.";
}

const char* parseHttpsAddress(const char* input, Address& address)
{
    if (!startsWith(input, HttpsScheme)) return "Enter an HTTPS address.";
    if (const auto error = parseUrl(input, HttpsScheme, false, address)) return error;
    removeDotSegments(address, sizeof(HttpsScheme) - 1);
    return nullptr;
}

const char* parseGeminiAddress(const char* input, Address& address)
{
    if (!startsWith(input, GeminiScheme)) return "Enter a Gemini address.";
    if (const auto error = parseUrl(input, GeminiScheme, true, address)) return error;
    removeDotSegments(address, sizeof(GeminiScheme) - 1);
    return nullptr;
}

bool resolveLink(const Address& base, const char* href, Address& target)
{
    if (!*href || *href == '#') return false;
    const bool gemini = startsWith(base.url, GeminiScheme);
    const char* scheme = gemini ? GeminiScheme : HttpsScheme;
    const size_t schemeLength = strlen(scheme);
    const auto parse = gemini ? parseGeminiAddress : parseHttpsAddress;
    if (startsWith(href, scheme)) {
        return !parse(href, target) && strcmp(base.url, target.url) != 0;
    }
    char url[UrlBytes + 1];
    int bytes = 0;
    if (href[0] == '/' && href[1] == '/') {
        bytes = snprintf(url, sizeof(url), "%.*s%s", static_cast<int>(schemeLength - 2), scheme, href);
    } else {
        const size_t origin = schemeLength + strlen(base.host);
        size_t prefix = origin;
        if (*href != '/') {
            const size_t pathEnd = origin + strcspn(base.url + origin, "?");
            prefix = pathEnd;
            if (*href != '?') {
                while (prefix > origin && base.url[prefix - 1] != '/') --prefix;
                if (strcspn(href, ":/?#") < strcspn(href, "/?#")) return false;
            }
        }
        bytes = snprintf(url, sizeof(url), "%.*s%s", static_cast<int>(prefix), base.url, href);
    }
    return bytes > 0 && bytes < static_cast<int>(UrlBytes) && !parse(url, target) &&
           strcmp(base.url, target.url) != 0;
}

void addLink(Page& page, const Address& target, const char* title)
{
    if (page.linkCount == MaxLinks) return;
    for (unsigned i = 0; i < page.linkCount; ++i) {
        if (strcmp(target.url, page.links[i].url) == 0) return;
    }
    auto& link = page.links[page.linkCount++];
    snprintf(link.url, sizeof(link.url), "%s", target.url);
    snprintf(link.title, sizeof(link.title), "%s", *title ? title : target.host);
}

const char* fetch(const Address& address, const std::atomic<bool>& cancelled, Page& page)
{
    using ReaderHttp::Type;
    if (!*address.host) return "Domain is not approved.";
    page.linkCount = 0;
    if (strcmp(address.host, Wiki::EnglishHost) == 0) {
        const char* path = address.url + sizeof(HttpsScheme) - 1 + sizeof(Wiki::EnglishHost) - 1;
        if (strncmp(path, ArticlePath, sizeof(ArticlePath) - 1) == 0 &&
            path[sizeof(ArticlePath) - 1] && !strchr(path, '?')) {
            return readEnglishArticle(path + sizeof(ArticlePath) - 1, cancelled, page);
        }
    }
    ReaderHttp::Response response;
    if (const auto error = ReaderHttp::get(address.url, "text/plain, text/html, application/xhtml+xml",
                                           MaxBody, cancelled, response)) return error;
    if (memchr(response.body.get(), '\0', response.length)) return "Unsupported text encoding.";

    snprintf(page.host, sizeof(page.host), "%s", address.host);
    page.title[0] = '\0';
    if (response.type == Type::Html) {
        readHtml(response.body.get(), address, page);
    } else if (response.type == Type::PlainText) {
        Reader::displayText(response.body.get(), page.text, sizeof(page.text));
    } else {
        return "Expected a text or HTML page.";
    }
    if (!page.title[0]) snprintf(page.title, sizeof(page.title), "%s", address.host);
    if (!page.text[strspn(page.text, " \t\r\n")]) return "No readable text in this page.";
    return nullptr;
}
}
