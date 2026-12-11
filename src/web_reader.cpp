#include "web_reader.h"

#include <Arduino.h>
#include <WiFi.h>
#include <algorithm>
#include <new>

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
constexpr Ui::Rect ResetAddress{61, 267, 100, 30};
constexpr Ui::Rect CapsuleSetup{60, 267, 100, 30};
constexpr Ui::Rect ClearCapsule{126, 202, 102, 28};
constexpr Ui::Rect SavedPages{12, 218, 112, 26};
constexpr Ui::Rect DomainsButton{130, 218, 98, 26};
constexpr Ui::Rect GeminiBookmarksButton{130, 218, 98, 26};
constexpr Ui::Rect ConfirmDomain{149, 267, 79, 30};
constexpr Ui::Rect SavePage{137, 241, 91, 24};
constexpr Ui::Rect BookmarkPage{70, 241, 61, 24};
constexpr Ui::Rect UseCapsule{12, 150, 128, 26};
constexpr Ui::Rect DeletePage{171, 267, 57, 30};
constexpr Ui::Rect RefreshCard{12, 222, 90, 24};
constexpr unsigned OfflineRows = 5;
using ReaderWeb::HttpsScheme;

const char* offlineNotice(ReaderOffline::Result result, const char* success)
{
    switch (result) {
    case ReaderOffline::Result::Ok: return success;
    case ReaderOffline::Result::NoCard: return "Insert a microSD card.";
    case ReaderOffline::Result::Full: return "Saved pages full. Delete a copy.";
    case ReaderOffline::Result::Error: return "Could not read or write page.";
    }
    return "";
}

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

void drawHost(Adafruit_GFX& display, const char* host, int height)
{
    display.drawRect(12, 68, 216, height, GxEPD_BLACK);
    constexpr size_t columns = 34;
    for (size_t i = 0, length = strlen(host); i < length; i += columns) {
        display.setCursor(18, 79 + (i / columns) * 12);
        for (size_t j = i; j < std::min(i + columns, length); ++j) display.write(host[j]);
    }
}
}

void WebReader::open(Mode mode)
{
    mode_ = mode;
    view_ = mode == Mode::Gemini ? View::GeminiHome : View::Bookmarks;
    historyCount_ = selected_ = 0;
    query_[0] = '\0';
    address_.reset();
    offlinePage_.reset();
    notice_ = "";
    if (mode == Mode::Gemini) {
        trustStoreReady_ = trustedCapsules_.load();
        geminiBookmarks_.load();
        if (!trustStoreReady_) notice_ = "Could not read saved capsule pins.";
    } else {
        domains_.load();
    }
    redraw_ = true;
}

void WebReader::close()
{
    if (running_) request_.cancelled.store(true);
    address_.reset();
    capsuleInput_.reset();
    offlinePage_.reset();
    livePage_.reset();
    while (pageHistoryCount_) pageHistory_[--pageHistoryCount_].content.reset();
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
        request.error = ReaderWeb::fetch(request.address, request.cancelled, *request.page);
        break;
    case RequestKind::Gemini:
        request.error = Gemini::fetch(request.address, request.capsule, request.cancelled, *request.page,
                                      request.certificateChanged);
        break;
    case RequestKind::ProbeCapsule:
        request.error = Gemini::probe(request.address.host, request.cancelled, request.capsule);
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
        const char* error = kind == RequestKind::Gemini ?
            ReaderWeb::parseGeminiAddress(value, request_.address) :
            ReaderWeb::parseHttpsAddress(value, request_.address);
        if (error) {
            notice_ = error;
            Serial.printf("%s | URL rejected | %s\n", appName(), error);
            return;
        }
        if (kind == RequestKind::Gemini) {
            if (!trustStoreReady_) {
                notice_ = "Could not read saved capsule pins.";
                return;
            }
            if (const auto* saved = trustedCapsules_.find(request_.address.host)) {
                request_.capsule = *saved;
            } else if (trustedCapsules_.full()) {
                notice_ = "Pin list full. Use Advanced.";
                return;
            } else {
                kind = RequestKind::ProbeCapsule;
            }
        }
        if (kind == RequestKind::Page && !domains_.approved(request_.address.host)) {
            if (domains_.count() == WebDomains::Capacity) {
                notice_ = "Domain list full. Remove one.";
                return;
            }
            approvalOrigin_ = view_;
            view_ = View::ApproveDomain;
            notice_ = "";
            Serial.println("Web | Domain approval required");
            return;
        }
    } else {
        strlcpy(request_.title, value, sizeof(request_.title));
    }
    startRequest(kind);
}

void WebReader::startRequest(RequestKind kind)
{
    redraw_ = true;
    if (WiFi.status() != WL_CONNECTED) {
        notice_ = "Connect to Wi-Fi to read.";
        return;
    }
    if (DeviceClock::reading().source == DeviceClock::Source::Unsynced) {
        notice_ = "Set date/time or sync the clock.";
        return;
    }
    if (kind == RequestKind::Page || kind == RequestKind::Gemini) {
        request_.page.reset(new (std::nothrow) ReaderWeb::Page);
        if (!request_.page) {
            notice_ = "Not enough memory for request.";
            return;
        }
    }
    request_.kind = kind;
    request_.certificateChanged = false;
    request_.cancelled.store(false);
    request_.done.store(false);
    running_ = xTaskCreate(download, "web-reader", 10240, &request_, 1, nullptr) == pdPASS;
    if (!running_) request_.page.reset();
    notice_ = !running_ ? "Could not start request." :
              kind == RequestKind::Search ? "Searching..." :
              kind == RequestKind::ProbeCapsule ? "Checking capsule certificate..." : "Loading...";
}

void WebReader::update()
{
    if (!running_ || !request_.done.load()) return;
    running_ = false;
    if (request_.cancelled.load()) {
        request_.page.reset();
        return;
    }
    redraw_ = true;
    if (request_.error) {
        request_.page.reset();
        notice_ = request_.error;
        if (request_.certificateChanged) {
            approvalOrigin_ = view_;
            view_ = View::ChangedCertificate;
        }
        if (request_.kind == RequestKind::Page || request_.kind == RequestKind::Gemini ||
            request_.kind == RequestKind::ProbeCapsule) {
            Serial.printf("%s | Page refused | %s\n", appName(), notice_);
        }
        return;
    }
    if (request_.kind == RequestKind::ProbeCapsule) {
        approvalOrigin_ = view_;
        view_ = View::TrustCapsule;
        notice_ = "";
        Serial.println("Gemini | Awaiting capsule trust");
        return;
    }
    if (request_.kind == RequestKind::Page || request_.kind == RequestKind::Gemini) {
        if (view_ == View::PageLinks) {
            if (pageHistoryCount_ == HistorySize) {
                std::move(pageHistory_ + 1, pageHistory_ + HistorySize, pageHistory_);
                --pageHistoryCount_;
            }
            pageHistory_[pageHistoryCount_++] = {std::move(livePage_), pages_.page()};
        } else {
            pageOrigin_ = view_;
            pageOriginSelection_ = selected_;
        }
        livePage_ = std::move(request_.page);
        strlcpy(livePage_->url, request_.address.url, sizeof(livePage_->url));
        restorePage(0);
        Serial.printf("%s | Page ready | Host: %s | Pages: %u | Links: %u\n",
                      appName(), pageHostForStatus(), pages_.count(), livePage_->linkCount);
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

void WebReader::restorePage(unsigned page)
{
    pages_.reset(livePage_->text);
    pages_.goTo(page);
    view_ = View::Page;
    notice_ = "";
}

const char* WebReader::pageHostForStatus() const
{
    return mode_ == Mode::Web && !ReaderWeb::builtInHost(livePage_->host) ? "custom HTTPS" : livePage_->host;
}

void WebReader::acceptDomain()
{
    redraw_ = true;
    if (!domains_.add(request_.address.host)) {
        notice_ = "Could not save domain.";
        return;
    }
    Serial.println("Web | Domain approved");
    view_ = approvalOrigin_;
    startRequest(RequestKind::Page);
}

void WebReader::startSearch()
{
    searchOrigin_ = view_;
    view_ = View::Search;
    keyboard_ = Keyboard::Letters;
    uppercase_ = false;
    notice_ = "";
    redraw_ = true;
}

void WebReader::startAddress()
{
    addressOrigin_ = view_;
    view_ = View::Address;
    keyboard_ = Keyboard::Letters;
    uppercase_ = false;
    address_.insertPrefix(mode_ == Mode::Gemini ? ReaderWeb::GeminiScheme : HttpsScheme);
    notice_ = "";
    redraw_ = true;
}

void WebReader::startCapsule()
{
    redraw_ = true;
    if (!trustStoreReady_) {
        notice_ = "Could not read saved capsule pins.";
        return;
    }
    capsuleOrigin_ = view_;
    view_ = View::CapsuleHost;
    capsuleInput_.reset();
    keyboard_ = Keyboard::Letters;
    uppercase_ = false;
    draftCapsule_ = {};
    notice_ = "";
    redraw_ = true;
}

void WebReader::capsuleKey(char key)
{
    const bool forget = view_ == View::CapsuleHost && key == Keypad::Mic;
    if (key != Keypad::Enter && !forget) {
        if (capsuleInput_.edit(key)) notice_ = capsuleInput_.overflowed() ? "Value is too long." : "";
        return;
    }
    if (capsuleInput_.overflowed()) return;
    if (view_ == View::CapsuleHost) {
        const auto* first = trustedCapsules_.first();
        const char* host = capsuleInput_.value();
        if (!*host && first) host = first->host;
        if (!Gemini::normalizeHost(host, draftCapsule_.host)) {
            notice_ = "Enter a hostname or IPv4 address.";
            return;
        }
        if (forget) {
            if (const auto* capsule = trustedCapsules_.find(draftCapsule_.host)) {
                draftCapsule_ = *capsule;
                forgetCapsuleOrigin_ = View::CapsuleHost;
                view_ = View::ForgetCapsule;
                notice_ = "";
            } else {
                notice_ = "No saved pin for this capsule.";
            }
            return;
        }
        view_ = View::CapsulePin;
        capsuleInput_.reset();
        keyboard_ = Keyboard::Letters;
        uppercase_ = false;
        notice_ = "";
    } else if (!Gemini::parsePin(capsuleInput_.value(), draftCapsule_.pin)) {
        notice_ = "Expected 64 hexadecimal digits.";
    } else if (!trustedCapsules_.find(draftCapsule_.host) && trustedCapsules_.full()) {
        notice_ = "Pin list full. Forget a pin.";
    } else if (!trustedCapsules_.save(draftCapsule_)) {
        notice_ = "Could not save capsule.";
    } else {
        capsuleInput_.reset();
        address_.reset();
        view_ = capsuleOrigin_;
        notice_ = "Gemini capsule saved.";
        Serial.println("Gemini | Capsule saved");
    }
}

void WebReader::acceptCapsule()
{
    redraw_ = true;
    if (!trustedCapsules_.save(request_.capsule)) {
        notice_ = "Could not save capsule pin.";
        return;
    }
    Serial.println("Gemini | Capsule trust saved");
    view_ = approvalOrigin_;
    startRequest(RequestKind::Gemini);
}

void WebReader::forgetCapsule()
{
    redraw_ = true;
    if (!trustedCapsules_.remove(draftCapsule_.host)) {
        notice_ = "Could not remove capsule pin.";
        return;
    }
    capsuleInput_.reset();
    view_ = forgetCapsuleOrigin_ == View::TrustedCapsules ? View::TrustedCapsules : capsuleOrigin_;
    const unsigned count = trustedCapsules_.count();
    selected_ = count ? std::min(selected_, count - 1) : 0;
    notice_ = "Gemini capsule pin removed.";
    Serial.println("Gemini | Capsule removed");
}

void WebReader::saveBookmark()
{
    switch (geminiBookmarks_.add(livePage_->url, livePage_->title)) {
    case Gemini::Bookmarks::Result::Saved: notice_ = "Bookmark saved."; break;
    case Gemini::Bookmarks::Result::AlreadySaved: notice_ = "Already bookmarked."; break;
    case Gemini::Bookmarks::Result::Full: notice_ = "Bookmarks full. Remove one."; break;
    case Gemini::Bookmarks::Result::Error: notice_ = "Could not save bookmark."; break;
    }
}

void WebReader::removeBookmark()
{
    redraw_ = true;
    if (!geminiBookmarks_.remove(selected_)) {
        notice_ = "Could not remove bookmark.";
        return;
    }
    view_ = View::GeminiBookmarks;
    const unsigned count = geminiBookmarks_.count();
    selected_ = count ? std::min(selected_, count - 1) : 0;
    notice_ = "Bookmark removed.";
}

void WebReader::insertCapsuleAddress()
{
    const auto* capsule = trustStoreReady_ ? trustedCapsules_.first() : nullptr;
    if (!capsule) return;
    char url[Gemini::HostBytes + sizeof(ReaderWeb::GeminiScheme) + 1];
    snprintf(url, sizeof(url), "%s%s/", ReaderWeb::GeminiScheme, capsule->host);
    address_.reset();
    address_.insertPrefix(url);
    notice_ = "";
    redraw_ = true;
}

void WebReader::resetAddress()
{
    address_.reset();
    address_.insertPrefix(mode_ == Mode::Gemini ? ReaderWeb::GeminiScheme : HttpsScheme);
    notice_ = "";
    redraw_ = true;
}

const char* WebReader::addressValue() const
{
    const char* value = address_.value();
    const char* scheme = mode_ == Mode::Gemini ? ReaderWeb::GeminiScheme : HttpsScheme;
    const size_t length = strlen(scheme);
    // Accept a complete URL entered after the automatically inserted scheme.
    if (strncmp(value, scheme, length) == 0 && strncmp(value + length, scheme, length) == 0) {
        return value + length;
    }
    return value;
}

char WebReader::editorCharacter(Keypad::Key key, bool shifted) const
{
    if (key.normal < ' ' && !(key.normal == Keypad::Mic && (shifted || keyboard_ != Keyboard::Letters))) {
        return key.normal;
    }
    if (shifted || keyboard_ == Keyboard::Symbols) return key.symbol;
    if (keyboard_ == Keyboard::Extra) return key.extra;
    return uppercase_ && key.normal >= 'a' && key.normal <= 'z' ? key.normal - ('a' - 'A') : key.normal;
}

void WebReader::editorKey(char key)
{
    redraw_ = true;
    if (editingCapsule()) {
        capsuleKey(key);
        return;
    }
    if (view_ == View::Address) {
        if (key == Keypad::Mic) {
            resetAddress();
        } else if (key == Keypad::Enter && !address_.overflowed()) {
            request(addressValue(), mode_ == Mode::Gemini ? RequestKind::Gemini : RequestKind::Page);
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
    const bool isPage = view_ == View::Page;
    if (isPage ? livePage_->linkCount : article_.linkCount) {
        view_ = isPage ? View::PageLinks : View::Links;
        notice_ = "";
        selected_ = 0;
        redraw_ = true;
    }
}

bool WebReader::back()
{
    if (running_ && !request_.cancelled.exchange(true)) {
        notice_ = "Request cancelled.";
    } else if (view_ == View::OfflinePage || view_ == View::OfflineDelete) {
        offlinePage_.reset();
        view_ = View::OfflineList;
        notice_ = "";
    } else if (view_ == View::OfflineList) {
        view_ = mode_ == Mode::Gemini ? View::GeminiHome : View::Bookmarks;
        notice_ = "";
    } else if (view_ == View::Search) {
        view_ = searchOrigin_;
        notice_ = "";
    } else if (view_ == View::ApproveDomain || view_ == View::TrustCapsule || view_ == View::ChangedCertificate) {
        view_ = approvalOrigin_;
        notice_ = "";
    } else if (view_ == View::ForgetCapsule) {
        view_ = forgetCapsuleOrigin_;
        notice_ = "";
    } else if (view_ == View::ForgetDomain) {
        view_ = View::Domains;
        notice_ = "";
    } else if (view_ == View::RemoveBookmark) {
        view_ = View::GeminiBookmarks;
        notice_ = "";
    } else if (view_ == View::GeminiBookmarks || view_ == View::TrustedCapsules) {
        view_ = View::GeminiHome;
        notice_ = "";
    } else if (view_ == View::Domains) {
        view_ = View::Bookmarks;
        selected_ = 0;
        notice_ = "";
    } else if (view_ == View::Page) {
        if (pageHistoryCount_) {
            auto& previous = pageHistory_[--pageHistoryCount_];
            livePage_ = std::move(previous.content);
            restorePage(previous.page);
        } else {
            livePage_.reset();
            view_ = pageOrigin_;
            selected_ = pageOriginSelection_;
            notice_ = "";
        }
    } else if (view_ == View::Address) {
        view_ = addressOrigin_;
        notice_ = "";
    } else if (editingCapsule()) {
        capsuleInput_.reset();
        if (view_ == View::CapsulePin) {
            view_ = View::CapsuleHost;
            capsuleInput_.insertPrefix(draftCapsule_.host);
        } else {
            view_ = capsuleOrigin_;
        }
        notice_ = "";
    } else if (view_ == View::Results) {
        view_ = View::Bookmarks;
        selected_ = 0;
        notice_ = "";
    } else if (view_ == View::Links) {
        view_ = View::Article;
        notice_ = "";
    } else if (view_ == View::PageLinks) {
        view_ = View::Page;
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
    if (view_ == View::PageLinks) return livePage_->linkCount;
    if (view_ == View::GeminiBookmarks) return geminiBookmarks_.count();
    if (view_ == View::TrustedCapsules) return trustStoreReady_ ? trustedCapsules_.count() : 0;
    if (view_ == View::Domains) return domains_.count();
    if (view_ == View::Results) return results_.count;
    return view_ == View::Bookmarks ? BookmarkCount : article_.linkCount;
}

const char* WebReader::itemTitle(unsigned index) const
{
    if (view_ == View::PageLinks) return livePage_->links[index].title;
    if (view_ == View::GeminiBookmarks) return geminiBookmarks_.at(index).title;
    if (view_ == View::TrustedCapsules) return trustedCapsules_.at(index)->host;
    if (view_ == View::Domains) return domains_.name(index);
    if (view_ == View::Results) return results_.titles[index];
    return view_ == View::Bookmarks ? Bookmarks[index] : article_.links[index];
}

unsigned WebReader::firstItem() const
{
    return selected_ / ListRows * ListRows;
}

void WebReader::selectItem()
{
    if (view_ == View::Domains) {
        view_ = View::ForgetDomain;
        notice_ = "";
        redraw_ = true;
    } else if (view_ == View::TrustedCapsules) {
        draftCapsule_ = *trustedCapsules_.at(selected_);
        forgetCapsuleOrigin_ = View::TrustedCapsules;
        view_ = View::ForgetCapsule;
        notice_ = "";
        redraw_ = true;
    } else if (view_ == View::PageLinks) {
        request(livePage_->links[selected_].url, mode_ == Mode::Gemini ? RequestKind::Gemini : RequestKind::Page);
    } else if (view_ == View::GeminiBookmarks) {
        request(geminiBookmarks_.at(selected_).url, RequestKind::Gemini);
    } else {
        request(itemTitle(selected_));
    }
}

bool WebReader::handleKey(char key)
{
    if (key == 27) return back();
    if (editing()) {
        if (key == Keypad::Alt) return back();
        if (!running_ || request_.cancelled.load()) editorKey(key);
        return false;
    }
    if (key == Keypad::Delete) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (view_ == View::RemoveBookmark) {
        if (key == Keypad::Enter) removeBookmark();
        return false;
    }
    if (view_ == View::TrustCapsule || view_ == View::ChangedCertificate || view_ == View::ForgetCapsule) {
        if (view_ == View::TrustCapsule && key == 't') acceptCapsule();
        if (view_ == View::ForgetCapsule && key == Keypad::Enter) forgetCapsule();
        return false;
    }
    if (view_ == View::ApproveDomain) {
        if (key == Keypad::Enter) acceptDomain();
        return false;
    }
    if (view_ == View::ForgetDomain) {
        if (key == Keypad::Enter) {
            if (domains_.remove(selected_)) {
                view_ = View::Domains;
                selected_ = domains_.count() ? std::min(selected_, domains_.count() - 1) : 0;
                notice_ = "Domain removed.";
                Serial.println("Web | Domain removed");
            } else {
                notice_ = "Could not remove domain.";
            }
            redraw_ = true;
        }
        return false;
    }
    if (view_ == View::OfflineList || view_ == View::OfflineDelete) return offlineKey(key);
    if (view_ == View::Article || view_ == View::Page || view_ == View::OfflinePage) {
        if (key == 'q' && pages_.page() > 0) {
            pages_.goTo(pages_.page() - 1);
        } else if (key == 'p' && pages_.page() + 1 < pages_.count()) {
            pages_.goTo(pages_.page() + 1);
        } else if (view_ != View::OfflinePage && (key == 'l' || key == Keypad::Enter)) {
            showLinks();
        } else if (key == 's' && view_ != View::OfflinePage) {
            saveOffline();
        } else if (key == 'b' && view_ == View::Page && mode_ == Mode::Gemini) {
            saveBookmark();
        } else {
            return false;
        }
    } else if (key == 'o' && (view_ == View::Bookmarks || view_ == View::GeminiHome)) {
        offlineSelected_ = 0;
        showOffline();
    } else if (key == 'a' && view_ == View::Bookmarks) {
        view_ = View::Domains;
        selected_ = 0;
        notice_ = "";
    } else if (view_ == View::GeminiHome) {
        if (key == 'g') startCapsule();
        if (key == 'u' || key == Keypad::Enter) startAddress();
        if (key == 't') {
            view_ = View::TrustedCapsules;
            selected_ = 0;
            notice_ = trustStoreReady_ ? "" : "Could not read saved capsule pins.";
        }
        if (key == 'b') {
            view_ = View::GeminiBookmarks;
            selected_ = 0;
            notice_ = geminiBookmarks_.ready() ? "" : "Could not read bookmarks.";
        }
    } else if (view_ == View::TrustedCapsules && key == 'g') {
        startCapsule();
    } else if (view_ == View::GeminiBookmarks && key == 'd' && itemCount()) {
        view_ = View::RemoveBookmark;
        notice_ = "";
    } else if (key == 'f' && (view_ == View::Bookmarks || view_ == View::Results)) {
        startSearch();
    } else if (key == 'u' && (view_ == View::Bookmarks || view_ == View::Results)) {
        startAddress();
    } else if (key == 'w' && selected_ > 0) {
        --selected_;
    } else if (key == 's' && selected_ + 1 < itemCount()) {
        ++selected_;
    } else if (key == 'q' && firstItem()) {
        selected_ = firstItem() - ListRows;
    } else if (key == 'p' && firstItem() + ListRows < itemCount()) {
        selected_ = firstItem() + ListRows;
    } else if (key == Keypad::Enter && selected_ < itemCount()) {
        selectItem();
    } else {
        return false;
    }
    redraw_ = true;
    return false;
}

bool WebReader::handleKeyboard(Keypad::Key key, bool shifted)
{
    if (!editing()) return handleKey(key.normal);
    if (running_ && !request_.cancelled.load()) return false;
    if (key.normal == Keypad::Alt) {
        keyboard_ = Keyboard::Letters;
        uppercase_ = !uppercase_;
    } else if (key.normal == Keypad::Sym) {
        keyboard_ = keyboard_ == Keyboard::Letters ? Keyboard::Symbols :
                    keyboard_ == Keyboard::Symbols ? Keyboard::Extra : Keyboard::Letters;
    } else {
        return handleKey(editorCharacter(key, shifted));
    }
    redraw_ = true;
    return false;
}

ReaderOffline::Kind WebReader::offlineKind() const
{
    return mode_ == Mode::Gemini ? ReaderOffline::Kind::Gemini : ReaderOffline::Kind::Web;
}

void WebReader::showOffline(bool remount)
{
    const auto result = ReaderOffline::list(offlineKind(), offlineList_, remount);
    offlineSelected_ = offlineList_.count ? std::min(offlineSelected_, offlineList_.count - 1) : 0;
    view_ = View::OfflineList;
    notice_ = offlineNotice(result, offlineList_.count ? "" : "No saved pages.");
    redraw_ = true;
}

void WebReader::saveOffline()
{
    const bool article = view_ == View::Article;
    const auto result = ReaderOffline::save(offlineKind(), article ? article_.title : livePage_->title,
                                            article ? article_.text : livePage_->text);
    notice_ = offlineNotice(result, "Saved to microSD.");
    Serial.printf("%s | Offline save | %s\n", appName(), notice_);
}

void WebReader::openOffline()
{
    offlinePage_.reset(new (std::nothrow) OfflinePage);
    if (!offlinePage_) {
        notice_ = "Not enough memory.";
        return;
    }
    const auto result = ReaderOffline::load(offlineKind(), offlineList_.entries[offlineSelected_].slot,
                                            offlinePage_->title, offlinePage_->text);
    notice_ = offlineNotice(result, "");
    if (result != ReaderOffline::Result::Ok) {
        offlinePage_.reset();
        return;
    }
    pages_.reset(offlinePage_->text);
    view_ = View::OfflinePage;
}

bool WebReader::offlineKey(char key)
{
    if (view_ == View::OfflineDelete) {
        if (key == Keypad::Enter) {
            const auto result = ReaderOffline::erase(offlineKind(), offlineList_.entries[offlineSelected_].slot);
            showOffline();
            notice_ = offlineNotice(result, "Saved copy deleted.");
            Serial.printf("%s | Offline delete | %s\n", appName(), notice_);
        }
        return false;
    }
    if (key == 'r') {
        showOffline(true);
    } else if (offlineList_.count) {
        const unsigned first = offlineSelected_ / OfflineRows * OfflineRows;
        if (key == 'w' && offlineSelected_) --offlineSelected_;
        if (key == 's' && offlineSelected_ + 1 < offlineList_.count) ++offlineSelected_;
        if (key == 'q' && first) offlineSelected_ = first - OfflineRows;
        if (key == 'p' && first + OfflineRows < offlineList_.count) offlineSelected_ = first + OfflineRows;
        if (key == Keypad::Enter) openOffline();
        if (key == 'd') view_ = View::OfflineDelete;
    }
    redraw_ = true;
    return false;
}

void WebReader::drawOffline(Adafruit_GFX& display) const
{
    display.setCursor(12, 49);
    display.print("Saved on microSD");
    if (view_ == View::OfflineDelete) {
        display.setCursor(12, 83);
        display.print("Delete this saved copy?");
        display.setCursor(12, 103);
        printTitle(display, offlineList_.entries[offlineSelected_].title, 35);
        Ui::button(display, DeletePage, "Delete");
    } else {
        const unsigned first = offlineSelected_ / OfflineRows * OfflineRows;
        for (unsigned i = first; i < std::min(first + OfflineRows, offlineList_.count); ++i) {
            const auto row = itemRow(i - first);
            display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
            if (i == offlineSelected_) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
            display.setCursor(row.x + 10, row.y + 9);
            printTitle(display, offlineList_.entries[i].title, 33);
        }
        if (first) Ui::button(display, Previous, "Prev");
        if (first + OfflineRows < offlineList_.count) Ui::button(display, Next, "Next");
        if (offlineList_.count) Ui::button(display, DeletePage, "D Delete");
        Ui::button(display, RefreshCard, "R Rescan");
        display.setCursor(12, 251);
        display.print(notice_);
        display.setCursor(12, 307);
        display.print("W/S Select  Enter Open  Del Back");
    }
    Ui::button(display, Back, "Back");
}

bool WebReader::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (view_ == View::TrustCapsule || view_ == View::ForgetCapsule) {
        return ConfirmDomain.contains(x, y) && handleKey(view_ == View::TrustCapsule ? 't' : Keypad::Enter);
    }
    if (view_ == View::ChangedCertificate) return false;
    if (view_ == View::RemoveBookmark) {
        return DeletePage.contains(x, y) && handleKey(Keypad::Enter);
    }
    if (view_ == View::ApproveDomain || view_ == View::ForgetDomain) {
        return ConfirmDomain.contains(x, y) && handleKey(Keypad::Enter);
    }
    if (editing()) {
        if (Find.contains(x, y)) editorKey(Keypad::Enter);
        if (view_ == View::CapsuleHost && ClearCapsule.contains(x, y)) editorKey(Keypad::Mic);
        if (view_ == View::Address && ResetAddress.contains(x, y)) resetAddress();
        if (view_ == View::Address && mode_ == Mode::Gemini && UseCapsule.contains(x, y)) insertCapsuleAddress();
    } else if (view_ == View::OfflineList) {
        if (Previous.contains(x, y)) return offlineKey('q');
        if (Next.contains(x, y)) return offlineKey('p');
        if (DeletePage.contains(x, y)) return offlineKey('d');
        if (RefreshCard.contains(x, y)) return offlineKey('r');
        const unsigned first = offlineSelected_ / OfflineRows * OfflineRows;
        for (unsigned i = first; i < std::min(first + OfflineRows, offlineList_.count); ++i) {
            if (itemRow(i - first).contains(x, y)) {
                offlineSelected_ = i;
                return offlineKey(Keypad::Enter);
            }
        }
    } else if (view_ == View::OfflineDelete) {
        if (DeletePage.contains(x, y)) return offlineKey(Keypad::Enter);
    } else if (view_ == View::Article || view_ == View::Page || view_ == View::OfflinePage) {
        if (Previous.contains(x, y)) return handleKey('q');
        if (Next.contains(x, y)) return handleKey('p');
        if (Links.contains(x, y)) return handleKey('l');
        if (SavePage.contains(x, y)) return handleKey('s');
        if (mode_ == Mode::Gemini && view_ == View::Page && BookmarkPage.contains(x, y)) return handleKey('b');
    } else if ((view_ == View::Bookmarks || view_ == View::GeminiHome) && SavedPages.contains(x, y)) {
        return handleKey('o');
    } else if (view_ == View::Bookmarks && DomainsButton.contains(x, y)) {
        return handleKey('a');
    } else if (view_ == View::GeminiHome) {
        if (GeminiBookmarksButton.contains(x, y)) return handleKey('b');
        if (CapsuleSetup.contains(x, y)) return handleKey('t');
        if (Find.contains(x, y)) startAddress();
    } else if (Find.contains(x, y) && (view_ == View::Bookmarks || view_ == View::Results)) {
        startSearch();
    } else if (Url.contains(x, y) && (view_ == View::Bookmarks || view_ == View::Results)) {
        startAddress();
    } else {
        if (view_ == View::TrustedCapsules && Find.contains(x, y)) return handleKey('g');
        if (view_ == View::GeminiBookmarks && DeletePage.contains(x, y)) return handleKey('d');
        if (Previous.contains(x, y)) return handleKey('q');
        if (Next.contains(x, y)) return handleKey('p');
        const unsigned first = firstItem();
        for (unsigned i = first; i < std::min(first + ListRows, itemCount()); ++i) {
            if (itemRow(i - first).contains(x, y)) {
                selected_ = i;
                selectItem();
                break;
            }
        }
    }
    return false;
}

void WebReader::drawDomainPrompt(Adafruit_GFX& display, bool remove) const
{
    const char* host = remove ? domains_.name(selected_) : request_.address.host;
    display.setCursor(12, 49);
    display.print(remove ? "Remove HTTPS approval?" : "Approve HTTPS domain?");
    drawHost(display, host, 113);
    display.setCursor(12, 192);
    display.print(remove ? "Ask again on the next visit." : "Save approval for this exact host.");
    display.setCursor(12, 207);
    display.print(remove ? "Saved offline pages stay." : "TLS certificates are still checked.");
    display.setCursor(12, 251);
    display.print(notice_);
    Ui::button(display, Back, "Back");
    Ui::button(display, ConfirmDomain, remove ? "Remove" : "Approve");
    display.setCursor(12, 307);
    display.print("Enter Confirm  Del Back");
}

void WebReader::drawCapsulePrompt(Adafruit_GFX& display) const
{
    const bool change = view_ == View::ChangedCertificate;
    const bool forget = view_ == View::ForgetCapsule;
    display.setCursor(12, 49);
    display.print(change ? "Capsule certificate changed" : forget ? "Forget saved certificate pin?" : "Trust this Gemini capsule?");
    drawHost(display, forget ? draftCapsule_.host : request_.address.host, 69);
    display.setCursor(12, 151);
    display.print(change ? "Page blocked. Saved pin kept." :
                  forget ? "Next visit will ask for trust." : "First visit. Identity unverified.");
    display.setCursor(12, 166);
    display.print(change ? "Verify the new pin in Advanced." :
                  forget ? "" : "Trust saves the certificate pin.");
    if (!change) {
        const auto& pin = forget ? draftCapsule_.pin : request_.capsule.pin;
        display.setCursor(12, 190);
        display.print("SHA-256");
        for (unsigned i = 0; i < Gemini::PinBytes; ++i) {
            if (i % 16 == 0) display.setCursor(12, 203 + (i / 16) * 13);
            display.printf("%02x", static_cast<unsigned>(pin[i]));
        }
        display.setCursor(12, 251);
        display.print(notice_);
        Ui::button(display, ConfirmDomain, forget ? "Forget" : "T Trust");
    }
    Ui::button(display, Back, "Back");
    display.setCursor(12, 307);
    display.print(change ? "Del Back" : forget ? "Enter Forget  Del Back" : "T Trust  Del Back");
}

void WebReader::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (view_ == View::OfflineList || view_ == View::OfflineDelete) {
        drawOffline(display);
        return;
    }
    if (view_ == View::ApproveDomain || view_ == View::ForgetDomain) {
        drawDomainPrompt(display, view_ == View::ForgetDomain);
        return;
    }
    if (view_ == View::TrustCapsule || view_ == View::ChangedCertificate || view_ == View::ForgetCapsule) {
        drawCapsulePrompt(display);
        return;
    }
    if (view_ == View::RemoveBookmark) {
        const auto& bookmark = geminiBookmarks_.at(selected_);
        display.setCursor(12, 49);
        display.print("Remove this bookmark?");
        display.setCursor(12, 79);
        printTitle(display, bookmark.title, 36);
        display.setCursor(12, 93);
        printTitle(display, bookmark.url + sizeof(ReaderWeb::GeminiScheme) - 1, 36);
        display.setCursor(12, 251);
        printTitle(display, notice_, 36);
        Ui::button(display, Back, "Back");
        Ui::button(display, DeletePage, "Remove");
        display.setCursor(12, 307);
        display.print("Enter Remove  Del Back");
        return;
    }
    const auto* capsule = mode_ == Mode::Gemini && trustStoreReady_ ? trustedCapsules_.first() : nullptr;
    if (view_ == View::GeminiHome) {
        display.setCursor(12, 57);
        display.print(capsule ? "Saved capsule shortcut" : "Open a Gemini capsule by URL.");
        if (capsule) {
            display.drawRect(12, 74, 216, 30, GxEPD_BLACK);
            display.setCursor(18, 85);
            printTitle(display, capsule->host, 33);
        }
        display.setCursor(12, 251);
        display.print(notice_);
        Ui::button(display, Back, "Back");
        Ui::button(display, CapsuleSetup, "T Trust");
        Ui::button(display, Find, "U URL");
        Ui::button(display, SavedPages, "O Saved pages");
        Ui::button(display, GeminiBookmarksButton, "B Bookmarks");
        return;
    }
    display.setCursor(12, 48);
    if (view_ == View::OfflinePage) display.print("Offline copy");
    else if (view_ == View::Page || view_ == View::PageLinks) printTitle(display, livePage_->host, 35);
    else if (view_ == View::Domains) display.print("Web");
    else if (view_ == View::GeminiBookmarks || view_ == View::TrustedCapsules) display.print("Gemini");
    else if (editingCapsule()) display.print("Gemini Advanced");
    else if (view_ != View::Address || mode_ == Mode::Web) {
        display.print(view_ == View::Address ? "Web reader" : Wiki::Host);
    }
    display.setCursor(12, 62);
    const char* modeLabel = keyboard_ == Keyboard::Symbols ? "123 / symbols" :
                            keyboard_ == Keyboard::Extra ? "More symbols" : uppercase_ ? "ABC" : "abc";
    if (view_ == View::Article || view_ == View::Page || view_ == View::OfflinePage) {
        printTitle(display, view_ == View::OfflinePage ? offlinePage_->title :
                            view_ == View::Page ? livePage_->title : article_.title, 34);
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
        if ((view_ == View::Article && article_.linkCount) ||
            (view_ == View::Page && livePage_->linkCount)) Ui::button(display, Links, "Links");
        if (view_ != View::OfflinePage) {
            Ui::button(display, SavePage, "Save offline");
            const bool canBookmark = view_ == View::Page && mode_ == Mode::Gemini;
            if (canBookmark) Ui::button(display, BookmarkPage, "Bookmark");
            display.setCursor(12, 307);
            printTitle(display, *notice_ ? notice_ : canBookmark ? "Q/P Pages  B Mark  S Save  Del Back" :
                       "Q/P Pages  S Save  Del Back", 36);
            Ui::button(display, Back, "Back");
            return;
        }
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
            if (capsule) {
                display.setCursor(12, 123);
                printTitle(display, capsule->host, 35);
                display.setCursor(12, 137);
                display.print("Empty uses this hostname.");
            }
        }
        display.setCursor(12, 171);
        display.print(modeLabel);
        display.setCursor(12, 187);
        display.print(pin ? "Use a previously verified pin." : "Shift: numbers and punctuation");
        if (!pin && capsule) Ui::button(display, ClearCapsule, "Forget pin");
        display.setCursor(12, 251);
        display.print(notice_);
        Ui::button(display, Find, pin ? "Save" : "Next");
    } else if (editing()) {
        const bool url = view_ == View::Address;
        display.print(url ? (mode_ == Mode::Gemini ? "Enter a Gemini address" : "Enter an HTTPS address")
                          : "Search by article title");
        display.drawRect(12, 81, 216, 32, GxEPD_BLACK);
        display.setCursor(18, 93);
        const char* value = url ? addressValue() : query_;
        const size_t length = strlen(value);
        display.print(value + (length > 34 ? length - 34 : 0));
        if (url) {
            Ui::button(display, ResetAddress, "Reset URL");
            if (capsule) Ui::button(display, UseCapsule, "Capsule address");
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
        display.setCursor(12, 123);
        display.print(modeLabel);
        display.setCursor(12, 137);
        display.print("Alt: case  Shift/Sym: symbols");
        display.setCursor(12, url ? 254 : 251);
        display.print(notice_);
        if (!running_ || request_.cancelled.load()) Ui::button(display, Find, url ? "Open" : "Find");
    } else {
        display.print(view_ == View::Links ? "Related articles" : view_ == View::PageLinks ? "Page links" :
                      view_ == View::Domains ? "Approved custom domains" :
                      view_ == View::GeminiBookmarks ? "Bookmarks" :
                      view_ == View::TrustedCapsules ? "Trusted capsules" :
                      view_ == View::Results ? "Search results" : "Choose an article");
        const unsigned first = firstItem();
        for (unsigned i = first; i < std::min(first + ListRows, itemCount()); ++i) {
            const auto row = itemRow(i - first);
            display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
            if (i == selected_) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
            display.setCursor(row.x + 10, row.y + (view_ == View::GeminiBookmarks ? 4 : 9));
            printTitle(display, itemTitle(i), 33);
            if (view_ == View::GeminiBookmarks) {
                display.setCursor(row.x + 10, row.y + 15);
                printTitle(display, geminiBookmarks_.at(i).url + sizeof(ReaderWeb::GeminiScheme) - 1, 33);
            }
        }
        display.setCursor(12, 251);
        display.print(*notice_ ? notice_ : !itemCount() && view_ == View::Domains ? "Enter a new domain using URL." :
                      !itemCount() && view_ == View::GeminiBookmarks ? "Tap Bookmark on an open page." :
                      !itemCount() && view_ == View::TrustedCapsules ? "Open a URL to trust a capsule." : "");
        if (first) Ui::button(display, Previous, "Prev");
        if (first + ListRows < itemCount()) Ui::button(display, Next, "Next");
        if (view_ == View::GeminiBookmarks && itemCount()) Ui::button(display, DeletePage, "D Remove");
        if (view_ == View::TrustedCapsules) Ui::button(display, Find, "G Setup");
        if ((view_ == View::Bookmarks || view_ == View::Results) && (!running_ || request_.cancelled.load())) {
            Ui::button(display, Url, "U URL");
            Ui::button(display, Find, "Find");
        }
        if (view_ == View::Bookmarks) {
            Ui::button(display, SavedPages, "O Saved pages");
            Ui::button(display, DomainsButton, "A Domains");
        }
    }
    Ui::button(display, Back, running_ && !request_.cancelled.load() ? "Cancel" : "Back");
    display.setCursor(12, 307);
    display.print(view_ == View::OfflinePage ? "Q/P Pages  Del Back" :
                  view_ == View::Address ? "Enter Open  Mic resets URL" :
                  editingCapsule() ? "Enter Continue" :
                  view_ == View::Domains ? "W/S Select  Enter Remove" :
                  view_ == View::GeminiBookmarks ? "W/S Select  Enter Open  D Remove" :
                  view_ == View::TrustedCapsules ? "Enter View/Forget   G Setup" :
                  editing() ? "Enter Search" : "W/S Select  Enter Open  Del Back");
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
                      appName(), pageHostForStatus(), pages_.page() + 1, pages_.count());
    } else if (view_ == View::PageLinks || view_ == View::Domains) {
        Serial.printf("%s | %s | Items: %u | %s\n", appName(),
                      view_ == View::PageLinks ? "Page links" : "Approved domains", itemCount(), notice_);
    } else if (view_ == View::ApproveDomain) {
        Serial.printf("Web | Awaiting domain approval%s%s\n", *notice_ ? " | " : "", notice_);
    } else if (view_ == View::ForgetDomain) {
        Serial.printf("Web | Awaiting domain removal%s%s\n", *notice_ ? " | " : "", notice_);
    } else if (view_ == View::GeminiHome) {
        Serial.printf("Gemini | Home | Capsule: %s\n", !trustStoreReady_ ? "storage unavailable" :
                      trustedCapsules_.first() ? "configured" : "not set");
    } else if (view_ == View::TrustedCapsules) {
        Serial.printf("Gemini | Trust | Items: %u | %s\n", itemCount(), notice_);
    } else if (view_ == View::GeminiBookmarks || view_ == View::RemoveBookmark) {
        Serial.printf("Gemini | %s | Items: %u | %s\n",
                      view_ == View::GeminiBookmarks ? "Bookmarks" : "Remove bookmark",
                      geminiBookmarks_.count(), notice_);
    } else if (view_ == View::OfflineList || view_ == View::OfflineDelete) {
        Serial.printf("%s | Offline list | Items: %u | %s\n", appName(), offlineList_.count, notice_);
    } else if (view_ == View::OfflinePage) {
        Serial.printf("%s | Offline page | Page: %u/%u\n", appName(), pages_.page() + 1, pages_.count());
    } else if (mode_ == Mode::Gemini) {
        const char* label = view_ == View::TrustCapsule ? "Awaiting capsule trust" :
                            view_ == View::ChangedCertificate ? "Certificate changed" :
                            view_ == View::ForgetCapsule ? "Awaiting pin removal" :
                            view_ == View::CapsulePin ? "Advanced pin editor" :
                            view_ == View::CapsuleHost ? "Advanced hostname editor" : "URL";
        Serial.printf("Gemini | %s | %s\n", label, notice_);
    } else {
        Serial.printf("Web | %s | Items: %u | %s\n", view_ == View::Links ? "Links" :
                      view_ == View::Results ? "Results" : "Bookmarks",
                      itemCount(), notice_);
    }
}
