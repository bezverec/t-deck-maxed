#include "reader_web.h"

#include <cstdio>
#include <cstring>
#include <memory>

#include "reader_http.h"
#include "reader_pages.h"
#include "wiki_article.h"

namespace {
constexpr const char* Hosts[] = {"example.com", "www.iana.org", "www.rfc-editor.org", Wiki::EnglishHost};
constexpr size_t MaxBody = 32 * 1024;
constexpr char Scheme[] = "https://";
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
    page.host = Wiki::EnglishHost;
    snprintf(page.title, sizeof(page.title), "%s", article->title);
    snprintf(page.text, sizeof(page.text), "%s", article->text);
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
    char quote = '\0';
    while (*input) {
        const char ch = *input++;
        if (quote) {
            if (ch == quote) quote = '\0';
        } else if (ch == '\'' || ch == '"') {
            quote = ch;
        } else if (ch == '>') {
            return {name, length, closing};
        }
    }
    return {name, 0, closing};
}

char entity(const char*& input)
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
    char value = '?';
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
    Text(char* out, size_t capacity) : out_(out), capacity_(capacity) { *out_ = '\0'; }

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

void readHtml(const char* input, ReaderWeb::Page& page)
{
    Text title(page.title, sizeof(page.title));
    Text body(page.text, sizeof(page.text));
    bool head = false;
    bool inTitle = false;
    constexpr const char* Hidden[] = {"script", "style", "nav", "footer", "form",
                                      "iframe", "object", "template", "svg"};

    while (*input) {
        if (*input != '<') {
            const char ch = whitespace(*input) ? *input++ :
                            *input == '&' ? entity(input) : Reader::nextCharacter(input);
            if (!head || inTitle) {
                auto& text = inTitle ? title : body;
                if (whitespace(ch)) text.separate(' ');
                else text.append(ch);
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
    title.finish();
    body.finish();
}
}

namespace ReaderWeb {
namespace {
const char* parseForHosts(const char* input, const char* scheme, const char* const* hosts, size_t hostCount,
                          Address& address)
{
    address.host = nullptr;
    if (strlen(input) >= UrlBytes) return "Address is too long.";

    const char* host = input + strlen(scheme);
    const char* path = host + strcspn(host, "/?#");
    const char* approved = nullptr;
    for (size_t i = 0; i < hostCount; ++i) {
        const auto* candidate = hosts[i];
        if (strlen(candidate) == static_cast<size_t>(path - host) && startsWith(host, candidate)) {
            approved = candidate;
            break;
        }
    }
    if (!approved) return "Domain is not approved.";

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
    snprintf(address.url, sizeof(address.url), "%s%s%s%.*s", scheme, approved,
             *path == '/' ? "" : "/", static_cast<int>(end - path), path);
    address.host = approved;
    return nullptr;
}
}

const char* parseAddress(const char* input, Address& address)
{
    if (!startsWith(input, Scheme)) return "Enter an HTTPS address.";
    return parseForHosts(input, Scheme, Hosts, sizeof(Hosts) / sizeof(*Hosts), address);
}

const char* parseGeminiAddress(const char* input, const char* capsule, Address& address)
{
    if (!startsWith(input, GeminiScheme)) return "Enter a Gemini address.";
    if (!capsule || !*capsule) return "Set a capsule and pin in Web.";
    return parseForHosts(input, GeminiScheme, &capsule, 1, address);
}

const char* fetch(const Address& address, const std::atomic<bool>& cancelled, Page& page)
{
    using ReaderHttp::Type;
    if (!address.host) return "Domain is not approved.";
    if (strcmp(address.host, Wiki::EnglishHost) == 0) {
        const char* path = address.url + sizeof(Scheme) - 1 + sizeof(Wiki::EnglishHost) - 1;
        if (strncmp(path, ArticlePath, sizeof(ArticlePath) - 1) == 0 &&
            path[sizeof(ArticlePath) - 1] && !strchr(path, '?')) {
            return readEnglishArticle(path + sizeof(ArticlePath) - 1, cancelled, page);
        }
    }
    ReaderHttp::Response response;
    if (const auto error = ReaderHttp::get(address.url, "text/plain, text/html, application/xhtml+xml",
                                           MaxBody, cancelled, response)) return error;
    if (memchr(response.body.get(), '\0', response.length)) return "Unsupported text encoding.";

    page.host = address.host;
    page.title[0] = '\0';
    if (response.type == Type::Html) {
        readHtml(response.body.get(), page);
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
