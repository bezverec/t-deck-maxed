#pragma once

#include <Adafruit_GFX.h>

#include "contacts.h"
#include "keypad_layout.h"

class ContactsMenu {
public:
    void open(bool pickingRecipient = false);
    const char* openForNumber(const char* number);
    bool editing() const { return view_ == View::Search || view_ == View::Edit; }
    bool handleKey(Keypad::Key key, bool shifted);
    void handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    bool takeRedraw();
    void printStatus() const;
    bool pickingRecipient() const { return pickingRecipient_; }
    const Contacts::Entry* takeSelectedNumber();

private:
    enum class View : uint8_t { List, Search, Detail, Edit, Remove };
    void refresh();
    void select(int row);
    void browse(int direction);
    void showList();
    void showSearch();
    void showDetails();
    void showEditor(bool newContact);
    void save();
    void remove();
    void type(Keypad::Key key, bool shifted);
    void drawList(Adafruit_GFX& display) const;
    void drawContact(Adafruit_GFX& display) const;

    View view_ = View::List;
    bool redraw_ = false;
    bool symbols_ = false;
    bool phoneField_ = false;
    bool adding_ = false;
    bool pickingRecipient_ = false;
    bool numberRequested_ = false;
    char query_[Contacts::NameBytes]{};
    Contacts::Entry draft_{};
    uint8_t results_[Contacts::Capacity]{};
    int total_ = 0;
    int selected_ = 0;
    int first_ = 0;
    size_t index_ = 0;
    const char* notice_ = "";
};
