#pragma once

#include <Adafruit_GFX.h>

#include "wiki_article.h"

class WebReader {
public:
    void open();
    void close();
    void update();
    bool handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class View { Bookmarks, Article, Links };
    struct Request {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
        Wiki::Article article;
        char title[Wiki::TitleBytes];
        const char* error = nullptr;
    };
    struct HistoryEntry {
        Wiki::Article article;
        unsigned page;
    };
    static constexpr int Columns = 35;
    static constexpr unsigned LinesPerPage = 16;
    static constexpr unsigned MaxLines = 64;
    static constexpr unsigned HistorySize = 3;

    static void download(void* context);
    void request(const char* title);
    void prepareArticle();
    void showLinks();
    bool back();
    unsigned pageCount() const { return (lineCount_ + LinesPerPage - 1) / LinesPerPage; }
    unsigned itemCount() const;
    const char* itemTitle(unsigned index) const;

    Request request_;
    View view_ = View::Bookmarks;
    Wiki::Article article_;
    HistoryEntry history_[HistorySize];
    unsigned historyCount_ = 0;
    char lines_[MaxLines][Columns + 1];
    unsigned lineCount_ = 0;
    unsigned page_ = 0;
    unsigned selected_ = 0;
    bool running_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
