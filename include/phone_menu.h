#pragma once

#include <Adafruit_GFX.h>

#include "contacts.h"
#include "keypad_layout.h"

class PhoneMenu {
public:
    enum class Action { None, Back, Dial, Answer, End, Refresh, Unlock };
    enum class Call { Idle, Dialing, Alerting, Incoming, Active, Ending };
    enum class Line { Checking, Ready, Locked, Unavailable };

    void open(const char* number = "");
    void setLine(Line line);
    void setCall(Call call, const char* number = "");
    void setNotice(const char* notice);
    Call call() const { return call_; }
    Line line() const { return line_; }
    bool busy() const { return call_ != Call::Idle; }
    const char* number() const { return number_; }
    Action handleKey(Keypad::Key key);
    Action handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    const char* callLabel() const;
    const char* lineLabel() const;
    void append(char key);

    char number_[Contacts::PhoneBytes]{};
    char caller_[Contacts::PhoneBytes]{};
    unsigned length_ = 0;
    Call call_ = Call::Idle;
    Line line_ = Line::Checking;
    bool incoming_ = false;
    const char* notice_ = "";
    bool redraw_ = false;
};
