#include "notepad.h"

#include <Arduino.h>
#include <algorithm>
#include <ctype.h>

#include "organizer_store.h"
#include "ui_layout.h"

namespace {
constexpr int Rows = 6;
constexpr int Columns = 36;
constexpr int TextRows = 10;
constexpr Ui::Rect Previous{12, 244, 56, 27};
constexpr Ui::Rect Next{75, 244, 56, 27};
constexpr Ui::Rect Add{138, 244, 90, 27};
constexpr Ui::Rect Remove{12, 278, 90, 28};
constexpr Ui::Rect Left{12, 236, 40, 27};
constexpr Ui::Rect Right{60, 236, 40, 27};
constexpr Ui::Rect Symbols{108, 236, 52, 27};
constexpr Ui::Rect Newline{168, 236, 60, 27};
constexpr Ui::Rect Cancel{12, 274, 103, 30};
constexpr Ui::Rect Save{125, 274, 103, 30};

Ui::Rect row(int index) { return {12, 58 + index * 29, 216, 26}; }

void pathFor(int slot, char (&path)[24])
{
    snprintf(path, sizeof(path), "/note-v1-%02d", slot);
}

bool hasText(const char* note)
{
    for (const char* ch = note; *ch; ++ch) {
        if (*ch != ' ' && *ch != '\n') return true;
    }
    return false;
}

void preview(const char* text, char (&line)[32])
{
    while (*text == ' ' || *text == '\n') ++text;
    const size_t count = std::min(strcspn(text, "\n"), sizeof(line) - 1);
    memcpy(line, text, count);
    line[count] = 0;
}
}

void Notepad::begin()
{
    for (int slot = 0; slot < Capacity; ++slot) {
        char path[24];
        pathFor(slot, path);
        auto& note = notes_[slot];
        const size_t count = OrganizerStore::read(path, note.data(), note.size() - 1);
        note[count] = 0;
        if (!hasText(note.data())) note[0] = 0;
    }
}

void Notepad::open()
{
    showList(-1);
}

void Notepad::showList(int slot)
{
    selected_ = total_ = 0;
    for (int i = 0; i < Capacity; ++i) {
        if (!notes_[i][0]) continue;
        if (i == slot) selected_ = total_;
        slots_[total_++] = i;
    }
    view_ = View::List;
    notice_ = OrganizerStore::ready() ? "" : "Internal storage unavailable.";
    redraw_ = true;
}

void Notepad::edit(bool add)
{
    if (!OrganizerStore::ready()) return;
    if (add && total_ == Capacity) {
        notice_ = "Notepad is full.";
        return;
    }
    if (!add && !total_) return;
    if (add) {
        slot_ = std::find_if(notes_.begin(), notes_.end(), [](const Note& note) { return !note[0]; }) -
                notes_.begin();
    } else {
        slot_ = slots_[selected_];
    }
    draft_ = notes_[slot_];
    cursor_ = strlen(draft_.data());
    symbols_ = false;
    notice_ = "";
    view_ = View::Editor;
}

void Notepad::save()
{
    if (!hasText(draft_.data())) {
        notice_ = "Enter a note before saving.";
        return;
    }
    char path[24];
    pathFor(slot_, path);
    if (!OrganizerStore::write(path, draft_.data(), strlen(draft_.data()))) {
        notice_ = "Could not save note.";
        return;
    }
    notes_[slot_] = draft_;
    showList(slot_);
    notice_ = "Note saved.";
}

void Notepad::insert(char ch)
{
    const size_t length = strlen(draft_.data());
    if (length + 1 == draft_.size()) {
        notice_ = "512 character limit.";
        return;
    }
    auto* at = draft_.data() + cursor_;
    memmove(at + 1, at, length - cursor_ + 1);
    *at = ch;
    ++cursor_;
    notice_ = "";
}

void Notepad::moveCursor(int direction)
{
    cursor_ = constrain(static_cast<int>(cursor_) + direction, 0, static_cast<int>(strlen(draft_.data())));
}

bool Notepad::handleKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    constexpr char Escape = 27;
    if (view_ == View::List && (ch == Keypad::Delete || ch == Escape)) return true;
    redraw_ = true;
    if (view_ == View::Editor) {
        if (ch == Escape || (ch == Keypad::Delete && shifted)) showList(slot_);
        else if (ch == Keypad::Enter && !shifted) save();
        else if (ch == Keypad::Enter) insert('\n');
        else if (ch == Keypad::Sym) symbols_ = !symbols_;
        else if (ch == 6 || (symbols_ && shifted && ch == 'd')) moveCursor(1);
        else if (ch == 7 || (symbols_ && shifted && ch == 'a')) moveCursor(-1);
        else if (ch == Keypad::Delete && cursor_) {
            auto* at = draft_.data() + cursor_--;
            memmove(at - 1, at, strlen(at) + 1);
            notice_ = "";
        } else {
            const char input = symbols_ && key.symbol ? key.symbol : shifted ? toupper(ch) : ch;
            if (input >= ' ' && input <= '~') insert(input);
            else redraw_ = false;
        }
    } else if (view_ == View::ConfirmDelete) {
        if (ch == Escape || ch == Keypad::Delete) showList(slot_);
        else if (ch == Keypad::Enter) {
            char path[24];
            pathFor(slot_, path);
            if (OrganizerStore::remove(path)) {
                notes_[slot_] = {};
                showList(-1);
                notice_ = "Note deleted.";
            } else {
                notice_ = "Could not delete note.";
            }
        }
    } else {
        switch (ch) {
        case 'w': selected_ = std::max(0, selected_ - 1); break;
        case 's': selected_ = std::min(std::max(0, total_ - 1), selected_ + 1); break;
        case 'q': selected_ = std::max(0, (selected_ / Rows - 1) * Rows); break;
        case 'p':
            if ((selected_ / Rows + 1) * Rows < total_) selected_ = (selected_ / Rows + 1) * Rows;
            break;
        case 'n': edit(true); break;
        case Keypad::Enter: edit(false); break;
        case 'd':
            if (total_) {
                slot_ = slots_[selected_];
                view_ = View::ConfirmDelete;
                notice_ = "";
            }
            break;
        default: redraw_ = false; break;
        }
    }
    return false;
}

bool Notepad::handleTap(int x, int y)
{
    const auto press = [this](char ch, bool shifted = false) { return handleKey({ch, 0, 0}, shifted); };
    if (view_ != View::List) {
        if (Cancel.contains(x, y)) return press(27);
        if (Save.contains(x, y)) return press(Keypad::Enter);
        if (view_ == View::Editor) {
            if (Left.contains(x, y)) return press(7);
            if (Right.contains(x, y)) return press(6);
            if (Symbols.contains(x, y)) return press(Keypad::Sym);
            if (Newline.contains(x, y)) return press(Keypad::Enter, true);
        }
        return false;
    }
    if (Previous.contains(x, y)) return press('q');
    if (Next.contains(x, y)) return press('p');
    if (Add.contains(x, y)) return press('n');
    if (Remove.contains(x, y)) return press('d');
    const int first = selected_ / Rows * Rows;
    for (int i = 0; i < Rows && first + i < total_; ++i) {
        if (!row(i).contains(x, y)) continue;
        selected_ = first + i;
        return press(Keypad::Enter);
    }
    return false;
}

void Notepad::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    display.setCursor(12, 46);
    if (view_ == View::List) {
        display.printf("%d notes", total_);
        const int first = selected_ / Rows * Rows;
        for (int i = 0; i < Rows && first + i < total_; ++i) {
            const auto card = row(i);
            display.drawRect(card.x, card.y, card.width, card.height, GxEPD_BLACK);
            if (selected_ == first + i) display.fillRect(card.x + 1, card.y + 1, 4, card.height - 2, GxEPD_BLACK);
            char line[32];
            preview(notes_[slots_[first + i]].data(), line);
            display.setCursor(card.x + 9, card.y + 9);
            display.print(line);
        }
        if (first) Ui::button(display, Previous, "Q Prev");
        if (first + Rows < total_) Ui::button(display, Next, "P Next");
        if (OrganizerStore::ready()) Ui::button(display, Add, "N New");
        if (total_) Ui::button(display, Remove, "D Delete");
    } else if (view_ == View::ConfirmDelete) {
        display.print("Delete this note?");
        char line[32];
        preview(notes_[slot_].data(), line);
        display.setCursor(12, 74);
        display.print(line);
        Ui::button(display, Cancel, "Cancel");
        Ui::button(display, Save, "Delete");
    } else {
        display.print(symbols_ ? "Symbols active" : "Type on the keyboard");
        const char* text = draft_.data();
        uint16_t starts[TextSize]{};
        size_t lines = 1;
        int column = 0;
        for (size_t i = 0; text[i]; ++i) {
            if (text[i] == '\n' || ++column == Columns) {
                starts[lines++] = i + 1;
                column = 0;
            }
        }
        const size_t cursorLine = std::upper_bound(starts, starts + lines, cursor_) - starts - 1;
        const size_t first = cursorLine < TextRows ? 0 : cursorLine - TextRows + 1;
        for (size_t i = first; i < lines && i < first + TextRows; ++i) {
            const int y = 66 + (i - first) * 15;
            display.setCursor(12, y);
            for (size_t j = starts[i]; text[j] && text[j] != '\n' && j < starts[i] + Columns; ++j) {
                display.write(text[j]);
            }
            if (i == cursorLine) display.drawFastVLine(11 + (cursor_ - starts[i]) * 6, y, 9, GxEPD_BLACK);
        }
        Ui::button(display, Left, "<");
        Ui::button(display, Right, ">");
        Ui::button(display, Symbols, "Sym", symbols_);
        Ui::button(display, Newline, "New line");
        Ui::button(display, Cancel, "Cancel");
        Ui::button(display, Save, "Save");
    }
    if (notice_[0]) {
        display.setCursor(12, view_ == View::List ? 229 : 220);
        display.print(notice_);
    }
}

bool Notepad::takeRedraw()
{
    const bool value = redraw_;
    redraw_ = false;
    return value;
}

void Notepad::printStatus() const
{
    Serial.printf("Notepad | Notes: %d | View: %u | Draft: %u\n", total_, static_cast<unsigned>(view_),
                  editing() ? static_cast<unsigned>(strlen(draft_.data())) : 0U);
}
