#pragma once

#include <string.h>

#include "keypad_layout.h"
#include "reader_web.h"

class WebAddressInput {
public:
    void reset() { value_[0] = '\0'; overflow_ = false; resetKeyboard(); }
    void resetKeyboard() { mode_ = Mode::Lower; }
    const char* value() const { return value_; }
    bool overflowed() const { return overflow_; }

    void insertPrefix(const char* prefix = "https://")
    {
        if (!value_[0]) {
            for (; *prefix; ++prefix) edit(*prefix);
        }
    }

    bool edit(char key)
    {
        const size_t length = strlen(value_);
        if (key == Keypad::Delete && length) {
            value_[length - 1] = '\0';
            overflow_ = false;
            return true;
        }
        if (key <= ' ' || key > '~' || key == '|') return false;
        if (length + 1 == sizeof(value_)) {
            overflow_ = true;
        } else {
            value_[length] = key;
            value_[length + 1] = '\0';
        }
        return true;
    }

    char keyboard(Keypad::Key key, bool shifted)
    {
        if (key.normal == Keypad::Sym) {
            mode_ = mode_ == Mode::Lower ? Mode::Upper : mode_ == Mode::Upper ? Mode::Extra : Mode::Lower;
            return 0;
        }
        if (key.normal < ' ') return key.normal;
        if (mode_ == Mode::Extra) return key.extra;
        if (shifted) return key.symbol;
        if (mode_ == Mode::Upper && key.normal >= 'a' && key.normal <= 'z') return key.normal - ('a' - 'A');
        return key.normal;
    }

    const char* modeLabel() const
    {
        return mode_ == Mode::Lower ? "Sym: lowercase" : mode_ == Mode::Upper ? "Sym: uppercase" :
                                                                              "Sym: extra symbols";
    }

private:
    enum class Mode { Lower, Upper, Extra };
    Mode mode_ = Mode::Lower;
    char value_[ReaderWeb::UrlBytes]{};
    bool overflow_ = false;
};
