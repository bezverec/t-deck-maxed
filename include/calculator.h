#pragma once

#include <stddef.h>

class Adafruit_GFX;

class Calculator {
public:
    static constexpr int ReadoutTop = 48;
    static constexpr int ReadoutHeight = 76;

    bool handleKey(char key);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void drawReadout(Adafruit_GFX& display) const;
    void printStatus() const;

private:
    void clear();
    void evaluate();

    char expression_[49]{};
    char result_[24]{};
    size_t length_ = 0;
    const char* error_ = nullptr;
    bool evaluated_ = false;
};
