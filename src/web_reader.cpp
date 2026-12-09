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

Ui::Rect itemRow(unsigned row)
{
    return {12, 73 + static_cast<int>(row) * 29, 216, 26};
}

void printTitle(Adafruit_GFX& display, const char* raw, size_t width)
{
    char text[Wiki::TitleBytes];
    Wiki::displayText(raw, text, sizeof(text));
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
    request.error = Wiki::fetch(request.title, request.cancelled, request.article);
    request.done.store(true);
    vTaskDelete(nullptr);
}

void WebReader::request(const char* title)
{
    redraw_ = true;
    if (running_) {
        notice_ = request_.cancelled.load() ? "Finishing previous request." : "Loading article...";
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
    request_.cancelled.store(false);
    request_.done.store(false);
    running_ = xTaskCreate(download, "web-reader", 10240, &request_, 1, nullptr) == pdPASS;
    notice_ = running_ ? "Loading article..." : "Could not start article request.";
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
    if (view_ == View::Links) {
        if (historyCount_ == HistorySize) {
            std::move(history_ + 1, history_ + HistorySize, history_);
            --historyCount_;
        }
        history_[historyCount_++] = {article_, page_};
    }
    article_ = request_.article;
    page_ = 0;
    prepareArticle();
    Serial.printf("Web | Article ready | Pages: %u | Links: %u\n", pageCount(), article_.linkCount);
}

void WebReader::prepareArticle()
{
    const char* line = article_.text;
    lineCount_ = 0;
    while (*line && lineCount_ < MaxLines) {
        unsigned width = 0;
        while (width < Columns && line[width] && line[width] != '\n') ++width;
        if (width == Columns && line[width] && line[width] != '\n' && line[width] != ' ') {
            unsigned split = width;
            while (split && line[split] != ' ') --split;
            if (split) width = split;
        }
        char* output = lines_[lineCount_++];
        memcpy(output, line, width);
        output[width] = '\0';
        line += width;
        while (*line == ' ') ++line;
        if (*line == '\n') ++line;
    }
    if (*line) strlcpy(lines_[lineCount_ - 1], "...", Columns + 1);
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
    } else if (view_ == View::Links) {
        view_ = View::Article;
        notice_ = "";
    } else if (view_ == View::Article) {
        if (historyCount_) {
            const auto& previous = history_[--historyCount_];
            article_ = previous.article;
            page_ = previous.page;
            prepareArticle();
        } else {
            open();
        }
    } else {
        return true;
    }
    redraw_ = true;
    return false;
}

unsigned WebReader::itemCount() const
{
    return view_ == View::Bookmarks ? BookmarkCount : article_.linkCount;
}

const char* WebReader::itemTitle(unsigned index) const
{
    return view_ == View::Bookmarks ? Bookmarks[index] : article_.links[index];
}

bool WebReader::handleKey(char key)
{
    if (key == Keypad::Delete) return back();
    if (running_ && !request_.cancelled.load()) return false;
    if (view_ == View::Article) {
        if (key == 'q' && page_ > 0) {
            --page_;
        } else if (key == 'p' && page_ + 1 < pageCount()) {
            ++page_;
        } else if (key == 'l' || key == Keypad::Enter) {
            showLinks();
        } else {
            return false;
        }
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
    if (view_ == View::Article) {
        if (Previous.contains(x, y)) return handleKey('q');
        if (Next.contains(x, y)) return handleKey('p');
        if (Links.contains(x, y)) return handleKey('l');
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
        const unsigned first = page_ * LinesPerPage;
        for (unsigned i = first; i < std::min(first + LinesPerPage, lineCount_); ++i) {
            display.setCursor(12, 82 + static_cast<int>(i - first) * 10);
            display.print(lines_[i]);
        }
        char position[14];
        snprintf(position, sizeof(position), "%u / %u", page_ + 1, pageCount());
        display.setCursor(12, 247);
        display.print(position);
        if (page_) Ui::button(display, Previous, "Prev");
        if (page_ + 1 < pageCount()) Ui::button(display, Next, "Next");
        if (article_.linkCount) Ui::button(display, Links, "Links");
    } else {
        display.print(view_ == View::Links ? "Related articles" : "Choose an article");
        for (unsigned i = 0; i < itemCount(); ++i) {
            const auto row = itemRow(i);
            display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
            if (i == selected_) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
            display.setCursor(row.x + 10, row.y + 9);
            printTitle(display, itemTitle(i), 33);
        }
        display.setCursor(12, 251);
        display.print(notice_);
    }
    Ui::button(display, Back, running_ && !request_.cancelled.load() ? "Cancel" : "Back");
    display.setCursor(12, 307);
    display.print(view_ == View::Article ? "Q/P Pages  Enter Links  Del Back" : "W/S Select  Enter Open  Del Back");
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
        Serial.printf("Web | Article | Page: %u/%u\n", page_ + 1, pageCount());
    } else {
        Serial.printf("Web | %s | Items: %u | %s\n", view_ == View::Links ? "Links" : "Bookmarks",
                      itemCount(), notice_);
    }
}
