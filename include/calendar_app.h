#pragma once

#include <Adafruit_GFX.h>
#include <array>

#include "device_clock.h"
#include "keypad_layout.h"

class CalendarApp {
public:
    enum class Action { Stay, Close, OpenAlerts };
    enum class AlertAction { Stay, Close, DismissCountdown };

    void begin();
    void open();
    bool editing() const { return view_ == View::Editor; }
    Action handleKey(Keypad::Key key, bool shifted);
    Action handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    bool takeRedraw();
    void printStatus() const;

    void update(time_t utc);
    time_t nextReminder() const;
    unsigned dueCount() const { return dueCount_; }
    void openAlerts();
    AlertAction handleAlertKey(char key, bool countdown);
    AlertAction handleAlertTap(int x, int y, bool countdown);
    void drawAlerts(Adafruit_GFX& display, bool countdown) const;

private:
    enum class View : uint8_t { Month, Agenda, Editor, ConfirmDelete };
    enum class Reminder : uint8_t { Off, Armed, Due, Acknowledged };
    enum class Field : uint8_t { Title, Time, Reminder };
    struct Event {
        int64_t utc;
        char title[37];
        Reminder reminder;
    };
    static constexpr int Capacity = 24;
    using LocalTime = DeviceClock::LocalTime;

    void today();
    void moveDay(int step);
    void moveMonth(int step);
    void agenda(int selectSlot = -1);
    void edit(bool add);
    void save();
    bool store(int slot, const Event& event) const;
    bool onDay(const Event& event, int day) const;
    void editKey(Keypad::Key key, bool shifted);
    void drawMonth(Adafruit_GFX& display) const;
    void drawAgenda(Adafruit_GFX& display) const;
    void drawEditor(Adafruit_GFX& display) const;
    int alertSelection_ = 0;
    const char* alertNotice_ = "";

    std::array<Event, Capacity> events_{};
    std::array<int, Capacity> agendaSlots_{};
    std::array<int, Capacity> dueSlots_{};
    Event draft_{};
    LocalTime date_{2026, 1, 1, 0, 0};
    unsigned dueCount_ = 0;
    time_t checkedUtc_ = -1;
    bool dateChosen_ = false;
    DeviceClock::Mode checkedMode_ = DeviceClock::Mode::Count;
    View view_ = View::Month;
    Field field_ = Field::Title;
    DeviceClock::ClockChoice choice_ = DeviceClock::ClockChoice::Unspecified;
    int agendaCount_ = 0;
    int selected_ = 0;
    int slot_ = -1;
    char timeDigits_[5]{};
    bool symbols_ = false;
    bool replaceTime_ = false;
    bool needsClockChoice_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
