#pragma once

#include <Adafruit_GFX.h>

#include "contacts.h"
#include "keypad_layout.h"
#include "phone_history.h"

class PhoneMenu {
public:
    enum class Action { None, Back, Dial, Answer, End, Refresh, Unlock, Contact, ClearHistory };
    enum class Call { Idle, Dialing, Alerting, Incoming, Active, Ending };
    enum class Line { Checking, Ready, Locked, Unavailable };

    explicit PhoneMenu(PhoneHistory& history) : history_(history) {}
    void open(const char* number = "");
    void openRecents();
    void setLine(Line line);
    void setCall(Call call, const char* number = "",
                 PhoneHistory::Direction direction = PhoneHistory::Direction::None);
    void setNotice(const char* notice);
    void clearHistory();
    Call call() const { return call_; }
    Line line() const { return line_; }
    bool busy() const { return call_ != Call::Idle; }
    const char* number() const { return number_; }
    const char* contactNumber() const;
    Action handleKey(Keypad::Key key);
    Action handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class View { Dialer, Recents, ConfirmClear };
    const char* callLabel() const;
    const char* lineLabel() const;
    void append(char key);
    void setNumber(const char* number);
    void moveRecent(int delta);
    void useRecent();
    void drawRecents(Adafruit_GFX& display) const;

    PhoneHistory& history_;
    char number_[Contacts::PhoneBytes]{};
    char caller_[Contacts::PhoneBytes]{};
    unsigned length_ = 0;
    Call call_ = Call::Idle;
    Line line_ = Line::Checking;
    bool incoming_ = false;
    View view_ = View::Dialer;
    unsigned recent_ = 0;
    const char* notice_ = "";
    bool redraw_ = false;
};
