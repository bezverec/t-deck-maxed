#pragma once

#include <Adafruit_GFX.h>
#include <array>

namespace Home {
// Persist these IDs rather than the order of the app or screen declarations.
enum class App : uint8_t {
    Wifi = 'w', Settings = 'g', Diagnostics = 'd', Radio = 'm', Recorder = 'u',
    Files = 'f', Calculator = 'c', Messages = 'k', Contacts = 'v', About = 'a', Web = 'e', PowerOff = 'p',
    Phone = 'y', Clock = 't', Weather = 'o', Notepad = 'n', Calendar = 'b', Gemini = 'x', Video = 'i',
    Bluetooth = 'z'
};

constexpr std::array<App, 20> DefaultOrder{{
    App::Wifi, App::Settings, App::Diagnostics,
    App::Phone, App::Messages, App::Contacts,
    App::Clock, App::Calendar, App::Notepad,
    App::Gemini, App::Web, App::Weather,
    App::Radio, App::Recorder, App::Video,
    App::Files, App::Calculator, App::About,
    App::Bluetooth, App::PowerOff,
}};
constexpr int AppCount = DefaultOrder.size();
}

class HomeLayout {
public:
    void begin();
    void open();
    Home::App appAt(int index) const { return order_[index]; }
    bool handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display, const char* (*label)(Home::App)) const;
    bool takeRedraw();
    int firstRowOnPage() const { return first_; }

private:
    void select(int row);
    void browse(int direction);
    void move(int direction);
    bool save();

    std::array<Home::App, Home::AppCount> order_ = Home::DefaultOrder;
    std::array<Home::App, Home::AppCount> draft_ = Home::DefaultOrder;
    int row_ = 0;
    int first_ = 0;
    bool redraw_ = false;
    bool saveFailed_ = false;
};
