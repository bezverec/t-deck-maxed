#pragma once

#include "board_pins.h"

namespace Keypad {
constexpr char Alt = '\x01';
constexpr char Shift = '\x02';
constexpr char Sym = '\x03';
constexpr char Mic = '\x04';
constexpr char Enter = '\n';
constexpr char Delete = '\b';
constexpr char Unlock = 'u';

struct Key {
    char normal;
    char symbol;
    char extra;
};

inline Key decode(uint8_t index)
{
    // LILYGO's TCA8418 matrix numbers the columns right to left.
    constexpr char normal[Board::KeypadRows][Board::KeypadColumns + 1] = {
        "qwertyuiop", "asdfghjkl\b", "\x01" "zxcvbnm$\n", "\0\0\0\0\0\x02\x04 \x03\x02"
    };
    constexpr char symbols[Board::KeypadRows][Board::KeypadColumns + 1] = {
        "#123()_-+@", "*456/:;'\"\b", "\x01" "789?!,.=\n", "\0\0\0\0\0\x02" "0 \x03\x02"
    };
    constexpr char extra[Board::KeypadRows][Board::KeypadColumns + 1] = {
        "%&<>[\\]^{}", "|`~$12345\b", "\x01" "67890!?+\n", "\0\0\0\0\0\x02" "0 \x03\x02"
    };
    if (index == 0 || index > Board::KeypadRows * Board::KeypadColumns) {
        return {};
    }
    const uint8_t row = (index - 1) / Board::KeypadColumns;
    const uint8_t col = Board::KeypadColumns - 1 - (index - 1) % Board::KeypadColumns;
    return {normal[row][col], symbols[row][col], extra[row][col]};
}
}
