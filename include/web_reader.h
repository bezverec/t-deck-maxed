#pragma once

#include <Adafruit_GFX.h>

#include "gemini_reader.h"
#include "keypad_layout.h"
#include "reader_pages.h"
#include "reader_web.h"
#include "web_address_input.h"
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
    enum class View { Bookmarks, Search, Results, Article, Links, Address, Page, GeminiHome, CapsuleHost, CapsulePin };
    enum class RequestKind { Article, Search, Page, Gemini };
    struct Request {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
        Wiki::Article article;
        Wiki::SearchResults results;
        ReaderWeb::Address address;
        ReaderWeb::Page page;
        Gemini::Capsule capsule;
        char title[Wiki::TitleBytes];
        RequestKind kind = RequestKind::Article;
        const char* error = nullptr;
    };
    struct HistoryEntry {
        Wiki::Article article;
        unsigned page;
    };
    static constexpr unsigned MaxLines = 64;
    static constexpr unsigned HistorySize = 3;

    static void download(void* context);
    void request(const char* value, RequestKind kind = RequestKind::Article);
    void startSearch();
    void startAddress();
    void startCapsule();
    void capsuleKey(char key);
    bool editingCapsule() const { return view_ == View::CapsuleHost || view_ == View::CapsulePin; }
    const char* appName() const { return mode_ == Mode::Gemini ? "Gemini" : "Web"; }
    void insertCapsuleAddress();
    void editorKey(char key);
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
    Wiki::Article article_;
    Wiki::SearchResults results_;
    HistoryEntry history_[HistorySize];
    unsigned historyCount_ = 0;
    Reader::Pages pages_;
    unsigned selected_ = 0;
    unsigned originSelection_ = 0;
    char query_[Wiki::QueryBytes]{};
    WebAddressInput address_;
    WebAddressInput capsuleInput_;
    Gemini::Capsule capsule_;
    Gemini::Capsule draftCapsule_;
    bool running_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
