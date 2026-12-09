#include "epub_book.h"

#include <algorithm>
#include <string.h>
#include <tinyxml2.h>

#include "reader_pages.h"

namespace {
using Epub::Result;
using tinyxml2::XMLDocument;
using tinyxml2::XMLElement;
using tinyxml2::XMLNode;
constexpr size_t MaxChapter = 256 * 1024;
constexpr size_t MaxPath = 384;

bool boundedMarkup(const char* text, size_t length)
{
    if (memchr(text, '\0', length)) return false;
    unsigned depth = 0;
    unsigned tags = 0;
    while ((text = strchr(text, '<'))) {
        const char* marker = nullptr;
        if (strncmp(text, "<!--", 4) == 0) marker = "-->";
        if (strncmp(text, "<![CDATA[", 9) == 0) marker = "]]>";
        if (strncmp(text, "<?", 2) == 0) marker = "?>";
        if (marker) {
            text = strstr(text + 2, marker);
            if (!text) return false;
            text += strlen(marker);
            continue;
        }
        const bool declaration = text[1] == '!';
        const bool closing = text[1] == '/';
        char quote = '\0';
        const char* end = text + 1;
        for (; *end; ++end) {
            if (quote) {
                if (*end == quote) quote = '\0';
            } else if (*end == '\'' || *end == '"') {
                quote = *end;
            } else if (*end == '>') {
                break;
            } else if (*end == '<' || (declaration && *end == '[')) {
                return false;
            }
        }
        if (!*end || ++tags > 8192) return false;
        if (closing) {
            if (!depth) return false;
            --depth;
        } else if (!declaration && end[-1] != '/' && ++depth > 32) {
            return false;
        }
        text = end + 1;
    }
    return depth == 0;
}

const char* localName(const XMLElement* element)
{
    const char* name = element->Name();
    const char* prefix = strrchr(name, ':');
    return prefix ? prefix + 1 : name;
}

bool named(const XMLElement* element, const char* name)
{
    return element && strcmp(localName(element), name) == 0;
}

const XMLElement* child(const XMLElement* parent, const char* name)
{
    for (auto item = parent ? parent->FirstChildElement() : nullptr; item; item = item->NextSiblingElement()) {
        if (named(item, name)) return item;
    }
    return nullptr;
}

int hexDigit(unsigned char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    ch |= 0x20;
    return ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
}

bool resolve(const char* base, const char* href, char (&output)[MaxPath])
{
    if (!href || !*href || *href == '/') return false;
    char path[MaxPath];
    const char* slash = strrchr(base, '/');
    size_t size = slash ? slash - base + 1 : 0;
    memcpy(path, base, size);
    while (*href && *href != '#') {
        unsigned char ch = *href++;
        if (ch == '%') {
            if (!href[0] || !href[1]) return false;
            const int high = hexDigit(href[0]);
            const int low = hexDigit(href[1]);
            if (high < 0 || low < 0) return false;
            ch = high * 16 + low;
            href += 2;
        }
        if (ch < ' ' || ch == ':' || ch == '\\' || ch == '?' || size + 1 >= sizeof(path)) return false;
        path[size++] = ch;
    }
    path[size] = '\0';
    size_t written = 0;
    for (const char* segment = path; *segment;) {
        const char* end = strchr(segment, '/');
        const size_t length = end ? static_cast<size_t>(end - segment) : strlen(segment);
        if (length == 2 && memcmp(segment, "..", 2) == 0) {
            if (!written) return false;
            do { --written; } while (written && output[written] != '/');
        } else if (length && !(length == 1 && *segment == '.')) {
            if (written) output[written++] = '/';
            memcpy(output + written, segment, length);
            written += length;
        }
        if (!end) break;
        segment = end + 1;
    }
    output[written] = '\0';
    return written != 0;
}

Result parse(Epub::Archive& archive, uint32_t entry, size_t limit, XMLDocument& document, size_t& length)
{
    std::unique_ptr<char[]> buffer;
    const auto result = archive.read(entry, limit, buffer, length);
    if (result != Result::Ok) return result;
    return boundedMarkup(buffer.get(), length) && document.Parse(buffer.get(), length) == tinyxml2::XML_SUCCESS ?
           Result::Ok : Result::Invalid;
}

struct Text {
    char* out;
    size_t size;
    size_t used = 0;
    unsigned breaks = 0;
    bool space = false;

    Text(char* out, size_t size) : out(out), size(size) {}

    void paragraph(unsigned count) { breaks = std::max(breaks, count); }

    void append(const char* input)
    {
        while (*input && used < size) {
            char ch;
            if (strncmp(input, "\xc2\xa0", 2) == 0) {
                input += 2;
                ch = ' ';
            } else {
                ch = Reader::nextCharacter(input);
            }
            if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
                space = true;
                continue;
            }
            if (used && breaks) {
                while (breaks && used < size) {
                    out[used++] = '\n';
                    --breaks;
                }
            } else if (used && space) {
                out[used++] = ' ';
            }
            breaks = 0;
            space = false;
            if (used < size) out[used++] = ch;
        }
    }
};

void flatten(const XMLNode* node, Text& text)
{
    if (const auto* value = node->ToText()) {
        text.append(value->Value());
        return;
    }
    const auto* element = node->ToElement();
    if (!element) return;
    const char* name = localName(element);
    for (const auto* ignored : {"script", "style", "svg", "math", "object", "iframe", "head", "template"}) {
        if (strcmp(name, ignored) == 0) return;
    }
    if (strcmp(name, "br") == 0) {
        text.paragraph(1);
        return;
    }
    unsigned spacing = 0;
    for (const auto* block : {"p", "div", "section", "article", "blockquote", "pre", "hr", "h1", "h2", "h3", "h4", "h5", "h6"}) {
        if (strcmp(name, block) == 0) spacing = 2;
    }
    if (strcmp(name, "li") == 0 || strcmp(name, "tr") == 0) spacing = 1;
    if (spacing) text.paragraph(spacing);
    for (auto item = node->FirstChild(); item; item = item->NextSibling()) flatten(item, text);
    if (spacing) text.paragraph(spacing);
    if (strcmp(name, "td") == 0 || strcmp(name, "th") == 0) text.space = true;
}
}

namespace Epub {
Result Book::open(const char* path)
{
    close();
    auto result = archive_.open(path);
    if (result == Result::Ok) result = readPackage();
    if (result != Result::Ok) close();
    return result;
}

void Book::close()
{
    text_.reset();
    chapterCount_ = 0;
    title_[0] = '\0';
    archive_.close();
}

Result Book::readPackage()
{
    std::unique_ptr<char[]> mime;
    size_t length = 0;
    constexpr char Format[] = "application/epub+zip";
    auto result = archive_.read(archive_.find("mimetype"), sizeof(Format) - 1, mime, length);
    if (result != Result::Ok) return result;
    if (length != sizeof(Format) - 1 || memcmp(mime.get(), Format, length) != 0) return Result::Invalid;
    if (archive_.find("META-INF/encryption.xml") != Archive::Missing ||
        archive_.find("META-INF/rights.xml") != Archive::Missing) return Result::Protected;

    char packagePath[MaxPath];
    {
        XMLDocument container;
        result = parse(archive_, archive_.find("META-INF/container.xml"), 16 * 1024, container, length);
        if (result != Result::Ok) return result;
        const auto* root = container.RootElement();
        const auto* package = child(child(root, "rootfiles"), "rootfile");
        if (!named(root, "container") || !package || !resolve("", package->Attribute("full-path"), packagePath)) {
            return Result::Invalid;
        }
    }
    XMLDocument document;
    result = parse(archive_, archive_.find(packagePath), 128 * 1024, document, length);
    if (result != Result::Ok) return result;
    const auto* root = document.RootElement();
    const auto* manifest = child(root, "manifest");
    const auto* spine = child(root, "spine");
    if (!named(root, "package") || !manifest || !spine) return Result::Invalid;
    const auto* metadata = child(root, "metadata");
    for (auto item = metadata ? metadata->FirstChildElement("meta") : nullptr; item; item = item->NextSiblingElement("meta")) {
        if (item->Attribute("property", "rendition:layout") && item->GetText() &&
            strcmp(item->GetText(), "pre-paginated") == 0) return Result::Unsupported;
    }
    const auto* title = child(metadata, "title");
    Reader::displayText(title && title->GetText() ? title->GetText() : "EPUB", title_, sizeof(title_));

    for (auto item = spine->FirstChildElement(); item; item = item->NextSiblingElement()) {
        if (!named(item, "itemref") || item->Attribute("linear", "no")) continue;
        const char* id = item->Attribute("idref");
        if (!id) return Result::Invalid;
        auto entry = manifest->FirstChildElement();
        while (entry && (!named(entry, "item") || !entry->Attribute("id", id))) {
            entry = entry->NextSiblingElement();
        }
        if (!entry) return Result::Invalid;
        if (!entry->Attribute("media-type", "application/xhtml+xml")) return Result::Unsupported;
        char chapterPath[MaxPath];
        if (!resolve(packagePath, entry->Attribute("href"), chapterPath)) return Result::Invalid;
        const auto offset = archive_.find(chapterPath);
        if (offset == Archive::Missing) return Result::Invalid;
        if (chapterCount_ == MaxChapters) return Result::TooLarge;
        chapters_[chapterCount_++] = offset;
    }
    return chapterCount_ ? Result::Ok : Result::NoText;
}

Result Book::loadChapter(unsigned index)
{
    if (index >= chapterCount_) return Result::Invalid;
    XMLDocument chapter;
    size_t length = 0;
    const auto result = parse(archive_, chapters_[index], MaxChapter, chapter, length);
    if (result != Result::Ok) return result;
    const auto* root = chapter.RootElement();
    const auto* body = child(root, "body");
    if (!named(root, "html") || !body) return Result::Invalid;
    std::unique_ptr<char[]> content(new (std::nothrow) char[length + 1]);
    if (!content) return Result::NoMemory;
    Text text(content.get(), length);
    flatten(body, text);
    if (!text.used) return Result::NoText;
    content[text.used] = '\0';
    text_ = std::move(content);
    return Result::Ok;
}

const char* message(Result result)
{
    switch (result) {
    case Result::Ok: return "";
    case Result::IoError: return "Could not read EPUB from card.";
    case Result::Invalid: return "Invalid or damaged EPUB.";
    case Result::Unsupported: return "Unsupported EPUB layout or format.";
    case Result::Protected: return "Encrypted EPUB is unsupported.";
    case Result::TooLarge: return "EPUB or chapter is too large.";
    case Result::NoMemory: return "Not enough memory to read EPUB.";
    case Result::NoText: return "No readable text in this EPUB.";
    }
    return "Could not open EPUB.";
}
}
