#include "web_reader.h"

#include <Arduino.h>
#include <WiFi.h>
#include <algorithm>

#include "device_clock.h"
#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr const char* Bookmarks[] = {"EPUB", u8"Elektronická kniha", u8"Elektronický papír"};
constexpr unsigned BookmarkCount = sizeof(Bookmarks) / sizeof(Bookmarks[0]);
constexpr Ui::Rect Back{12, 267, 42, 30};
constexpr Ui::Rect Previous{61, 267, 48, 30};
constexpr Ui::Rect Next{116, 267, 48, 30};
constexpr Ui::Rect Links{171, 267, 57, 30};
constexpr Ui::Rect Find{171, 267, 57, 30};
constexpr Ui::Rect Url{104, 267, 59, 30};
constexpr Ui::Rect AddressPrefix{12, 125, 216, 26};
constexpr Ui::Rect CapsuleSetup{60, 267, 100, 30};
constexpr Ui::Rect ClearCapsule{126, 202, 102, 28};

Ui::Rect itemRow(unsigned row)
{
    return {12, 73 + static_cast<int>(row) * 29, 216, 26};
}

void printTitle(Adafruit_GFX& display, const char* raw, size_t width)
{
    char text[Wiki::TitleBytes];
    Reader::displayText(raw, text, sizeof(text));
    if (strlen(text) > width) {
        memcpy(text + width - 3, "...", 4);
    }
    display.print(text);
}
}

void WebReader::open(Mode mode)
{
    mode_ = mode;
    view_ = mode == Mode::Gemini ? View::GeminiHome : View::Bookmarks;
    historyCount_ = selected_ = 0;
    query_[0] = '\0';
    address_.reset();
    if (mode == Mode::Gemini) Gemini::load(capsule_);
    notice_ = "";
    redraw_ = true;
}

void WebReader::close()
{
    if (running_) request_.cancelled.store(true);
    address_.reset();
    capsuleInput_.reset();
}

void WebReader::download(void* context)
{
    auto& request = *static_cast<Request*>(context);
    switch (request.kind) {
    case RequestKind::Article:
        request.error = Wiki::fetch(request.title, request.cancelled, request.article);
        break;
    case RequestKind::Search:
        request.error = Wiki::search(request.title, request.cancelled, request.results);
        break;
    case RequestKind::Page:
        request.error = ReaderWeb::fetch(request.address, request.cancelled, request.page);
        break;
    case RequestKind::Gemini:
        request.error = Gemini::fetch(request.address, request.capsule, request.cancelled, request.page);
        break;
    }
    request.done.store(true);
    vTaskDelete(nullptr);
}

void WebReader::request(const char* value, RequestKind kind)
{
    redraw_ = true;
    if (running_) {
        notice_ = "Finishing previous request.";
        return;
    }
    if (kind == RequestKind::Page || kind == RequestKind::Gemini) {
        if (kind == RequestKind::Gemini) request_.capsule = capsule_;
        const char* error = kind == RequestKind::Gemini ?
            ReaderWeb::parseGeminiAddress(value, request_.capsule.host, request_.address) :
            ReaderWeb::parseAddress(value, request_.address);
        if (error) {
            notice_ = error;
            Serial.printf("%s | URL rejected | %s\n", appName(), error);
            return;
        }
    } else {
        strlcpy(request_.title, value, sizeof(request_.title));
    }
    if (WiFi.status() != WL_CONNECTED) {
        notice_ = "Connect to Wi-Fi to read.";
        return;
    }
    if (DeviceClock::reading().source == DeviceClock::Source::Unsynced) {
        notice_ = "Set date/time or sync the clock.";
        return;
    }
    request_.kind = kind;
    request_.cancelled.store(false);
    request_.done.store(false);
    running_ = xTaskCreate(download, "web-reader", 10240, &request_, 1, nullptr) == pdPASS;
    notice_ = running_ ? (kind == RequestKind::Search ? "Searching..." : "Loading...") :
                         "Could not start request.";
}

void WebReader::update()
{
    if (!running_ || !request_.done.load()) return;
    running_ = false;
    if (request_.cancelled.load()) return;
    redraw_ = true;
    if (request_.error) {
        notice_ = request_.error;
        if (request_.kind == RequestKind::Page || request_.kind == RequestKind::Gemini) {
            Serial.printf("%s | Page refused | %s\n", appName(), notice_);
        }
        return;
    }
    if (request_.kind == RequestKind::Page || request_.kind == RequestKind::Gemini) {
        pages_.reset(request_.page.text);
        view_ = View::Page;
        notice_ = "";
        Serial.printf("%s | Page ready | Host: %s | Pages: %u\n", appName(), request_.page.host, pages_.count());
        return;
    }
    if (request_.kind == RequestKind::Search) {
        results_ = request_.results;
        view_ = View::Results;
        selected_ = 0;
        notice_ = results_.count ? "" : "No matching articles.";
        Serial.printf("Web | Search results | Items: %u\n", results_.count);
        return;
    }
    if (view_ == View::Links) {
        if (historyCount_ == HistorySize) {
            std::move(history_ + 1, history_ + HistorySize, history_);
            --historyCount_;
        }
        history_[historyCount_++] = {article_, pages_.page()};
    } else {
        articleOrigin_ = view_;
        originSelection_ = selected_;
    }
    article_ = request_.article;
    prepareArticle();
    Serial.printf("Web | Article ready | Pages: %u | Links: %u\n", pages_.count(), article_.linkCount);
}

void WebReader::startSearch()
{
    searchOrigin_ = view_;
    view_ = View::Search;
    notice_ = "";
    redraw_ = true;
}

void WebReader::startAddress()
{
    if (mode_ == Mode::Gemini && !*capsule_.host) {
        startCapsule();
        return;
    }
    addressOrigin_ = view_;
    view_ = View::Address;
    address_.resetKeyboard();
    if (mode_ == Mode::Gemini) insertCapsuleAddress();
    notice_ = "";
    redraw_ = true;
}

void WebReader::startCapsule()
{
    view_ = View::CapsuleHost;
    capsuleInput_.reset();
    draftCapsule_ = {};
    notice_ = "";
    redraw_ = true;
}

void WebReader::capsuleKey(char key)
{
    if (view_ == View::CapsuleHost && key == Keypad::Mic && *capsule_.host) {
        if (Gemini::clear()) {
            capsule_ = {};
            capsuleInput_.reset();
            address_.reset();
            view_ = View::GeminiHome;
            notice_ = "Gemini capsule removed.";
            Serial.println("Gemini | Capsule removed");
        } else {
            notice_ = "Could not remove capsule.";
        }
        return;
    }
    if (key != Keypad::Enter) {
        if (capsuleInput_.edit(key)) notice_ = capsuleInput_.overflowed() ? "Value is too long." : "";
        return;
    }
    if (capsuleInput_.overflowed()) return;
    if (view_ == View::CapsuleHost) {
        const char* host = *capsuleInput_.value() ? capsuleInput_.value() : capsule_.host;
        if (!Gemini::normalizeHost(host, draftCapsule_.host)) {
            notice_ = "Enter a hostname or IPv4 address.";
            return;
        }
        view_ = View::CapsulePin;
        capsuleInput_.reset();
        notice_ = "";
    } else if (!Gemini::parsePin(capsuleInput_.value(), draftCapsule_.pin)) {
        notice_ = "Expected 64 hexadecimal digits.";
    } else if (!Gemini::save(draftCapsule_)) {
        notice_ = "Could not save capsule.";
    } else {
        capsule_ = draftCapsule_;
        capsuleInput_.reset();
        address_.reset();
        view_ = View::GeminiHome;
        notice_ = "Gemini capsule saved.";
        Serial.println("Gemini | Capsule saved");
    }
}

void WebReader::insertCapsuleAddress()
{
    char url[Gemini::HostBytes + sizeof(ReaderWeb::GeminiScheme) + 1];
    snprintf(url, sizeof(url), "%s%s/", ReaderWeb::GeminiScheme, capsule_.host);
    address_.insertPrefix(url);
}

void WebReader::editorKey(char key)
{
    redraw_ = true;
    if (editingCapsule()) {
        capsuleKey(key);
        return;
    }
    if (view_ == View::Address) {
        if (key == Keypad::Enter && !address_.overflowed()) {
            request(address_.value(), mode_ == Mode::Gemini ? RequestKind::Gemini : RequestKind::Page);
        } else if (address_.edit(key) || key == Keypad::Enter) {
            notice_ = address_.overflowed() ? "Address is too long." : "";
        }
        return;
    }
    const size_t length = strlen(query_);
    if (key == Keypad::Enter) {
        if (length) request(query_, RequestKind::Search);
        else notice_ = "Enter a title to search.";
    } else if (key == Keypad::Delete && length) {
        query_[length - 1] = '\0';
        notice_ = "";
    } else if (key >= ' ' && key <= '~' && key != '|' && (key != ' ' || length) &&
               length + 1 < sizeof(query_)) {
        query_[length] = key;
        query_[length + 1] = '\0';
        notice_ = "";
    }
}

void WebReader::prepareArticle(unsigned page)
{
    pages_.reset(article_.text, MaxLines);
    pages_.goTo(page);
    view_ = View::Article;
    notice_ = "";
    selected_ = 0;
    redraw_ = true;
}

void WebReader::showLinks()
{
    if (article_.linkCount) {
        view_ = View::Links;
        notice_ = "";
        selected_ = 0;
        redraw_ = true;
    }
}

bool WebReader::back()
{
    if (running_ && !request_.cancelled.exchange(true)) {
        notice_ = "Request cancelled.";
    } else if (view_ == View::Search) {
        view_ = searchOrigin_;
        notice_ = "";
    } else if (view_ == View::Page) {
        view_ = View::Address;
        notice_ = "";
    } else if (view_ == View::Address) {
        view_ = addressOrigin_;
        notice_ = "";
    } else if (editingCapsule()) {
        capsuleInput_.reset();
        if (view_ == View::CapsulePin) {
            view_ = View::CapsuleHost;
            capsuleInput_.insertPrefix(draftCapsule_.host);
        } else {
            view_ = View::GeminiHome;
        }
        notice_ = "";
    } else if (view_ == View::Results) {
        view_ = View::Bookmarks;
        selected_ = 0;
        notice_ = "";
    } else if (view_ == View::Links) {
        view_ = View::Article;
        notice_ = "";
    } else if (view_ == View::Article) {
        if (historyCount_) {
            const auto& previous = history_[--historyCount_];
            article_ = previous.article;
            prepareArticle(previous.page);
        } else {
            view_ = articleOrigin_;
            selected_ = originSelection_;
            notice_ = "";
        }
    } else {
        return true;
    }
    redraw_ = true;
    return false;
}

unsigned WebReader::itemCount() const
{
    if (view_ == View::Results) return results_.count;
    return view_ == View::Bookmarks ? BookmarkCount : article_.linkCount;
}

const char* WebReader::itemTitle(unsigned index) const
{
    if (view_ == View::Results) return results_.titles[index];
    return view_ == View::Bookmarks ? Bookmarks[index] : article_.links[index];
}

bool WebReader::handleKey(char key)
{
    if (editing()) {
        if (key == Keypad::Alt || key == 27) return back();
        if (!running_ || request_.cancelled.load()) editorKey(key);
        return false;
    }
    if (key == Keypad::Delete) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (view_ == View::Article || view_ == View::Page) {
        if (key == 'q' && pages_.page() > 0) {
            pages_.goTo(pages_.page() - 1);
        } else if (key == 'p' && pages_.page() + 1 < pages_.count()) {
            pages_.goTo(pages_.page() + 1);
        } else if (view_ == View::Article && (key == 'l' || key == Keypad::Enter)) {
            showLinks();
        } else {
            return false;
        }
    } else if (view_ == View::GeminiHome) {
        if (key == 'g') startCapsule();
        if (key == 'u' || key == Keypad::Enter) startAddress();
    } else if (key == 'f' && (view_ == View::Bookmarks || view_ == View::Results)) {
        startSearch();
    } else if (key == 'u' && (view_ == View::Bookmarks || view_ == View::Results)) {
        startAddress();
    } else if (key == 'w' && selected_ > 0) {
        --selected_;
    } else if (key == 's' && selected_ + 1 < itemCount()) {
        ++selected_;
    } else if (key == Keypad::Enter && selected_ < itemCount()) {
        request(itemTitle(selected_));
    } else {
        return false;
    }
    redraw_ = true;
    return false;
}

bool WebReader::handleKeyboard(Keypad::Key key, bool shifted)
{
    if (editingCapsule() && key.normal != Keypad::Alt) return handleKey(capsuleInput_.keyboard(key, shifted));
    if (view_ != View::Address || key.normal == Keypad::Alt) return handleKey(key.normal);
    if (running_ && !request_.cancelled.load()) return false;
    return handleKey(address_.keyboard(key, shifted));
}

bool WebReader::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (editing()) {
        if (Find.contains(x, y)) editorKey(Keypad::Enter);
        if (view_ == View::CapsuleHost && ClearCapsule.contains(x, y)) editorKey(Keypad::Mic);
        if (view_ == View::Address && !*address_.value() && AddressPrefix.contains(x, y)) {
            if (mode_ == Mode::Gemini) insertCapsuleAddress();
            else address_.insertPrefix();
            notice_ = "";
            redraw_ = true;
        }
    } else if (view_ == View::Article || view_ == View::Page) {
        if (Previous.contains(x, y)) return handleKey('q');
        if (Next.contains(x, y)) return handleKey('p');
        if (Links.contains(x, y)) return handleKey('l');
    } else if (view_ == View::GeminiHome) {
        if (CapsuleSetup.contains(x, y)) startCapsule();
        if (Find.contains(x, y)) startAddress();
    } else if (Find.contains(x, y) && (view_ == View::Bookmarks || view_ == View::Results)) {
        startSearch();
    } else if (Url.contains(x, y) && (view_ == View::Bookmarks || view_ == View::Results)) {
        startAddress();
    } else {
        for (unsigned i = 0; i < itemCount(); ++i) {
            if (itemRow(i).contains(x, y)) {
                selected_ = i;
                request(itemTitle(i));
                break;
            }
        }
    }
    return false;
}

void WebReader::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (view_ == View::GeminiHome) {
        display.setCursor(12, 57);
        display.print(*capsule_.host ? "Saved capsule" : "Set a capsule and certificate pin.");
        if (*capsule_.host) {
            display.drawRect(12, 74, 216, 30, GxEPD_BLACK);
            display.setCursor(18, 85);
            printTitle(display, capsule_.host, 33);
            Ui::button(display, Find, "U URL");
        }
        display.setCursor(12, 251);
        display.print(notice_);
        Ui::button(display, Back, "Back");
        Ui::button(display, CapsuleSetup, "G Setup");
        return;
    }
    display.setCursor(12, 48);
    if (view_ == View::Page) printTitle(display, request_.page.host, 35);
    else if (editingCapsule()) display.print("Gemini setup");
    else if (view_ != View::Address || mode_ == Mode::Web) {
        display.print(view_ == View::Address ? "Web reader" : Wiki::Host);
    }
    display.setCursor(12, 62);
    if (view_ == View::Article || view_ == View::Page) {
        printTitle(display, view_ == View::Page ? request_.page.title : article_.title, 34);
        Reader::Pages::Lines lines;
        const unsigned count = pages_.read(lines);
        for (unsigned i = 0; i < count; ++i) {
            display.setCursor(12, 82 + static_cast<int>(i) * 10);
            display.print(lines[i]);
        }
        char position[14];
        snprintf(position, sizeof(position), "%u / %u", pages_.page() + 1, pages_.count());
        display.setCursor(12, 247);
        display.print(position);
        if (pages_.page()) Ui::button(display, Previous, "Prev");
        if (pages_.page() + 1 < pages_.count()) Ui::button(display, Next, "Next");
        if (view_ == View::Article && article_.linkCount) Ui::button(display, Links, "Links");
    } else if (editingCapsule()) {
        const bool pin = view_ == View::CapsulePin;
        display.print(pin ? "Verified SHA-256 certificate pin" : "Capsule hostname");
        display.drawRect(12, 81, 216, pin ? 49 : 32, GxEPD_BLACK);
        const char* value = capsuleInput_.value();
        if (pin) {
            const size_t length = strlen(value);
            for (size_t offset = 0; offset < length && offset < 102; offset += 34) {
                display.setCursor(18, 88 + (offset / 34) * 13);
                for (size_t i = offset; i < length && i < offset + 34; ++i) display.write(value[i]);
            }
        } else {
            display.setCursor(18, 93);
            const size_t length = strlen(value);
            printTitle(display, value + (length > 34 ? length - 34 : 0), 34);
            if (*capsule_.host) {
                display.setCursor(12, 123);
                printTitle(display, capsule_.host, 35);
                display.setCursor(12, 137);
                display.print("Enter keeps the saved host.");
            }
        }
        display.setCursor(12, 171);
        display.print(capsuleInput_.modeLabel());
        display.setCursor(12, 187);
        display.print(pin ? "Use a previously verified pin." : "Shift: numbers and punctuation");
        if (!pin && *capsule_.host) Ui::button(display, ClearCapsule, "Clear pin");
        display.setCursor(12, 251);
        display.print(notice_);
        Ui::button(display, Find, pin ? "Save" : "Next");
    } else if (editing()) {
        const bool url = view_ == View::Address;
        display.print(url ? (mode_ == Mode::Gemini ? "Enter a Gemini address" : "Enter an HTTPS address")
                          : "Search by article title");
        display.drawRect(12, 81, 216, 32, GxEPD_BLACK);
        display.setCursor(18, 93);
        const char* value = url ? address_.value() : query_;
        const size_t length = strlen(value);
        display.print(value + (length > 34 ? length - 34 : 0));
        if (url) {
            if (!length) Ui::button(display, AddressPrefix, mode_ == Mode::Gemini ? "Insert capsule address" : "https://");
            display.setCursor(12, 162);
            display.print("Shift: numbers and punctuation");
            display.setCursor(12, 176);
            display.print(address_.modeLabel());
            if (mode_ == Mode::Web) {
                display.setCursor(12, 200);
                display.print("example.com");
                display.setCursor(12, 214);
                display.print("www.iana.org");
                display.setCursor(12, 228);
                display.print("www.rfc-editor.org");
                display.setCursor(12, 242);
                display.print(Wiki::EnglishHost);
            }
        }
        display.setCursor(12, url ? 254 : 251);
        display.print(notice_);
        if (!running_ || request_.cancelled.load()) Ui::button(display, Find, url ? "Open" : "Find");
    } else {
        display.print(view_ == View::Links ? "Related articles" :
                      view_ == View::Results ? "Search results" : "Choose an article");
        for (unsigned i = 0; i < itemCount(); ++i) {
            const auto row = itemRow(i);
            display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
            if (i == selected_) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
            display.setCursor(row.x + 10, row.y + 9);
            printTitle(display, itemTitle(i), 33);
        }
        display.setCursor(12, 251);
        display.print(notice_);
        if ((view_ == View::Bookmarks || view_ == View::Results) && (!running_ || request_.cancelled.load())) {
            Ui::button(display, Url, "U URL");
            Ui::button(display, Find, "Find");
        }
    }
    Ui::button(display, Back, running_ && !request_.cancelled.load() ? "Cancel" : "Back");
    display.setCursor(12, 307);
    display.print(view_ == View::Article ? "Q/P Pages  Enter Links  Del Back" :
                  view_ == View::Page ? "Q/P Pages  Del Back" :
                  view_ == View::Address ? "Enter Open  Alt Back" :
                  editingCapsule() ? "Enter Continue  Alt Back" :
                  editing() ? "Enter Search  Alt Back" : "W/S Select  Enter Open  Del Back");
}

bool WebReader::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

void WebReader::printStatus() const
{
    if (view_ == View::Article) {
        Serial.printf("Web | Article | Page: %u/%u\n", pages_.page() + 1, pages_.count());
    } else if (view_ == View::Page) {
        Serial.printf("%s | Page | Host: %s | Page: %u/%u\n",
                      appName(), request_.page.host, pages_.page() + 1, pages_.count());
    } else if (view_ == View::GeminiHome) {
        Serial.printf("Gemini | Home | Capsule: %s\n", *capsule_.host ? "configured" : "not set");
    } else {
        Serial.printf("Web | %s | Items: %u | %s\n", view_ == View::Links ? "Links" :
                      view_ == View::Results ? "Results" : "Bookmarks",
                      itemCount(), notice_);
    }
}
