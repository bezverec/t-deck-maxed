#include "calculator.h"

#include <Arduino.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ui_layout.h"

namespace {
constexpr char Clear = 'c';
constexpr int Columns = 4;
constexpr int Rows = 5;
constexpr int ButtonWidth = 49;
constexpr int ButtonHeight = 29;
constexpr int ButtonSpacing = 6;

struct Button {
    char key;
    const char* label;
};

constexpr Button Buttons[Rows][Columns] = {
    {{Clear, "AC"}, {'\b', "Del"}, {'(', "("}, {')', ")"}},
    {{'7', "7"}, {'8', "8"}, {'9', "9"}, {'/', "/"}},
    {{'4', "4"}, {'5', "5"}, {'6', "6"}, {'*', "*"}},
    {{'1', "1"}, {'2', "2"}, {'3', "3"}, {'-', "-"}},
    {{'0', "0"}, {'.', "."}, {'=', "="}, {'+', "+"}},
};

Ui::Rect buttonRect(int row, int column)
{
    return {13 + column * (ButtonWidth + ButtonSpacing),
            128 + row * (ButtonHeight + ButtonSpacing), ButtonWidth, ButtonHeight};
}

bool binaryOperator(char key)
{
    return key == '+' || key == '-' || key == '*' || key == '/';
}

class Expression {
public:
    explicit Expression(const char* input) : next_(input) {}

    const char* evaluate(double& value)
    {
        value = sum();
        return error_ ? error_ : *next_ ? "Check expression" :
               !isfinite(value) ? "Number out of range" : nullptr;
    }

private:
    double sum()
    {
        double value = product();
        while (!error_ && (*next_ == '+' || *next_ == '-')) {
            const char op = *next_++;
            const double right = product();
            value = checked(op == '+' ? value + right : value - right);
        }
        return value;
    }

    double product()
    {
        double value = operand();
        while (!error_ && (*next_ == '*' || *next_ == '/')) {
            const char op = *next_++;
            const double right = operand();
            if (!error_ && op == '/' && right == 0) {
                error_ = "Cannot divide by zero";
                return 0;
            }
            if (!error_) {
                value = checked(op == '*' ? value * right : value / right);
            }
        }
        return value;
    }

    double operand()
    {
        bool negative = false;
        while (*next_ == '-' || *next_ == '+') {
            negative ^= *next_++ == '-';
        }
        double value;
        if (*next_ == '(') {
            ++next_;
            value = sum();
            if (*next_ != ')') {
                if (!error_) {
                    error_ = "Missing closing bracket";
                }
                return 0;
            }
            ++next_;
        } else {
            char* end;
            value = strtod(next_, &end);
            if (end == next_) {
                error_ = "Check expression";
                return 0;
            }
            next_ = end;
        }
        return checked(negative ? -value : value);
    }

    double checked(double value)
    {
        if (!error_ && !isfinite(value)) {
            error_ = "Number out of range";
        }
        return value;
    }

    const char* next_;
    const char* error_ = nullptr;
};
}

void Calculator::clear()
{
    length_ = 0;
    expression_[0] = result_[0] = '\0';
    error_ = nullptr;
    evaluated_ = false;
}

void Calculator::evaluate()
{
    if (!length_) {
        return;
    }
    double value;
    error_ = Expression(expression_).evaluate(value);
    evaluated_ = !error_;
    if (evaluated_) {
        snprintf(result_, sizeof(result_), "%.12g", value == 0 ? 0.0 : value);
    }
}

bool Calculator::handleKey(char key)
{
    if (key == '=' || key == '\n' || key == '\r') {
        evaluate();
        return length_ > 0;
    }
    if (key == Clear) {
        clear();
        return true;
    }
    if (key == '\b' || key == 127) {
        if (!length_) {
            return false;
        }
        expression_[--length_] = '\0';
    } else {
        if (!binaryOperator(key) && !(key >= '0' && key <= '9') &&
            key != '.' && key != ',' && key != '(' && key != ')') {
            return false;
        }
        if (evaluated_) {
            if (binaryOperator(key)) {
                strcpy(expression_, result_);
                length_ = strlen(expression_);
            } else {
                length_ = 0;
            }
        }
        if (length_ == sizeof(expression_) - 1) {
            error_ = "Expression too long";
            return true;
        }
        expression_[length_++] = key == ',' ? '.' : key;
        expression_[length_] = '\0';
    }
    error_ = nullptr;
    evaluated_ = false;
    result_[0] = '\0';
    return true;
}

bool Calculator::handleTap(int x, int y)
{
    for (int row = 0; row < Rows; ++row) {
        for (int column = 0; column < Columns; ++column) {
            if (buttonRect(row, column).contains(x, y)) {
                return handleKey(Buttons[row][column].key);
            }
        }
    }
    return false;
}

void Calculator::drawReadout(Adafruit_GFX& display) const
{
    display.drawRoundRect(12, ReadoutTop, 216, 70, 5, GxEPD_BLACK);
    if (evaluated_ || error_ || length_ > 33) {
        display.setTextSize(1);
        display.setCursor(20, 59);
        if (length_ > 33) {
            display.print("...");
            display.print(expression_ + length_ - 30);
        } else {
            display.print(expression_);
        }
    }
    const char* value = error_ ? error_ : evaluated_ ? result_ : length_ > 33 ? "" :
                        length_ ? expression_ : "0";
    const int width = strlen(value) * 6;
    const int scale = !error_ && width <= 99 ? 2 : 1;
    display.setTextSize(scale);
    display.setCursor(216 - width * scale, 84);
    display.print(value);
    display.setTextSize(1);
}

void Calculator::draw(Adafruit_GFX& display) const
{
    drawReadout(display);
    for (int row = 0; row < Rows; ++row) {
        for (int column = 0; column < Columns; ++column) {
            const auto rect = buttonRect(row, column);
            const auto* label = Buttons[row][column].label;
            display.drawRoundRect(rect.x, rect.y, rect.width, rect.height, 4, GxEPD_BLACK);
            const int scale = strlen(label) == 1 ? 2 : 1;
            display.setTextSize(scale);
            display.setCursor(rect.x + (rect.width - static_cast<int>(strlen(label)) * 6 * scale) / 2,
                              rect.y + (rect.height - 8 * scale) / 2);
            display.print(label);
        }
    }
    display.setTextSize(1);
    display.setCursor(12, 309);
    display.print("Enter =   Shift+Del AC   H Home");
}

void Calculator::printStatus() const
{
    Serial.printf("Calculator | %s | %s\n", expression_,
                  error_ ? error_ : evaluated_ ? result_ : "Editing");
}
