#include "phone_menu.h"

#include "ui_layout.h"

namespace {
constexpr Ui::Rect Back{12, 270, 104, 35};
constexpr Ui::Rect Confirm{124, 270, 104, 35};
constexpr Ui::Rect End{12, 220, 216, 37};
constexpr const char* Keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "+", "0", "Del"};

Ui::Rect digitButton(int index)
{
    return {12 + index % 3 * 74, 102 + index / 3 * 34, 68, 30};
}

void printAt(Adafruit_GFX& display, int y, const char* text)
{
    display.setCursor(12, y);
    display.print(text);
}
}

void PhoneMenu::open(const char* number)
{
    length_ = 0;
    number_[0] = '\0';
    caller_[0] = '\0';
    call_ = Call::Idle;
    line_ = Line::Checking;
    incoming_ = false;
    notice_ = "";
    for (const char* digit = number; *digit; ++digit) append(*digit);
    redraw_ = true;
}

void PhoneMenu::setLine(Line line)
{
    redraw_ |= line_ != line;
    line_ = line;
}

void PhoneMenu::setCall(Call call, const char* number)
{
    if (call_ == call && (!number[0] || strcmp(caller_, number) == 0)) return;
    if (number[0] || call == Call::Idle) {
        snprintf(caller_, sizeof(caller_), "%s", number);
    }
    if (call == Call::Incoming) incoming_ = true;
    else if (call == Call::Idle) incoming_ = false;
    call_ = call;
    setNotice("");
    printStatus();
}

void PhoneMenu::setNotice(const char* notice)
{
    notice_ = notice;
    redraw_ = true;
}

void PhoneMenu::append(char key)
{
    if (((key >= '0' && key <= '9') || (key == '+' && !length_)) && length_ + 1 < sizeof(number_)) {
        number_[length_++] = key;
        number_[length_] = '\0';
        setNotice("");
    }
}

PhoneMenu::Action PhoneMenu::handleKey(Keypad::Key key)
{
    if (busy()) {
        if (key.normal == Keypad::Enter && call_ == Call::Incoming) return Action::Answer;
        if (key.normal == Keypad::Delete && call_ != Call::Ending) return Action::End;
        return Action::None;
    }
    if (key.normal == Keypad::Alt || key.normal == 27) return Action::Back;
    if (key.normal == Keypad::Enter) {
        if (line_ == Line::Locked) return Action::Unlock;
        if (line_ != Line::Ready) return Action::Refresh;
        if (length_ > (number_[0] == '+' ? 1U : 0U)) return Action::Dial;
        setNotice("Enter a phone number.");
    } else if (key.normal == Keypad::Delete && length_) {
        number_[--length_] = '\0';
        setNotice("");
    } else {
        append(key.symbol ? key.symbol : key.normal);
    }
    return Action::None;
}

PhoneMenu::Action PhoneMenu::handleTap(int x, int y)
{
    if (busy()) {
        if (End.contains(x, y) && call_ != Call::Ending) return Action::End;
        if (Confirm.contains(x, y) && call_ == Call::Incoming) return Action::Answer;
        return Action::None;
    }
    if (Back.contains(x, y)) return Action::Back;
    if (Confirm.contains(x, y)) return handleKey({Keypad::Enter, 0, 0});
    for (int i = 0; i < 12; ++i) {
        if (digitButton(i).contains(x, y)) return handleKey({i == 11 ? Keypad::Delete : Keys[i][0], 0, 0});
    }
    return Action::None;
}

const char* PhoneMenu::callLabel() const
{
    switch (call_) {
    case Call::Dialing: return "Dialing";
    case Call::Alerting: return "Ringing";
    case Call::Incoming: return "Incoming call";
    case Call::Active: return "In call";
    case Call::Ending: return "Ending call";
    default: return "Idle";
    }
}

const char* PhoneMenu::lineLabel() const
{
    switch (line_) {
    case Line::Checking: return "Checking modem...";
    case Line::Ready: return "SIM ready";
    case Line::Locked: return "SIM PIN required";
    default: return "SIM or modem unavailable";
    }
}

void PhoneMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    printAt(display, 51, busy() ? callLabel() : lineLabel());
    const char* number = incoming_ ? caller_ : number_;
    if (const auto* contact = Contacts::findByNumber(number)) {
        printAt(display, 62, String(contact->name).substring(0, 36).c_str());
    }
    display.setTextSize(strlen(number) <= 18 ? 2 : 1);
    printAt(display, 77, number[0] ? number : incoming_ ? "Unknown caller" : "Enter number");
    if (busy()) {
        if (call_ != Call::Ending) Ui::button(display, End, call_ == Call::Incoming ? "Decline" : "End call");
        if (call_ == Call::Incoming) Ui::button(display, Confirm, "Answer");
    } else {
        for (int i = 0; i < 12; ++i) Ui::button(display, digitButton(i), Keys[i]);
        Ui::button(display, Back, "Back");
        Ui::button(display, Confirm, line_ == Line::Locked ? "Unlock SIM" : line_ == Line::Ready ? "Call" : "Refresh");
    }
    display.setTextSize(1);
    printAt(display, 249, notice_);
}

void PhoneMenu::printStatus() const
{
    Serial.printf("Phone | %s | %s | Number length: %u\n", lineLabel(), callLabel(), length_);
}

bool PhoneMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
