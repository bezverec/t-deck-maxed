#pragma once

#include <Adafruit_GFX.h>
#include <memory>

#include "gemini_bookmarks.h"
#include "gemini_reader.h"
#include "keypad_layout.h"
#include "reader_offline.h"
#include "reader_pages.h"
#include "reader_web.h"
#include "web_address_input.h"
#include "web_domains.h"
#include "wiki_article.h"

class WebReader {
public:
    enum class Mode { Web, Gemini };
    void open(Mode mode);
    void close();
    void update();
    bool handleKey(char key);
    bool handleKeyboard(Keypad::Key key, bool shifted);
    bool handleTap(int x, int y);
    bool editing() const { return view_ == View::Search || view_ == View::Address || editingCapsule(); }
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class View {
        Bookmarks, Search, Results, Article, Links, Address, Page, GeminiHome, CapsuleHost, CapsulePin,
        OfflineList, OfflinePage, OfflineDelete, PageLinks, ApproveDomain, Domains, ForgetDomain,
        TrustCapsule, ChangedCertificate, ForgetCapsule, TrustedCapsules, GeminiBookmarks, RemoveBookmark
    };
    enum class Keyboard { Letters, Symbols, Extra };
    enum class RequestKind { Article, Search, Page, Gemini, ProbeCapsule };
    struct Request {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
        Wiki::Article article;
        Wiki::SearchResults results;
        ReaderWeb::Address address;
        std::unique_ptr<ReaderWeb::Page> page;
        Gemini::Capsule capsule;
        char title[Wiki::TitleBytes];
        RequestKind kind = RequestKind::Article;
        const char* error = nullptr;
        bool certificateChanged = false;
    };
    struct HistoryEntry {
        Wiki::Article article;
        unsigned page;
    };
    struct PageHistoryEntry {
        std::unique_ptr<ReaderWeb::Page> content;
        unsigned page;
    };
    static constexpr unsigned MaxLines = 64;
    static constexpr unsigned HistorySize = 3;
    static constexpr unsigned ListRows = 6;

    static void download(void* context);
    void request(const char* value, RequestKind kind = RequestKind::Article);
    void startRequest(RequestKind kind);
    void restorePage(unsigned page);
    const char* pageHostForStatus() const;
    void acceptDomain();
    void drawDomainPrompt(Adafruit_GFX& display, bool remove) const;
    void selectItem();
    unsigned firstItem() const;
    void startSearch();
    void startAddress();
    void startCapsule();
    void capsuleKey(char key);
    void acceptCapsule();
    void forgetCapsule();
    void drawCapsulePrompt(Adafruit_GFX& display) const;
    void saveBookmark();
    void removeBookmark();
    bool editingCapsule() const { return view_ == View::CapsuleHost || view_ == View::CapsulePin; }
    const char* appName() const { return mode_ == Mode::Gemini ? "Gemini" : "Web"; }
    void insertCapsuleAddress();
    void resetAddress();
    const char* addressValue() const;
    char editorCharacter(Keypad::Key key, bool shifted) const;
    void editorKey(char key);
    ReaderOffline::Kind offlineKind() const;
    void showOffline(bool remount = false);
    void saveOffline();
    void openOffline();
    bool offlineKey(char key);
    void drawOffline(Adafruit_GFX& display) const;
    void prepareArticle(unsigned page = 0);
    void showLinks();
    bool back();
    unsigned itemCount() const;
    const char* itemTitle(unsigned index) const;

    Request request_;
    Mode mode_ = Mode::Web;
    View view_ = View::Bookmarks;
    View articleOrigin_ = View::Bookmarks;
    View searchOrigin_ = View::Bookmarks;
    View addressOrigin_ = View::Bookmarks;
    View approvalOrigin_ = View::Bookmarks;
    View capsuleOrigin_ = View::GeminiHome;
    View forgetCapsuleOrigin_ = View::CapsuleHost;
    View pageOrigin_ = View::Address;
    Wiki::Article article_;
    Wiki::SearchResults results_;
    HistoryEntry history_[HistorySize];
    unsigned historyCount_ = 0;
    PageHistoryEntry pageHistory_[HistorySize]{};
    unsigned pageHistoryCount_ = 0;
    std::unique_ptr<ReaderWeb::Page> livePage_;
    WebDomains domains_;
    Reader::Pages pages_;
    struct OfflinePage {
        ReaderOffline::Title title;
        ReaderOffline::Text text;
    };
    std::unique_ptr<OfflinePage> offlinePage_;
    ReaderOffline::List offlineList_;
    unsigned offlineSelected_ = 0;
    Keyboard keyboard_ = Keyboard::Letters;
    bool uppercase_ = false;
    unsigned selected_ = 0;
    unsigned originSelection_ = 0;
    unsigned pageOriginSelection_ = 0;
    char query_[Wiki::QueryBytes]{};
    WebAddressInput address_;
    WebAddressInput capsuleInput_;
    Gemini::Bookmarks geminiBookmarks_;
    Gemini::TrustStore trustedCapsules_;
    Gemini::Capsule draftCapsule_;
    bool trustStoreReady_ = false;
    bool running_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
