#pragma once

#include <Adafruit_GFX.h>

#include "reader_pages.h"
#include "wiki_article.h"

class WebReader {
public:
    void open();
    void close();
    void update();
    bool handleKey(char key);
    bool handleTap(int x, int y);
    bool editing() const { return view_ == View::Search; }
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class View { Bookmarks, Search, Results, Article, Links };
    struct Request {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
        Wiki::Article article;
        Wiki::SearchResults results;
        char title[Wiki::TitleBytes];
        bool searching = false;
        const char* error = nullptr;
    };
    struct HistoryEntry {
        Wiki::Article article;
        unsigned page;
    };
    static constexpr unsigned MaxLines = 64;
    static constexpr unsigned HistorySize = 3;

    static void download(void* context);
    void request(const char* title, bool search = false);
    void startSearch();
    void searchKey(char key);
    void prepareArticle(unsigned page = 0);
    void showLinks();
    bool back();
    unsigned itemCount() const;
    const char* itemTitle(unsigned index) const;

    Request request_;
    View view_ = View::Bookmarks;
    View articleOrigin_ = View::Bookmarks;
    View searchOrigin_ = View::Bookmarks;
    Wiki::Article article_;
    Wiki::SearchResults results_;
    HistoryEntry history_[HistorySize];
    unsigned historyCount_ = 0;
    Reader::Pages pages_;
    unsigned selected_ = 0;
    unsigned originSelection_ = 0;
    char query_[Wiki::QueryBytes]{};
    bool running_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
