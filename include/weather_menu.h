#pragma once

#include "keypad_layout.h"
#include "ui_layout.h"
#include "weather.h"

class WeatherMenu {
public:
    void open();
    void close();
    void update();
    bool editing() const { return page_ == Page::Query; }
    bool handleKey(Keypad::Key key, bool shifted, bool online);
    bool handleTap(int x, int y, bool online);
    bool takeRedraw();
    void draw(Adafruit_GFX& display) const;

private:
    enum class Page { Sources, Presets, Query, Searching, Results };

    void show(Page page);
    void append(char ch);
    void search(bool online);
    bool goBack();
    void activate();
    void move(int selected);
    int itemCount() const;

    Page page_ = Page::Sources;
    Weather::CitySearchResult results_{};
    char query_[65] = {};
    size_t length_ = 0;
    int selected_ = 0;
    int firstVisible_ = 0;
    const char* notice_ = "";
    bool symbols_ = false;
    bool redraw_ = false;
};
