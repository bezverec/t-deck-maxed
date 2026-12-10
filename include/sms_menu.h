#pragma once

#include <Adafruit_GFX.h>

#include "keypad_layout.h"
#include "reader_pages.h"
#include "sms_inbox.h"

class SmsMenu {
public:
    enum class Action { None, Back, Contacts, Refresh, Unlock, Send, DeleteOne, DeleteAll };
    enum class Line { Checking, Ready, Locked, Unavailable };

    void begin() { inbox_.begin(); }
    void open();
    void setLine(Line line);
    void setRecipient(const char* number);
    void startInbox();
    void addMessage(const Sms::Message& message, Sms::Store store, uint16_t index, bool modemUnread);
    bool finishInbox(bool complete);
    const Sms::Inbox* exportInbox() const { return inboxComplete_ ? &inbox_ : nullptr; }
    unsigned unreadCount() const { return inbox_.unreadCount(); }
    void sending(bool active, const char* message, bool sent = false);
    void deleting();
    void deletionResult(const char* status);
    const Sms::Inbox::Entry* selectedMessage() const;
    const Sms::StoredPart& part(unsigned record) const { return inbox_.part(record); }
    bool showingInbox() const;
    bool editing() const;
    bool ready() const { return line_ == Line::Ready; }
    const char* recipient() const { return recipient_; }
    const char* text() const { return text_; }
    Action handleKey(Keypad::Key key, bool shifted);
    Action handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    enum class View { Inbox, Read, Recipient, Compose, Review, ConfirmDelete, ConfirmDeleteAll };
    static constexpr unsigned Visible = 4;
    void select(int delta);
    void openMessage();
    void newDraft(const char* number = "");
    void notice(const char* status);
    const char* viewLabel() const;
    const char* lineLabel() const;

    View view_ = View::Inbox;
    Line line_ = Line::Checking;
    bool symbols_ = false;
    bool redraw_ = false;
    bool sending_ = false;
    bool inboxComplete_ = false;
    unsigned selected_ = 0;
    uint32_t inboxSignature_ = 0;
    Sms::Inbox inbox_;
    std::string readText_;
    Reader::Pages pages_;
    char recipient_[Sms::NumberBytes]{};
    char text_[Sms::MaxComposeCharacters * 3 + 1]{};
    const char* notice_ = "";
};
