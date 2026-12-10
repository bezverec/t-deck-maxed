#include "calendar_app.h"

#include <Arduino.h>
#include <algorithm>
#include <ctype.h>

#include "organizer_store.h"
#include "ui_layout.h"

namespace {
constexpr int MinYear = 1971;
constexpr int MaxYear = sizeof(time_t) == 4 ? 2037 : 2099;
constexpr int Rows = 6;
constexpr char Escape = 27;
constexpr Ui::Rect Previous{12, 222, 61, 28};
constexpr Ui::Rect Next{167, 222, 61, 28};
constexpr Ui::Rect Today{81, 222, 78, 28};
constexpr Ui::Rect Back{12, 274, 66, 30};
constexpr Ui::Rect Alerts{87, 274, 66, 30};
constexpr Ui::Rect New{162, 274, 66, 30};
constexpr Ui::Rect Delete{81, 222, 78, 28};
constexpr Ui::Rect Save{158, 274, 70, 30};
constexpr Ui::Rect TitleField{12, 75, 216, 28};
constexpr Ui::Rect TimeField{12, 110, 108, 27};
constexpr Ui::Rect ReminderField{126, 110, 102, 27};
constexpr Ui::Rect Standard{12, 239, 96, 25};
constexpr Ui::Rect Daylight{132, 239, 96, 25};
constexpr Ui::Rect Dismiss{132, 274, 96, 30};
constexpr const char* Months[] = {"January", "February", "March", "April", "May", "June", "July", "August",
                                  "September", "October", "November", "December"};

Ui::Rect weekCell(int index) { return {12 + index % 7 * 31, 74 + index / 7 * 22, 30, 21}; }
Ui::Rect agendaRow(int index) { return {12, 59 + index * 26, 216, 24}; }
Ui::Rect timeKey(int index) { return {12 + index % 6 * 36, 152 + index / 6 * 34, 31, 29}; }

int monthLength(int year, int month)
{
    constexpr int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return lengths[month - 1] + (leap && month == 2);
}

int firstWeekday(int year, int month)
{
    constexpr int offsets[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    const int base = year - (month < 3);
    return (base + base / 4 - base / 100 + base / 400 + offsets[month - 1]) % 7;
}

tm getLocal(int64_t savedUtc)
{
    const time_t utc = savedUtc;
    tm local{};
    localtime_r(&utc, &local);
    return local;
}

void eventPath(int slot, char (&path)[24])
{
    snprintf(path, sizeof(path), "/event-v1-%02d", slot);
}

void selectRow(char ch, int count, int& selection)
{
    if (!count) {
        selection = 0;
        return;
    }
    if (ch == 'w') --selection;
    if (ch == 's') ++selection;
    if (ch == 'q') selection = (selection / Rows - 1) * Rows;
    if (ch == 'p') selection = (selection / Rows + 1) * Rows;
    selection = constrain(selection, 0, count - 1);
}

bool listMove(char ch) { return ch == 'w' || ch == 's' || ch == 'q' || ch == 'p'; }

void drawListRow(Adafruit_GFX& display, Ui::Rect row, bool selected, const char* text)
{
    display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
    if (selected) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
    display.setCursor(row.x + 9, row.y + 8);
    display.print(text);
}
}

void CalendarApp::begin()
{
    for (int slot = 0; slot < Capacity; ++slot) {
        char path[24];
        eventPath(slot, path);
        Event event{};
        if (OrganizerStore::read(path, &event, sizeof(event)) != sizeof(event) ||
            event.utc < 0 || static_cast<int64_t>(static_cast<time_t>(event.utc)) != event.utc ||
            !event.title[0] || !memchr(event.title, 0, sizeof(event.title)) ||
            event.reminder > Reminder::Acknowledged) continue;
        events_[slot] = event;
    }
}

void CalendarApp::open()
{
    view_ = View::Month;
    notice_ = OrganizerStore::ready() ? "" : "Internal storage unavailable.";
    today();
    redraw_ = true;
}

void CalendarApp::today()
{
    const auto now = DeviceClock::utcNow();
    if (!now) {
        if (!notice_[0]) notice_ = "Set the clock to jump to today.";
        return;
    }
    const tm local = getLocal(now);
    date_ = {local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, 0, 0};
    dateChosen_ = false;
    if (OrganizerStore::ready()) notice_ = "";
}

void CalendarApp::moveDay(int step)
{
    int next = date_.day + step;
    const int days = monthLength(date_.year, date_.month);
    if (next < 1) {
        if (date_.year == MinYear && date_.month == 1) next = 1;
        else {
            moveMonth(-1);
            next += monthLength(date_.year, date_.month);
        }
    } else if (next > days) {
        if (date_.year == MaxYear && date_.month == 12) next = days;
        else {
            next -= days;
            moveMonth(1);
        }
    }
    date_.day = next;
    dateChosen_ = true;
}

void CalendarApp::moveMonth(int step)
{
    const int month = constrain(date_.year * 12 + date_.month - 1 + step, MinYear * 12, MaxYear * 12 + 11);
    date_.year = month / 12;
    date_.month = month % 12 + 1;
    date_.day = std::min(date_.day, monthLength(date_.year, date_.month));
    dateChosen_ = true;
}

bool CalendarApp::onDay(const Event& event, int day) const
{
    if (!event.title[0]) return false;
    const tm local = getLocal(event.utc);
    return local.tm_year + 1900 == date_.year && local.tm_mon + 1 == date_.month && local.tm_mday == day;
}

void CalendarApp::agenda(int selectSlot)
{
    agendaCount_ = selected_ = 0;
    for (int i = 0; i < Capacity; ++i) {
        if (onDay(events_[i], date_.day)) agendaSlots_[agendaCount_++] = i;
    }
    std::sort(agendaSlots_.begin(), agendaSlots_.begin() + agendaCount_, [this](int a, int b) {
        return events_[a].utc < events_[b].utc;
    });
    for (int i = 0; i < agendaCount_; ++i) {
        if (agendaSlots_[i] == selectSlot) selected_ = i;
    }
    view_ = View::Agenda;
    notice_ = "";
}

void CalendarApp::edit(bool add)
{
    if (!OrganizerStore::ready()) {
        notice_ = "Internal storage unavailable.";
        return;
    }
    if (!add && !agendaCount_) return;
    if (add) {
        const auto free = std::find_if(events_.begin(), events_.end(), [](const Event& event) { return !event.title[0]; });
        if (free == events_.end()) {
            notice_ = "Calendar is full.";
            return;
        }
        slot_ = free - events_.begin();
        memcpy(timeDigits_, "0900", sizeof(timeDigits_));
    } else {
        slot_ = agendaSlots_[selected_];
        const tm local = getLocal(events_[slot_].utc);
        strftime(timeDigits_, sizeof(timeDigits_), "%H%M", &local);
    }
    draft_ = events_[slot_];
    field_ = Field::Title;
    choice_ = DeviceClock::ClockChoice::Unspecified;
    replaceTime_ = true;
    needsClockChoice_ = symbols_ = false;
    notice_ = "";
    view_ = View::Editor;
}

bool CalendarApp::store(int slot, const Event& event) const
{
    char path[24];
    eventPath(slot, path);
    return OrganizerStore::write(path, &event, sizeof(event));
}

void CalendarApp::save()
{
    if (draft_.title[strspn(draft_.title, " ")] == 0) {
        notice_ = "Enter an event title.";
        field_ = Field::Title;
        return;
    }
    if (strlen(timeDigits_) != 4) {
        notice_ = "Enter four digits for HH:MM.";
        field_ = Field::Time;
        return;
    }
    auto local = date_;
    local.hour = (timeDigits_[0] - '0') * 10 + timeDigits_[1] - '0';
    local.minute = (timeDigits_[2] - '0') * 10 + timeDigits_[3] - '0';
    time_t utc = draft_.utc;
    const tm previous = getLocal(utc);
    if (!utc || previous.tm_hour != local.hour || previous.tm_min != local.minute ||
        previous.tm_mday != local.day || previous.tm_mon + 1 != local.month || previous.tm_year + 1900 != local.year ||
        choice_ != DeviceClock::ClockChoice::Unspecified) {
        const auto result = DeviceClock::localToUtc(local, choice_, utc);
        if (result != DeviceClock::SetResult::Ok) {
            needsClockChoice_ = result == DeviceClock::SetResult::Ambiguous;
            field_ = Field::Time;
            notice_ = needsClockChoice_ ? "Repeated hour: choose CET/CEST." :
                      result == DeviceClock::SetResult::Nonexistent ? "This local time does not exist." :
                                                                    "Check the date and time.";
            return;
        }
    }
    Event event = draft_;
    event.utc = utc;
    if (event.reminder != Reminder::Off && event.utc != events_[slot_].utc) event.reminder = Reminder::Armed;
    if (!store(slot_, event)) {
        notice_ = "Could not save event.";
        return;
    }
    events_[slot_] = event;
    checkedUtc_ = -1;
    agenda(slot_);
    notice_ = "Event saved.";
}

void CalendarApp::editKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    if (ch == Escape || (ch == Keypad::Delete && shifted)) { agenda(slot_); return; }
    if (ch == Keypad::Enter) { save(); return; }
    if (ch == Keypad::Alt || ch == '\t') {
        field_ = static_cast<Field>((static_cast<unsigned>(field_) + 1) % 3);
        return;
    }
    if (needsClockChoice_ && field_ == Field::Time && (ch == 'a' || ch == 'd') && !shifted) {
        choice_ = ch == 'a' ? DeviceClock::ClockChoice::Standard : DeviceClock::ClockChoice::Daylight;
        save();
        return;
    }
    notice_ = "";
    if (field_ == Field::Reminder) {
        if (ch == ' ' || ch == 'a' || ch == 'd' || ch == Keypad::Sym) {
            draft_.reminder = draft_.reminder == Reminder::Off ? Reminder::Armed : Reminder::Off;
        }
    } else if (field_ == Field::Time) {
        const char digit = ch >= '0' && ch <= '9' ? ch : key.symbol;
        size_t length = strlen(timeDigits_);
        if (ch == Keypad::Delete && length) {
            replaceTime_ = false;
            memset(timeDigits_ + length - 1, 0, sizeof(timeDigits_) - length + 1);
        } else if (digit >= '0' && digit <= '9') {
            if (replaceTime_) length = 0;
            replaceTime_ = false;
            if (length < 4) {
                timeDigits_[length] = digit;
                timeDigits_[length + 1] = 0;
            }
        }
        needsClockChoice_ = false;
        choice_ = DeviceClock::ClockChoice::Unspecified;
    } else if (ch == Keypad::Sym) {
        symbols_ = !symbols_;
    } else {
        const size_t length = strlen(draft_.title);
        const char input = symbols_ && key.symbol ? key.symbol : shifted ? toupper(ch) : ch;
        if (ch == Keypad::Delete && length) draft_.title[length - 1] = 0;
        else if (input >= ' ' && input <= '~' && length + 1 < sizeof(draft_.title)) {
            draft_.title[length] = input;
            draft_.title[length + 1] = 0;
        }
    }
}

CalendarApp::Action CalendarApp::handleKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    redraw_ = true;
    if (view_ == View::Editor) {
        editKey(key, shifted);
    } else if (view_ == View::ConfirmDelete) {
        if (ch == Escape || ch == Keypad::Delete) agenda(slot_);
        else if (ch == Keypad::Enter) {
            char path[24];
            eventPath(slot_, path);
            if (OrganizerStore::remove(path)) {
                events_[slot_] = {};
                checkedUtc_ = -1;
                agenda();
                notice_ = "Event deleted.";
            } else {
                notice_ = "Could not delete event.";
            }
        }
    } else if (view_ == View::Agenda) {
        if (ch == Escape || ch == Keypad::Delete) { view_ = View::Month; notice_ = ""; }
        else if (listMove(ch)) selectRow(ch, agendaCount_, selected_);
        else if (ch == 'n') edit(true);
        else if (ch == 'r') return Action::OpenAlerts;
        else if (ch == Keypad::Enter) edit(false);
        else if (ch == 'd' && agendaCount_) {
            slot_ = agendaSlots_[selected_];
            view_ = View::ConfirmDelete;
            notice_ = "";
        }
    } else {
        switch (ch) {
        case Escape:
        case Keypad::Delete: return Action::Close;
        case 'a': moveDay(-1); break;
        case 'd': moveDay(1); break;
        case 'w': moveDay(-7); break;
        case 's': moveDay(7); break;
        case 'q': moveMonth(-1); break;
        case 'p': moveMonth(1); break;
        case 't': today(); break;
        case 'n': edit(true); break;
        case 'r': return Action::OpenAlerts;
        case Keypad::Enter: agenda(); break;
        }
    }
    return Action::Stay;
}

CalendarApp::Action CalendarApp::handleTap(int x, int y)
{
    const auto press = [this](char ch) { return handleKey({ch, 0, 0}, false); };
    if (Back.contains(x, y)) return press(Escape);
    if (editing()) {
        if (Save.contains(x, y)) return press(Keypad::Enter);
        if (TitleField.contains(x, y)) field_ = Field::Title;
        if (TimeField.contains(x, y)) field_ = Field::Time;
        if (ReminderField.contains(x, y)) {
            field_ = Field::Reminder;
            return press(' ');
        }
        if (field_ == Field::Time) {
            if (needsClockChoice_ && Standard.contains(x, y)) return press('a');
            if (needsClockChoice_ && Daylight.contains(x, y)) return press('d');
            constexpr char keys[] = "1234567890\b";
            for (int i = 0; keys[i]; ++i) if (timeKey(i).contains(x, y)) return press(keys[i]);
        }
        redraw_ = true;
        return Action::Stay;
    }
    if (view_ == View::ConfirmDelete) {
        if (Save.contains(x, y)) return press(Keypad::Enter);
        return Action::Stay;
    }
    if (Alerts.contains(x, y)) return Action::OpenAlerts;
    if (New.contains(x, y)) return press('n');
    if (Previous.contains(x, y)) return press('q');
    if (Next.contains(x, y)) return press('p');
    if (view_ == View::Month) {
        if (Today.contains(x, y)) return press('t');
        const int offset = firstWeekday(date_.year, date_.month);
        for (int day = 1; day <= monthLength(date_.year, date_.month); ++day) {
            if (weekCell(offset + day - 1).contains(x, y)) {
                date_.day = day;
                dateChosen_ = true;
                return press(Keypad::Enter);
            }
        }
    } else {
        if (Delete.contains(x, y)) return press('d');
        const int first = selected_ / Rows * Rows;
        for (int i = 0; i < Rows && first + i < agendaCount_; ++i) {
            if (agendaRow(i).contains(x, y)) {
                selected_ = first + i;
                return press(Keypad::Enter);
            }
        }
    }
    return Action::Stay;
}

void CalendarApp::drawMonth(Adafruit_GFX& display) const
{
    display.printf("%s %d", Months[date_.month - 1], date_.year);
    constexpr const char* weekdays[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    for (int i = 0; i < 7; ++i) {
        display.setCursor(21 + i * 31, 62);
        display.print(weekdays[i]);
    }
    const int offset = firstWeekday(date_.year, date_.month);
    std::array<bool, 32> daysWithEvents{};
    for (const auto& event : events_) {
        if (!event.title[0]) continue;
        const tm local = getLocal(event.utc);
        if (local.tm_year + 1900 == date_.year && local.tm_mon + 1 == date_.month && local.tm_mday > 0) {
            daysWithEvents[local.tm_mday] = true;
        }
    }
    for (int day = 1; day <= monthLength(date_.year, date_.month); ++day) {
        const auto cell = weekCell(offset + day - 1);
        display.drawRect(cell.x, cell.y, cell.width, cell.height, GxEPD_BLACK);
        if (date_.day == day) display.drawRect(cell.x + 2, cell.y + 2, cell.width - 4, cell.height - 4, GxEPD_BLACK);
        display.setCursor(cell.x + (day < 10 ? 12 : 9), cell.y + 6);
        display.print(day);
        if (daysWithEvents[day]) display.fillRect(cell.x + 13, cell.y + 15, 4, 2, GxEPD_BLACK);
    }
    Ui::button(display, Previous, "Q Prev");
    Ui::button(display, Today, "T Today");
    Ui::button(display, Next, "P Next");
}

void CalendarApp::drawAgenda(Adafruit_GFX& display) const
{
    display.printf("%02d.%02d.%04d   %d events", date_.day, date_.month, date_.year, agendaCount_);
    const int first = selected_ / Rows * Rows;
    for (int i = 0; i < Rows && first + i < agendaCount_; ++i) {
        const auto& event = events_[agendaSlots_[first + i]];
        const tm local = getLocal(event.utc);
        char label[35];
        snprintf(label, sizeof(label), "%02d:%02d  %.25s", local.tm_hour, local.tm_min, event.title);
        drawListRow(display, agendaRow(i), selected_ == first + i, label);
    }
    if (first) Ui::button(display, Previous, "Q Prev");
    if (first + Rows < agendaCount_) Ui::button(display, Next, "P Next");
    if (agendaCount_) Ui::button(display, Delete, "D Delete");
}

void CalendarApp::drawEditor(Adafruit_GFX& display) const
{
    display.printf("Event for %02d.%02d.%04d", date_.day, date_.month, date_.year);
    const char* title = draft_.title;
    // The full title is stored. Follow the end while typing.
    const size_t length = strlen(title);
    if (length > 33) title += length - 33;
    Ui::button(display, TitleField, *title ? title : "Title", field_ == Field::Title);
    char time[] = "Time --:--";
    for (size_t i = 0; timeDigits_[i]; ++i) time[5 + i + (i >= 2)] = timeDigits_[i];
    Ui::button(display, TimeField, time, field_ == Field::Time);
    Ui::button(display, ReminderField, draft_.reminder == Reminder::Off ? "Reminder off" : "Reminder on",
               field_ == Field::Reminder);
    if (field_ == Field::Time) {
        constexpr char keys[] = "1234567890";
        for (int i = 0; keys[i]; ++i) {
            const char digit[] = {keys[i], 0};
            Ui::button(display, timeKey(i), digit);
        }
        Ui::button(display, timeKey(10), "Del");
    }
    if (needsClockChoice_) {
        Ui::button(display, Standard, "A CET");
        Ui::button(display, Daylight, "D CEST");
    }
    Ui::button(display, Back, "Cancel");
    Ui::button(display, Save, "Save");
    display.setCursor(12, 308);
    display.print(symbols_ && field_ == Field::Title ? "Symbols active" : "Alt: next field");
}

void CalendarApp::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 46);
    if (view_ == View::Editor) {
        drawEditor(display);
    } else if (view_ == View::ConfirmDelete) {
        display.print("Delete this event?");
        display.setCursor(12, 74);
        display.print(events_[slot_].title);
        Ui::button(display, Back, "Cancel");
        Ui::button(display, Save, "Delete");
    } else {
        if (view_ == View::Month) drawMonth(display);
        else drawAgenda(display);
        Ui::button(display, Back, "Back");
        Ui::button(display, Alerts, "R Alerts");
        if (OrganizerStore::ready()) Ui::button(display, New, "N New");
    }
    if (notice_[0]) {
        display.setCursor(12, editing() ? 222 : 255);
        display.print(notice_);
    }
}

void CalendarApp::update(time_t utc)
{
    const auto mode = DeviceClock::currentMode();
    if (mode != checkedMode_) {
        checkedMode_ = mode;
        if (view_ == View::Agenda) agenda(agendaCount_ ? agendaSlots_[selected_] : -1);
        redraw_ = true;
    }
    if (utc == checkedUtc_) return;
    if (!checkedUtc_ && utc && !dateChosen_ && view_ == View::Month) {
        today();
        redraw_ = true;
    }
    checkedUtc_ = utc;
    const unsigned previousCount = dueCount_;
    dueCount_ = 0;
    for (int slot = 0; slot < Capacity; ++slot) {
        auto& event = events_[slot];
        if (!event.title[0]) continue;
        if (event.reminder == Reminder::Armed && utc && utc >= event.utc) {
            event.reminder = Reminder::Due;
            store(slot, event); // Keep the visual alert even if the storage write fails.
        }
        if (event.reminder == Reminder::Due) dueSlots_[dueCount_++] = slot;
    }
    std::sort(dueSlots_.begin(), dueSlots_.begin() + dueCount_, [this](int a, int b) {
        return events_[a].utc < events_[b].utc;
    });
    if (dueCount_ != previousCount) {
        redraw_ = true;
        Serial.printf("Calendar | Due reminders: %u\n", dueCount_);
    }
}

time_t CalendarApp::nextReminder() const
{
    time_t next = 0;
    for (const auto& event : events_) {
        if (event.reminder == Reminder::Armed && (!next || event.utc < next)) next = event.utc;
    }
    return next;
}

void CalendarApp::openAlerts()
{
    alertSelection_ = 0;
    alertNotice_ = "";
    redraw_ = true;
}

CalendarApp::AlertAction CalendarApp::handleAlertKey(char key, bool countdown)
{
    if (key == Escape || key == Keypad::Delete) return AlertAction::Close;
    const int total = dueCount_ + countdown;
    redraw_ = true;
    selectRow(key, total, alertSelection_);
    if (key != Keypad::Enter || !total) return AlertAction::Stay;
    if (countdown && alertSelection_ == 0) return AlertAction::DismissCountdown;
    const int slot = dueSlots_[alertSelection_ - countdown];
    Event acknowledged = events_[slot];
    acknowledged.reminder = Reminder::Acknowledged;
    if (!store(slot, acknowledged)) {
        alertNotice_ = "Could not dismiss reminder.";
        return AlertAction::Stay;
    }
    events_[slot] = acknowledged;
    checkedUtc_ = -1;
    update(DeviceClock::utcNow());
    selectRow(0, dueCount_ + countdown, alertSelection_);
    alertNotice_ = "";
    return AlertAction::Stay;
}

CalendarApp::AlertAction CalendarApp::handleAlertTap(int x, int y, bool countdown)
{
    if (Back.contains(x, y)) return handleAlertKey(Escape, countdown);
    if (Dismiss.contains(x, y)) return handleAlertKey(Keypad::Enter, countdown);
    if (Previous.contains(x, y)) return handleAlertKey('q', countdown);
    if (Next.contains(x, y)) return handleAlertKey('p', countdown);
    const int total = dueCount_ + countdown;
    const int first = constrain(alertSelection_, 0, std::max(0, total - 1)) / Rows * Rows;
    for (int i = 0; i < Rows && first + i < total; ++i) {
        if (agendaRow(i).contains(x, y)) {
            alertSelection_ = first + i;
            redraw_ = true;
            break;
        }
    }
    return AlertAction::Stay;
}

void CalendarApp::drawAlerts(Adafruit_GFX& display, bool countdown) const
{
    display.setTextSize(1);
    display.setCursor(12, 46);
    const int total = dueCount_ + countdown;
    if (!total) display.print("No pending alerts.");
    const int selected = constrain(alertSelection_, 0, std::max(0, total - 1));
    const int first = selected / Rows * Rows;
    for (int i = 0; i < Rows && first + i < total; ++i) {
        const int index = first + i;
        char label[35];
        if (countdown && index == 0) {
            strlcpy(label, "Countdown finished", sizeof(label));
        } else {
            const auto& event = events_[dueSlots_[index - countdown]];
            const tm local = getLocal(event.utc);
            snprintf(label, sizeof(label), "%02d.%02d. %02d:%02d %.20s", local.tm_mday, local.tm_mon + 1,
                     local.tm_hour, local.tm_min, event.title);
        }
        drawListRow(display, agendaRow(i), index == selected, label);
    }
    if (first) Ui::button(display, Previous, "Q Prev");
    if (first + Rows < total) Ui::button(display, Next, "P Next");
    if (*alertNotice_) {
        display.setCursor(12, 255);
        display.print(alertNotice_);
    }
    Ui::button(display, Back, "Back");
    if (total) Ui::button(display, Dismiss, "Dismiss");
}

bool CalendarApp::takeRedraw()
{
    const bool value = redraw_;
    redraw_ = false;
    return value;
}

void CalendarApp::printStatus() const
{
    const auto count = std::count_if(events_.begin(), events_.end(), [](const Event& event) { return event.title[0]; });
    Serial.printf("Calendar | Events: %d | Due: %u | View: %u | Day events: %d\n",
                  static_cast<int>(count), dueCount_, static_cast<unsigned>(view_), agendaCount_);
}
