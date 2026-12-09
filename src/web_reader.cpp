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

void WebReader::open()
{
    view_ = View::Bookmarks;
    historyCount_ = selected_ = 0;
    query_[0] = '\0';
    notice_ = "";
    redraw_ = true;
}

void WebReader::close()
{
    if (running_) request_.cancelled.store(true);
}

void WebReader::download(void* context)
{
    auto& request = *static_cast<Request*>(context);
    request.error = request.searching ? Wiki::search(request.title, request.cancelled, request.results) :
                                       Wiki::fetch(request.title, request.cancelled, request.article);
    request.done.store(true);
    vTaskDelete(nullptr);
}

void WebReader::request(const char* title, bool search)
{
    redraw_ = true;
    if (running_) {
        notice_ = "Finishing previous request.";
        return;
    }
    if (WiFi.status() != WL_CONNECTED) {
        notice_ = "Connect to Wi-Fi to read.";
        return;
    }
    if (DeviceClock::reading().source == DeviceClock::Source::Unsynced) {
        notice_ = "Wait for the clock to sync.";
        return;
    }
    strlcpy(request_.title, title, sizeof(request_.title));
    request_.searching = search;
    request_.cancelled.store(false);
    request_.done.store(false);
    running_ = xTaskCreate(download, "web-reader", 10240, &request_, 1, nullptr) == pdPASS;
    notice_ = running_ ? (search ? "Searching..." : "Loading article...") : "Could not start request.";
}

void WebReader::update()
{
    if (!running_ || !request_.done.load()) return;
    running_ = false;
    if (request_.cancelled.load()) return;
    redraw_ = true;
    if (request_.error) {
        notice_ = request_.error;
        return;
    }
    if (request_.searching) {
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

void WebReader::searchKey(char key)
{
    const size_t length = strlen(query_);
    if (key == Keypad::Enter) {
        if (query_[0]) {
            request(query_, true);
        } else {
            notice_ = "Enter a title to search.";
        }
    } else if (key == Keypad::Delete && length) {
        query_[length - 1] = '\0';
        notice_ = "";
    } else if (key >= ' ' && key <= '~' && key != '|' && (key != ' ' || length) &&
               length + 1 < sizeof(query_)) {
        query_[length] = key;
        query_[length + 1] = '\0';
        notice_ = "";
    }
    redraw_ = true;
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
        if (!running_ || request_.cancelled.load()) searchKey(key);
        return false;
    }
    if (key == Keypad::Delete) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (view_ == View::Article) {
        if (key == 'q' && pages_.page() > 0) {
            pages_.goTo(pages_.page() - 1);
        } else if (key == 'p' && pages_.page() + 1 < pages_.count()) {
            pages_.goTo(pages_.page() + 1);
        } else if (key == 'l' || key == Keypad::Enter) {
            showLinks();
        } else {
            return false;
        }
    } else if (key == 'f' && (view_ == View::Bookmarks || view_ == View::Results)) {
        startSearch();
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

bool WebReader::handleTap(int x, int y)
{
    if (Back.contains(x, y)) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (editing()) {
        if (Find.contains(x, y)) searchKey(Keypad::Enter);
    } else if (view_ == View::Article) {
        if (Previous.contains(x, y)) return handleKey('q');
        if (Next.contains(x, y)) return handleKey('p');
        if (Links.contains(x, y)) return handleKey('l');
    } else if (Find.contains(x, y) && (view_ == View::Bookmarks || view_ == View::Results)) {
        startSearch();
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
    display.setCursor(12, 48);
    display.print(Wiki::Host);
    display.setCursor(12, 62);
    if (view_ == View::Article) {
        printTitle(display, article_.title, 34);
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
        if (article_.linkCount) Ui::button(display, Links, "Links");
    } else if (editing()) {
        display.print("Search by article title");
        display.drawRect(12, 81, 216, 32, GxEPD_BLACK);
        display.setCursor(18, 93);
        const size_t length = strlen(query_);
        display.print(query_ + (length > 34 ? length - 34 : 0));
        display.setCursor(12, 251);
        display.print(notice_);
        if (!running_ || request_.cancelled.load()) Ui::button(display, Find, "Find");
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
            Ui::button(display, Find, "Find");
        }
    }
    Ui::button(display, Back, running_ && !request_.cancelled.load() ? "Cancel" : "Back");
    display.setCursor(12, 307);
    display.print(view_ == View::Article ? "Q/P Pages  Enter Links  Del Back" :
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
    } else {
        Serial.printf("Web | %s | Items: %u | %s\n", view_ == View::Links ? "Links" :
                      view_ == View::Results ? "Results" : "Bookmarks",
                      itemCount(), notice_);
    }
}
