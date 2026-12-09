#include "sms_menu.h"

#include <Arduino.h>
#include <ctype.h>

#include "contacts.h"
#include "ui_layout.h"

namespace {
constexpr Ui::Rect Left{12, 270, 104, 35};
constexpr Ui::Rect Right{124, 270, 104, 35};
constexpr Ui::Rect ContactsButton{12, 216, 216, 34};
constexpr Ui::Rect Previous{12, 232, 60, 28};
constexpr Ui::Rect Next{168, 232, 60, 28};
constexpr Ui::Rect Delete{78, 232, 84, 28};

Ui::Rect smsRow(unsigned row) { return {12, 66 + static_cast<int>(row) * 40, 216, 36}; }

void printAt(Adafruit_GFX& display, int x, int y, const char* text)
{
    display.setCursor(x, y);
    display.print(text);
}

void printPreview(Adafruit_GFX& display, int x, int y, const char* text, unsigned limit)
{
    char preview[36];
    Reader::displayText(text, preview, limit + 1);
    for (char* ch = preview; *ch; ++ch) if (*ch == '\n' || *ch == '\r') *ch = ' ';
    printAt(display, x, y, preview);
}

const char* contactLabel(const char* number)
{
    if (const auto* contact = Contacts::findByNumber(number)) return contact->name;
    return number[0] ? number : "Unknown sender";
}
}

void SmsMenu::open()
{
    view_ = View::Inbox;
    line_ = Line::Checking;
    count_ = selected_ = 0;
    inboxSignature_ = 0;
    limited_ = false;
    recipient_[0] = text_[0] = '\0';
    sending_ = false;
    notice("");
}

void SmsMenu::setLine(Line line)
{
    line_ = line;
    redraw_ = true;
}

void SmsMenu::setRecipient(const char* number)
{
    char normalized[Sms::NumberBytes]{};
    if (!Sms::normalizeNumber(number, normalized)) {
        notice("Enter a valid phone number.");
        return;
    }
    strlcpy(recipient_, normalized, sizeof(recipient_));
    view_ = View::Compose;
    symbols_ = false;
    notice("");
}

void SmsMenu::startInbox()
{
    count_ = 0;
    limited_ = false;
}

void SmsMenu::addMessage(const Sms::Message& message, Store store, uint16_t index)
{
    unsigned slot = 0;
    while (slot < count_ && strcmp(message.timestamp, inbox_[slot].message.timestamp) <= 0) ++slot;
    if (count_ == InboxLimit) limited_ = true;
    if (slot == InboxLimit) return;
    if (count_ < InboxLimit) ++count_;
    for (unsigned i = count_ - 1; i > slot; --i) inbox_[i] = inbox_[i - 1];
    inbox_[slot] = {message, store, index};
}

void SmsMenu::finishInbox(bool complete)
{
    const auto* snapshot = reinterpret_cast<const unsigned char*>(inbox_);
    uint32_t signature = 2166136261U ^ limited_;
    for (size_t i = 0; i < count_ * sizeof(*inbox_); ++i) signature = (signature ^ snapshot[i]) * 16777619U;
    redraw_ |= signature != inboxSignature_;
    inboxSignature_ = signature;
    if (selected_ >= count_) selected_ = count_ ? count_ - 1 : 0;
    constexpr char ReadError[] = "Could not read all SMS storage.";
    const bool displayingError = strcmp(notice_, ReadError) == 0;
    if (!complete && !displayingError) notice("Could not read all SMS storage.");
    else if (complete && displayingError) notice("");
}

void SmsMenu::sending(bool active, const char* message, bool sent)
{
    sending_ = active;
    if (sent) {
        recipient_[0] = text_[0] = '\0';
        view_ = View::Inbox;
    }
    notice(message);
}

void SmsMenu::deletionResult(const char* status)
{
    view_ = View::Inbox;
    notice(status);
}

const SmsMenu::StoredMessage* SmsMenu::selectedMessage() const
{
    return selected_ < count_ ? &inbox_[selected_] : nullptr;
}

bool SmsMenu::showingInbox() const { return view_ == View::Inbox; }
bool SmsMenu::editing() const { return view_ == View::Recipient || view_ == View::Compose; }

void SmsMenu::select(int delta)
{
    if (count_) selected_ = constrain(static_cast<int>(selected_) + delta, 0, static_cast<int>(count_) - 1);
    redraw_ = true;
}

void SmsMenu::openMessage()
{
    if (!count_) return;
    view_ = View::Read;
    pages_.reset(inbox_[selected_].message.text);
    notice("");
}

void SmsMenu::newDraft(const char* number)
{
    view_ = View::Recipient;
    recipient_[0] = text_[0] = '\0';
    symbols_ = false;
    notice("");
    if (*number) setRecipient(number);
}

void SmsMenu::notice(const char* status)
{
    notice_ = status;
    redraw_ = true;
}

SmsMenu::Action SmsMenu::handleKey(Keypad::Key key, bool shifted)
{
    if (sending_) return Action::None;
    const char ch = key.normal;
    const bool enter = ch == Keypad::Enter;
    const bool back = ch == 27 || (ch == Keypad::Alt && view_ != View::Compose);
    switch (view_) {
    case View::Inbox:
        if (back || ch == Keypad::Delete) return Action::Back;
        if (enter && line_ == Line::Locked) return Action::Unlock;
        if (ch == 'r' || (enter && line_ != Line::Ready)) return Action::Refresh;
        if (line_ != Line::Ready) break;
        if (ch == 'n') newDraft();
        else if (ch == 'd') { view_ = View::ConfirmDeleteAll; notice(""); }
        else if (enter) openMessage();
        else if (ch == 'w' || ch == 's') select(ch == 's' ? 1 : -1);
        else if (ch == 'q' || ch == 'p') select(ch == 'p' ? static_cast<int>(Visible) : -static_cast<int>(Visible));
        break;
    case View::Read:
        if (back || ch == Keypad::Delete) { view_ = View::Inbox; notice(""); }
        else if (ch == 'r') newDraft(inbox_[selected_].message.sender);
        else if (ch == 'd') { view_ = View::ConfirmDelete; notice(""); }
        else if (ch == 'q' && pages_.page()) redraw_ |= pages_.goTo(pages_.page() - 1);
        else if (ch == 'p' || enter) redraw_ |= pages_.goTo(pages_.page() + 1);
        break;
    case View::Recipient:
        if (back) { view_ = View::Inbox; notice(""); }
        else if (ch == Keypad::Sym || (enter && !recipient_[0])) return Action::Contacts;
        else if (enter) setRecipient(recipient_);
        else if (ch == Keypad::Delete) { Contacts::eraseLast(recipient_); notice(""); }
        else {
            const char symbol = key.symbol ? key.symbol : ch;
            const unsigned length = strlen(recipient_);
            if (length < sizeof(recipient_) - 1 && ((symbol >= '0' && symbol <= '9') || (symbol == '+' && !length))) {
                recipient_[length] = symbol;
                recipient_[length + 1] = '\0';
                notice("");
            }
        }
        break;
    case View::Compose:
        if (back) { view_ = View::Recipient; notice(""); }
        else if (enter && !shifted) {
            if (text_[0]) { view_ = View::Review; notice(""); }
            else notice("Write a message first.");
        } else if (ch == Keypad::Delete) { Contacts::eraseLast(text_); notice(""); }
        else if (ch == Keypad::Alt) { symbols_ = !symbols_; redraw_ = true; }
        else if (ch == Keypad::Sym) { redraw_ |= Contacts::accentLast(text_, sizeof(text_)); }
        else {
            const char input = enter ? '\n' : symbols_ ? key.symbol : shifted ? toupper(static_cast<unsigned char>(ch)) : ch;
            const unsigned length = strlen(text_);
            if (Sms::characterCount(text_) < static_cast<int>(Sms::MaxComposeCharacters) && length + 1 < sizeof(text_) &&
                ((input >= ' ' && input <= '~') || input == '\n')) {
                text_[length] = input;
                text_[length + 1] = '\0';
                notice("");
            }
        }
        break;
    case View::Review:
        if (back || ch == Keypad::Delete) { view_ = View::Compose; notice(""); }
        else if (enter) return Action::Send;
        break;
    case View::ConfirmDelete:
    case View::ConfirmDeleteAll:
        if (enter) return view_ == View::ConfirmDelete ? Action::DeleteOne : Action::DeleteAll;
        if (back || ch == Keypad::Delete) {
            view_ = view_ == View::ConfirmDelete ? View::Read : View::Inbox;
            notice("");
        }
        break;
    }
    return Action::None;
}

SmsMenu::Action SmsMenu::handleTap(int x, int y)
{
    if (sending_) return Action::None;
    if (view_ == View::Inbox) {
        if (Delete.contains(x, y)) return handleKey({'d', 0, 0}, false);
        if (Left.contains(x, y)) return Action::Refresh;
        if (Right.contains(x, y)) return handleKey({line_ == Line::Ready ? 'n' : Keypad::Enter, 0, 0}, false);
        if (Previous.contains(x, y) || Next.contains(x, y)) {
            select(Previous.contains(x, y) ? -static_cast<int>(Visible) : static_cast<int>(Visible));
        }
        const unsigned first = selected_ / Visible * Visible;
        for (unsigned i = 0; i < Visible && first + i < count_; ++i) {
            if (smsRow(i).contains(x, y)) { selected_ = first + i; openMessage(); break; }
        }
    } else {
        if (view_ == View::Read && Delete.contains(x, y)) return handleKey({'d', 0, 0}, false);
        if (view_ == View::Recipient && ContactsButton.contains(x, y)) return Action::Contacts;
        if (view_ == View::Read && Previous.contains(x, y)) return handleKey({'q', 0, 0}, false);
        if (view_ == View::Read && Next.contains(x, y)) return handleKey({'p', 0, 0}, false);
        if (Left.contains(x, y)) return handleKey({27, 0, 0}, false);
        if (Right.contains(x, y)) return handleKey({view_ == View::Read ? 'r' : Keypad::Enter, 0, 0}, false);
    }
    return Action::None;
}

const char* SmsMenu::viewLabel() const
{
    switch (view_) {
    case View::Inbox: return "Inbox";
    case View::Read: return "Read";
    case View::Recipient: return "Recipient";
    case View::Compose: return "Compose";
    case View::ConfirmDelete: return "Confirm delete";
    case View::ConfirmDeleteAll: return "Confirm delete all";
    default: return "Review";
    }
}

const char* SmsMenu::lineLabel() const
{
    switch (line_) {
    case Line::Checking: return "Checking modem...";
    case Line::Ready: return "SIM ready";
    case Line::Locked: return "SIM PIN required";
    default: return "SIM or modem unavailable";
    }
}

void SmsMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (view_ == View::Inbox) {
        display.setCursor(12, 48);
        if (line_ == Line::Ready) display.printf("Inbox (%u%s)", count_, limited_ ? "+" : "");
        else display.print(lineLabel());
        const unsigned first = selected_ / Visible * Visible;
        for (unsigned i = 0; i < Visible && first + i < count_; ++i) {
            const auto row = smsRow(i);
            const auto& sms = inbox_[first + i].message;
            display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
            if (selected_ == first + i) display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
            printPreview(display, 21, row.y + 7, contactLabel(sms.sender), 33);
            printPreview(display, 21, row.y + 21, sms.text, 33);
        }
        if (!count_ && line_ == Line::Ready) printAt(display, 12, 72, "No received messages.");
        if (first) Ui::button(display, Previous, "Q Prev");
        if (first + Visible < count_) Ui::button(display, Next, "P Next");
        Ui::button(display, Left, "R Refresh");
        if (line_ == Line::Ready || line_ == Line::Locked) {
            Ui::button(display, Right, line_ == Line::Ready ? "N New" : "Unlock SIM");
        }
        if (line_ == Line::Ready) Ui::button(display, Delete, "D Delete all");
    } else if (view_ == View::Read) {
        const auto& sms = inbox_[selected_].message;
        printPreview(display, 12, 47, contactLabel(sms.sender), 35);
        display.setCursor(12, 62);
        display.print(sms.timestamp);
        if (sms.totalParts > 1) display.printf("  Part %u/%u", sms.part, sms.totalParts);
        Reader::Pages::Lines lines;
        const unsigned count = pages_.read(lines);
        for (unsigned i = 0; i < count; ++i) printAt(display, 12, 81 + static_cast<int>(i) * 9, lines[i]);
        if (pages_.page()) Ui::button(display, Previous, "Q Prev");
        if (pages_.page() + 1 < pages_.count()) Ui::button(display, Next, "P Next");
        Ui::button(display, Left, "Back");
        Ui::button(display, Right, "R Reply");
        Ui::button(display, Delete, "D Delete");
    } else if (view_ == View::ConfirmDelete || view_ == View::ConfirmDeleteAll) {
        const bool all = view_ == View::ConfirmDeleteAll;
        printAt(display, 12, 49, all ? "Delete all stored SMS?" : "Delete this SMS?");
        if (all) printAt(display, 12, 67, "Includes all SMS on modem and SIM.");
        else printPreview(display, 12, 67, inbox_[selected_].message.text, 35);
        Ui::button(display, Left, "Cancel");
        Ui::button(display, Right, all ? "Delete all" : "Delete");
    } else {
        printAt(display, 12, 47, viewLabel());
        printAt(display, 12, 64, recipient_[0] ? recipient_ : "Enter the recipient number");
        if (view_ == View::Recipient) {
            Ui::button(display, ContactsButton, "Sym Choose from Contacts");
        } else {
            Reader::Pages preview;
            preview.reset(text_);
            if (preview.count()) preview.goTo(preview.count() - 1);
            Reader::Pages::Lines lines;
            const unsigned count = preview.read(lines);
            const unsigned first = count > 13 ? count - 13 : 0;
            for (unsigned i = first; i < count; ++i) printAt(display, 12, 84 + static_cast<int>(i - first) * 10, lines[i]);
            display.setCursor(12, 222);
            display.printf("%d/%u   %s", Sms::characterCount(text_), Sms::MaxComposeCharacters,
                           view_ == View::Review ? "Confirm recipient and text" : symbols_ ? "Symbols" : "Alt Symbols  Sym Accents");
        }
        if (!sending_) {
            Ui::button(display, Left, "Back");
            Ui::button(display, Right, view_ == View::Recipient ? "Next" : view_ == View::Compose ? "Review" : "Send");
        }
    }
    printPreview(display, 12, 309, notice_, 35);
}

void SmsMenu::printStatus() const
{
    Serial.printf("SMS | %s | %s | Inbox: %u | Recipient: %s | Characters: %d\n", viewLabel(), lineLabel(),
                  count_, recipient_[0] ? "set" : "empty", Sms::characterCount(text_));
}

bool SmsMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
