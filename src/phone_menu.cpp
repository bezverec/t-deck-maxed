#include "phone_menu.h"

#include <time.h>

#include "contact_name.h"
#include "ui_layout.h"

namespace {
constexpr Ui::Rect Back{12, 270, 104, 35};
constexpr Ui::Rect Confirm{124, 270, 104, 35};
constexpr Ui::Rect End{12, 220, 216, 37};
constexpr Ui::Rect Recents{12, 237, 104, 26};
constexpr Ui::Rect Contact{124, 237, 104, 26};
constexpr Ui::Rect RecentContact{91, 41, 70, 20};
constexpr Ui::Rect Clear{167, 41, 61, 20};
constexpr Ui::Rect RecentBack{12, 270, 66, 35};
constexpr Ui::Rect Previous{87, 270, 66, 35};
constexpr Ui::Rect Next{162, 270, 66, 35};
constexpr int RecentRows = 5;
constexpr const char* Keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "+", "0", "Del"};

Ui::Rect digitButton(int index)
{
    return {12 + index % 3 * 74, 102 + index / 3 * 34, 68, 30};
}

Ui::Rect recentRow(unsigned slot)
{
    return {12, 63 + static_cast<int>(slot) * 39, 216, 36};
}

void printAt(Adafruit_GFX& display, int y, const char* text)
{
    display.setCursor(12, y);
    display.print(text);
}
}

void PhoneMenu::open(const char* number)
{
    view_ = View::Dialer;
    if (busy()) {
        redraw_ = true;
        return;
    }
    line_ = Line::Checking;
    setNumber(number);
    redraw_ = true;
}

void PhoneMenu::setLine(Line line)
{
    redraw_ |= line_ != line;
    line_ = line;
}

void PhoneMenu::setCall(Call call, const char* number, PhoneHistory::Direction direction)
{
    if (direction == PhoneHistory::Direction::Incoming && !incoming_) {
        incoming_ = true;
        redraw_ = true;
    }
    if (call_ == call && (!number[0] || strcmp(caller_, number) == 0)) return;
    if (number[0] || call == Call::Idle) {
        snprintf(caller_, sizeof(caller_), "%s", number);
    }
    if (call == Call::Incoming) incoming_ = true;
    else if (call == Call::Idle) incoming_ = false;
    if (call != Call::Idle) view_ = View::Dialer;
    call_ = call;
    setNotice("");
    printStatus();
}

void PhoneMenu::setNotice(const char* notice)
{
    notice_ = notice;
    redraw_ = true;
}

void PhoneMenu::clearHistory()
{
    if (busy() || view_ != View::ConfirmClear) return;
    const bool cleared = history_.clear();
    view_ = View::Recents;
    recent_ = 0;
    setNotice(cleared ? "Call history cleared." : "Could not clear call history.");
}

void PhoneMenu::append(char key)
{
    if (((key >= '0' && key <= '9') || (key == '+' && !length_)) && length_ + 1 < sizeof(number_)) {
        number_[length_++] = key;
        number_[length_] = '\0';
        setNotice("");
    }
}

void PhoneMenu::setNumber(const char* number)
{
    length_ = 0;
    number_[0] = '\0';
    setNotice("");
    for (const char* digit = number; *digit; ++digit) append(*digit);
}

void PhoneMenu::moveRecent(int delta)
{
    if (!history_.count()) return;
    recent_ = constrain(static_cast<int>(recent_) + delta, 0, static_cast<int>(history_.count()) - 1);
    redraw_ = true;
}

void PhoneMenu::openRecents()
{
    view_ = View::Recents;
    recent_ = 0;
    setNotice(history_.markRecentsSeen() ? "" : "Could not mark calls as seen.");
    history_.printStatus();
}

void PhoneMenu::useRecent()
{
    if (recent_ >= history_.count()) return;
    const auto& entry = history_.at(recent_);
    if (!entry.number[0]) {
        setNotice("No number available for this call.");
        return;
    }
    view_ = View::Dialer;
    setNumber(entry.number);
}

const char* PhoneMenu::contactNumber() const
{
    if (view_ == View::Recents) return recent_ < history_.count() ? history_.at(recent_).number : "";
    return number_;
}

PhoneMenu::Action PhoneMenu::handleKey(Keypad::Key key)
{
    if (busy()) {
        if (key.normal == Keypad::Enter && call_ == Call::Incoming) return Action::Answer;
        if (key.normal == Keypad::Delete && call_ != Call::Ending) return Action::End;
        return Action::None;
    }
    if (view_ == View::ConfirmClear) {
        if (key.normal == Keypad::Enter) return Action::ClearHistory;
        if (key.normal == Keypad::Delete || key.normal == Keypad::Alt || key.normal == 27) {
            view_ = View::Recents;
            setNotice("");
        }
        return Action::None;
    }
    if (key.normal == 'n') return Action::Contact;
    if (view_ == View::Recents) {
        switch (key.normal) {
        case Keypad::Alt: case Keypad::Delete: case 27: view_ = View::Dialer; setNotice(""); break;
        case 'd':
            if (history_.count()) {
                view_ = View::ConfirmClear;
                setNotice("");
                Serial.println("Phone history | Awaiting clear confirmation");
            }
            break;
        case 'w': moveRecent(-1); break;
        case 's': moveRecent(1); break;
        case 'q': moveRecent(-RecentRows); break;
        case 'p': moveRecent(RecentRows); break;
        case Keypad::Enter: useRecent(); break;
        }
        return Action::None;
    }
    if (key.normal == Keypad::Sym) {
        openRecents();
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
    if (view_ == View::ConfirmClear) {
        if (Back.contains(x, y)) return handleKey({27, 0, 0});
        if (Confirm.contains(x, y)) return handleKey({Keypad::Enter, 0, 0});
        return Action::None;
    }
    if (view_ == View::Recents) {
        if (RecentContact.contains(x, y) && contactNumber()[0]) return Action::Contact;
        if (Clear.contains(x, y)) return handleKey({'d', 0, 0});
        if (RecentBack.contains(x, y)) return handleKey({27, 0, 0});
        if (Previous.contains(x, y)) return handleKey({'q', 0, 0});
        if (Next.contains(x, y)) return handleKey({'p', 0, 0});
        const unsigned first = recent_ / RecentRows * RecentRows;
        for (unsigned i = 0; i < RecentRows && first + i < history_.count(); ++i) {
            if (recentRow(i).contains(x, y)) {
                recent_ = first + i;
                useRecent();
                break;
            }
        }
        return Action::None;
    }
    if (Contact.contains(x, y) && length_) return Action::Contact;
    if (Recents.contains(x, y)) return handleKey({Keypad::Sym, 0, 0});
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
    if (view_ == View::ConfirmClear) {
        printAt(display, 51, "Clear all call history?");
        Ui::button(display, Back, "Cancel");
        Ui::button(display, Confirm, "Clear history");
        return;
    }
    if (view_ == View::Recents) {
        drawRecents(display);
        return;
    }
    printAt(display, 51, busy() ? callLabel() : lineLabel());
    const char* number = incoming_ || (busy() && caller_[0]) ? caller_ : number_;
    if (const auto* contact = Contacts::findByNumber(number)) {
        Contacts::drawName(display, 12, 65, contact->name, 36);
    }
    display.setTextSize(strlen(number) <= 18 ? 2 : 1);
    printAt(display, 77, number[0] ? number : incoming_ ? "Unknown caller" : "Enter number");
    if (busy()) {
        if (call_ != Call::Ending) Ui::button(display, End, call_ == Call::Incoming ? "Decline" : "End call");
        if (call_ == Call::Incoming) Ui::button(display, Confirm, "Answer");
    } else {
        for (int i = 0; i < 12; ++i) Ui::button(display, digitButton(i), Keys[i]);
        Ui::button(display, Recents, "Sym Recents");
        if (length_) Ui::button(display, Contact, "N Contact");
        Ui::button(display, Back, "Back");
        Ui::button(display, Confirm, line_ == Line::Locked ? "Unlock SIM" : line_ == Line::Ready ? "Call" : "Refresh");
    }
    display.setTextSize(1);
    printAt(display, 310, notice_);
}

void PhoneMenu::drawRecents(Adafruit_GFX& display) const
{
    display.setCursor(12, 48);
    display.printf("Recents %u", static_cast<unsigned>(history_.count()));
    if (contactNumber()[0]) Ui::button(display, RecentContact, "N Contact");
    if (history_.count()) Ui::button(display, Clear, "D Clear");
    if (!history_.count()) printAt(display, 73, "No call history yet.");
    const unsigned first = recent_ / RecentRows * RecentRows;
    for (unsigned i = 0; i < RecentRows && first + i < history_.count(); ++i) {
        const auto row = recentRow(i);
        const auto& entry = history_.at(first + i);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (recent_ == first + i) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        display.setCursor(21, row.y + 4);
        const auto* contact = Contacts::findByNumber(entry.number);
        if (contact) Contacts::drawName(display, 21, row.y + 4, contact->name, 34);
        else display.print(entry.number[0] ? entry.number : "Unknown number");
        display.setCursor(21, row.y + 15);
        const char* kind = PhoneHistory::label(entry.kind);
        display.print(kind);
        if (contact && strlen(kind) + 1 + strlen(entry.number) <= 34) {
            display.print(" ");
            display.print(entry.number);
        }

        char stamp[24] = "Time unknown";
        time_t utc = entry.utc;
        tm local{};
        if (utc && localtime_r(&utc, &local)) strftime(stamp, sizeof(stamp), "%d.%m.%Y %H:%M", &local);
        display.setCursor(21, row.y + 25);
        display.print(stamp);
        if (entry.kind == PhoneHistory::Kind::Incoming || entry.kind == PhoneHistory::Kind::Outgoing) {
            display.printf("   %lu:%02lu", static_cast<unsigned long>(entry.seconds / 60),
                           static_cast<unsigned long>(entry.seconds % 60));
        }
    }
    Ui::button(display, RecentBack, "Back");
    if (first) Ui::button(display, Previous, "Q Prev");
    if (first + RecentRows < history_.count()) Ui::button(display, Next, "P Next");
    if (notice_[0]) printAt(display, 310, notice_);
    else if (!history_.stored()) printAt(display, 310, "History storage unavailable");
    else if (history_.count()) printAt(display, 310, "Enter fills the dialer");
}

void PhoneMenu::printStatus() const
{
    if (view_ == View::Recents) {
        history_.printStatus();
        return;
    }
    if (view_ == View::ConfirmClear) {
        Serial.println("Phone history | Awaiting clear confirmation");
        return;
    }
    Serial.printf("Phone | %s | %s | Number length: %u\n", lineLabel(), callLabel(), length_);
}

bool PhoneMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
