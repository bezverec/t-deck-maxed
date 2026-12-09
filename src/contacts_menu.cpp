#include "contacts_menu.h"

#include <algorithm>
#include <ctype.h>

#include "ui_layout.h"

namespace {
constexpr int Rows = 4;
constexpr Ui::Rect SearchBox{12, 47, 177, 29};
constexpr Ui::Rect Clear{195, 47, 33, 29};
constexpr Ui::Rect Previous{12, 246, 60, 29};
constexpr Ui::Rect Next{168, 246, 60, 29};
constexpr Ui::Rect New{12, 281, 103, 27};
constexpr Ui::Rect Find{123, 281, 105, 27};
constexpr Ui::Rect Name{12, 65, 216, 48};
constexpr Ui::Rect Number{12, 135, 216, 45};
constexpr Ui::Rect Left{12, 241, 104, 35};
constexpr Ui::Rect Right{124, 241, 104, 35};
constexpr Ui::Rect DeleteContact{124, 282, 104, 27};
constexpr Ui::Rect DialContact{12, 282, 104, 27};

Ui::Rect resultRow(int slot)
{
    return {12, 83 + slot * 39, 216, 36};
}

void printAt(Adafruit_GFX& display, int x, int y, const char* text)
{
    display.setCursor(x, y);
    display.print(text);
}

void drawName(Adafruit_GFX& display, int x, int y, const char* text, size_t columns, bool tail = false,
              size_t rows = 1)
{
    if (tail) {
        size_t width = 0;
        for (const char* cursor = text; *cursor;) {
            Contacts::nextGlyph(cursor);
            ++width;
        }
        while (width > columns) {
            Contacts::nextGlyph(text);
            --width;
        }
    }
    for (size_t i = 0; *text && i < columns * rows; ++i) {
        const auto glyph = Contacts::nextGlyph(text);
        const int left = x + 6 * (i % columns);
        const int top = y + 16 * (i / columns);
        if (i + 1 == columns * rows && *text) {
            display.drawChar(left, top, '.', GxEPD_BLACK, GxEPD_WHITE, 1);
            break;
        }
        display.drawChar(left, top, glyph.letter, GxEPD_BLACK, GxEPD_WHITE, 1);
        switch (glyph.accent) {
        case Contacts::Accent::None: break;
        case Contacts::Accent::Acute: display.drawLine(left + 2, top - 1, left + 3, top - 2, GxEPD_BLACK); break;
        case Contacts::Accent::Caron:
            display.drawPixel(left + 1, top - 2, GxEPD_BLACK);
            display.drawPixel(left + 2, top - 1, GxEPD_BLACK);
            display.drawPixel(left + 3, top - 2, GxEPD_BLACK);
            break;
        case Contacts::Accent::Ring: display.drawCircle(left + 2, top - 2, 1, GxEPD_BLACK); break;
        }
    }
}

const char* saveError(Contacts::Result result)
{
    switch (result) {
    case Contacts::Result::NameRequired: return "Enter a name";
    case Contacts::Result::InvalidName: return "Check the name";
    case Contacts::Result::InvalidNumber: return "Enter a valid phone number";
    case Contacts::Result::Full: return "Address book is full";
    case Contacts::Result::StorageError: return "Could not save contact";
    case Contacts::Result::Saved: return "";
    }
    return "";
}
}

void ContactsMenu::open(bool pickingRecipient)
{
    pickingRecipient_ = pickingRecipient;
    numberRequested_ = false;
    query_[0] = '\0';
    showList();
}

void ContactsMenu::refresh()
{
    total_ = 0;
    const auto* exact = Contacts::findByNumber(query_);
    for (size_t i = 0; i < Contacts::count(); ++i) {
        const auto& entry = Contacts::at(i);
        if (&entry == exact || Contacts::matches(entry, query_)) {
            results_[total_++] = i;
        }
    }
    std::sort(results_, results_ + total_, [exact](uint8_t a, uint8_t b) {
        const auto& first = Contacts::at(a);
        const auto& second = Contacts::at(b);
        if (exact == &first || exact == &second) {
            return &first == exact && &second != exact;
        }
        const int compare = Contacts::compareNames(first.name, second.name);
        return compare ? compare < 0 : a < b;
    });
    select(0);
}

void ContactsMenu::select(int row)
{
    selected_ = constrain(row, 0, max(0, total_ - 1));
    first_ = min(selected_, max(0, min(first_, max(0, total_ - Rows))));
    first_ = max(first_, selected_ - Rows + 1);
    redraw_ = true;
}

void ContactsMenu::browse(int direction)
{
    if (direction < 0 && first_ > 0) {
        select(first_ - 1);
    } else if (direction > 0 && first_ + Rows < total_) {
        select(first_ + Rows);
    }
}

void ContactsMenu::showList()
{
    view_ = View::List;
    notice_ = "";
    refresh();
}

void ContactsMenu::showSearch()
{
    view_ = View::Search;
    symbols_ = false;
    redraw_ = true;
}

void ContactsMenu::showDetails()
{
    if (total_) {
        index_ = results_[selected_];
        if (pickingRecipient_) {
            numberRequested_ = true;
            return;
        }
        view_ = View::Detail;
        notice_ = "";
        redraw_ = true;
    }
}

void ContactsMenu::showEditor(bool newContact)
{
    adding_ = newContact;
    draft_ = adding_ ? Contacts::Entry{} : Contacts::at(index_);
    view_ = View::Edit;
    symbols_ = phoneField_ = false;
    notice_ = "";
    redraw_ = true;
}

void ContactsMenu::save()
{
    const size_t index = adding_ ? Contacts::count() : index_;
    const auto result = Contacts::save(index, draft_);
    if (result != Contacts::Result::Saved) {
        notice_ = saveError(result);
        Serial.printf("Contacts | Save rejected | %s\n", notice_);
        redraw_ = true;
        return;
    }
    index_ = index;
    view_ = View::Detail;
    notice_ = "Saved on this device";
    refresh();
    redraw_ = true;
    Serial.printf("Contacts | %s | Count %u\n", adding_ ? "Added" : "Updated", static_cast<unsigned>(Contacts::count()));
}

void ContactsMenu::remove()
{
    if (Contacts::remove(index_)) {
        showList();
        Serial.printf("Contacts | Removed | Count %u\n", static_cast<unsigned>(Contacts::count()));
    } else {
        notice_ = "Could not delete contact";
        redraw_ = true;
    }
}

void ContactsMenu::type(Keypad::Key key, bool shifted)
{
    const bool searching = view_ == View::Search;
    const bool number = !searching && phoneField_;
    char* value = searching ? query_ : number ? draft_.phone : draft_.name;
    const size_t capacity = number ? sizeof(draft_.phone) : sizeof(draft_.name);
    const char ch = key.normal;
    if (ch == Keypad::Enter) {
        if (searching) {
            view_ = View::List;
            printStatus();
        } else if (phoneField_) {
            save();
        } else {
            phoneField_ = true;
        }
    } else if (ch == Keypad::Delete && shifted) {
        if (searching) {
            query_[0] = '\0';
            showList();
        } else if (adding_) {
            showList();
        } else {
            view_ = View::Detail;
        }
    } else if (ch == Keypad::Delete) {
        Contacts::eraseLast(value);
    } else if (ch == Keypad::Alt) {
        symbols_ = !symbols_;
    } else if (ch == Keypad::Sym && !number) {
        Contacts::accentLast(value, capacity);
    } else {
        const char input = number || symbols_ ? key.symbol : shifted ? toupper(static_cast<unsigned char>(ch)) : ch;
        const size_t length = strlen(value);
        if (input < ' ' || input > '~' || length + 1 >= capacity ||
            (number && !strchr("0123456789 +-().", input))) {
            return;
        }
        value[length] = input;
        value[length + 1] = '\0';
        notice_ = "";
    }
    if (view_ == View::Search) {
        refresh();
    }
    redraw_ = true;
}

bool ContactsMenu::handleKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    if (editing()) {
        type(key, shifted);
        return false;
    }
    if (view_ == View::Remove) {
        if (ch == Keypad::Enter) {
            remove();
        } else if (ch == Keypad::Delete) {
            view_ = View::Detail;
        }
    } else if (view_ == View::Detail) {
        if (ch == 'e' || ch == Keypad::Enter) {
            showEditor(false);
        } else if (ch == 'c') {
            numberRequested_ = true;
        } else if (ch == 'd') {
            view_ = View::Remove;
            notice_ = "";
        } else if (ch == Keypad::Delete) {
            showList();
        }
    } else if (ch == 'n' && Contacts::ready() && !pickingRecipient_) {
        showEditor(true);
    } else if (ch == 'f') {
        showSearch();
    } else if (ch == 'q' || ch == 'p') {
        browse(ch == 'q' ? -1 : 1);
    } else if (ch == 'w' || ch == 's') {
        select(selected_ + (ch == 's' ? 1 : -1));
    } else if (ch == Keypad::Enter) {
        showDetails();
    } else if (ch == Keypad::Delete) {
        return true;
    }
    redraw_ = true;
    return false;
}

void ContactsMenu::handleTap(int x, int y)
{
    if (view_ == View::List || view_ == View::Search) {
        if (SearchBox.contains(x, y) || Find.contains(x, y)) {
            showSearch();
        } else if (Clear.contains(x, y)) {
            query_[0] = '\0';
            refresh();
        } else if (New.contains(x, y) && Contacts::ready() && !pickingRecipient_) {
            showEditor(true);
        } else if (Previous.contains(x, y) || Next.contains(x, y)) {
            browse(Previous.contains(x, y) ? -1 : 1);
        } else {
            for (int slot = 0; slot < Rows && first_ + slot < total_; ++slot) {
                if (resultRow(slot).contains(x, y)) {
                    select(first_ + slot);
                    showDetails();
                    break;
                }
            }
        }
    } else if (view_ == View::Edit) {
        if (Name.contains(x, y)) {
            phoneField_ = false;
        } else if (Number.contains(x, y)) {
            phoneField_ = true;
        } else if (Left.contains(x, y)) {
            type({Keypad::Delete, Keypad::Delete, Keypad::Delete}, true);
        } else if (Right.contains(x, y)) {
            save();
        }
    } else if (view_ == View::Detail) {
        if (Left.contains(x, y)) {
            showList();
        } else if (Right.contains(x, y)) {
            showEditor(false);
        } else if (DialContact.contains(x, y)) {
            numberRequested_ = true;
        } else if (DeleteContact.contains(x, y)) {
            view_ = View::Remove;
            notice_ = "";
        }
    } else if (Left.contains(x, y)) {
        view_ = View::Detail;
    } else if (Right.contains(x, y)) {
        remove();
    }
    redraw_ = true;
}

void ContactsMenu::drawList(Adafruit_GFX& display) const
{
    const bool entering = view_ == View::Search;
    display.drawRect(SearchBox.x, SearchBox.y, SearchBox.width, SearchBox.height, GxEPD_BLACK);
    if (entering) {
        display.drawRect(SearchBox.x + 2, SearchBox.y + 2, SearchBox.width - 4, SearchBox.height - 4, GxEPD_BLACK);
    }
    if (*query_) {
        drawName(display, 18, 58, query_, 27, entering);
        Ui::button(display, Clear, "X");
    } else {
        printAt(display, 18, 58, entering ? "Type a name or number" : "Search by name or number");
    }
    if (!total_) {
        printAt(display, 16, 113, !Contacts::ready() ? "Contact storage unavailable" :
                                  *query_ ? "No matching contacts" : "No saved contacts");
    }
    for (int slot = 0; slot < Rows && first_ + slot < total_; ++slot) {
        const auto row = resultRow(slot);
        const auto& item = Contacts::at(results_[first_ + slot]);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (first_ + slot == selected_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        drawName(display, row.x + 12, row.y + 7, item.name, 32);
        printAt(display, row.x + 12, row.y + 22, item.phone);
    }
    if (first_ > 0) {
        Ui::button(display, Previous, "Q Prev");
    }
    if (first_ + Rows < total_) {
        Ui::button(display, Next, "P Next");
    }
    display.setCursor(79, 257);
    if (entering) {
        display.print("Enter Done");
    } else {
        display.printf("%d / %u", total_, static_cast<unsigned>(Contacts::count()));
    }
    if (Contacts::ready()) {
        if (pickingRecipient_) printAt(display, 12, 290, "Enter Select");
        else Ui::button(display, New, "N  New contact");
    }
    Ui::button(display, Find, "F  Search");
}

void ContactsMenu::drawContact(Adafruit_GFX& display) const
{
    const bool edit = view_ == View::Edit;
    const auto& entry = edit ? draft_ : Contacts::at(index_);
    printAt(display, 12, 51, "Name");
    printAt(display, 12, 121, "Phone number");
    display.drawRect(Name.x, Name.y, Name.width, Name.height, GxEPD_BLACK);
    display.drawRect(Number.x, Number.y, Number.width, Number.height, GxEPD_BLACK);
    if (edit) {
        const auto field = phoneField_ ? Number : Name;
        display.drawRect(field.x + 2, field.y + 2, field.width - 4, field.height - 4, GxEPD_BLACK);
    }
    drawName(display, 20, 77, entry.name, 33, false, 2);
    printAt(display, 20, 154, entry.phone);
    if (view_ == View::Remove) {
        printAt(display, 12, 202, notice_[0] ? notice_ : "Delete this contact?");
        Ui::button(display, Left, "Cancel");
        Ui::button(display, Right, "Confirm delete");
    } else if (edit) {
        printAt(display, 12, 195, notice_[0] ? notice_ : phoneField_ ?
                "Number keys type digits and +" : "Sym adds Czech accents");
        printAt(display, 12, 212, phoneField_ ? "Enter Save   Shift+Del Cancel" : "Enter Next   Shift+Del Cancel");
        Ui::button(display, Left, "Cancel");
        Ui::button(display, Right, "Save");
    } else {
        printAt(display, 12, 202, notice_);
        Ui::button(display, Left, "Del  Back");
        Ui::button(display, Right, "E  Edit");
        Ui::button(display, DialContact, "C  Dial");
        Ui::button(display, DeleteContact, "D  Delete");
    }
}

void ContactsMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (view_ == View::List || view_ == View::Search) {
        drawList(display);
    } else {
        drawContact(display);
    }
}

bool ContactsMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

const Contacts::Entry* ContactsMenu::takeSelectedNumber()
{
    const bool requested = numberRequested_;
    numberRequested_ = false;
    return requested ? &Contacts::at(index_) : nullptr;
}

void ContactsMenu::printStatus() const
{
    Serial.printf("Contacts | Results %d | Count %u | Storage %s\n", total_,
                  static_cast<unsigned>(Contacts::count()), Contacts::ready() ? "ready" : "unavailable");
}
