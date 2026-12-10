#pragma once

#include <Adafruit_GFX.h>
#include <array>

#include "keypad_layout.h"

class Notepad {
public:
    void begin();
    void open();
    bool editing() const { return view_ == View::Editor; }
    bool handleKey(Keypad::Key key, bool shifted);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    bool takeRedraw();
    void printStatus() const;

private:
    enum class View : uint8_t { List, Editor, ConfirmDelete };
    static constexpr int Capacity = 12;
    static constexpr size_t TextSize = 513;
    using Note = std::array<char, TextSize>;

    void showList(int slot);
    void edit(bool add);
    void save();
    void insert(char ch);
    void moveCursor(int direction);

    std::array<Note, Capacity> notes_{};
    std::array<int, Capacity> slots_{};
    Note draft_{};
    View view_ = View::List;
    int total_ = 0;
    int selected_ = 0;
    int slot_ = 0;
    size_t cursor_ = 0;
    bool symbols_ = false;
    bool redraw_ = false;
    const char* notice_ = "";
};
