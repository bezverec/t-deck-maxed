#pragma once

#include <Arduino.h>
#include "ui_layout.h"

class DisplayBenchmark {
public:
    static constexpr Ui::Rect backButton() { return {12, 258, 99, 36}; }
    static constexpr Ui::Rect runButton() { return {118, 258, 110, 36}; }

    bool running() const { return state_ == State::Running; }

    void start()
    {
        if (running()) return;
        state_ = State::Running;
        pass_ = frame_ = 0;
        Serial.println("Display test | Started");
    }

    void stop()
    {
        if (!running()) return;
        state_ = State::Idle;
        Serial.println("Display test | Cancelled");
    }

    // Return to the application loop between frames so callers can service
    // the keypad, incoming calls and radios. The two inspection holds are untimed.
    template <class Panel>
    void step(Panel& panel)
    {
        if (!running()) return;
        if (frame_ > Partials) {
            if (millis() - clearedAt_ < 2000) return;
            if (++pass_ == 2) {
                state_ = State::Done;
                report();
                return;
            }
            frame_ = 0;
        }

        const Ui::Rect area = pass_ ? Ui::Rect{40, 100, 160, 120} : Ui::Rect{0, 0, 240, 320};
        const uint32_t start = micros();
        if (frame_ == 0) {
            cycleStart_ = start;
            panel.setFullWindow();
        } else {
            panel.setPartialWindow(area.x, area.y, area.width, area.height);
        }
        panel.firstPage();
        do {
            panel.fillScreen(GxEPD_WHITE);
            drawPattern(panel, area);
        } while (panel.nextPage());
        panel.powerOff();
        const uint32_t end = micros();
        auto& stats = results_[pass_];
        stats.us[frame_] = end - start;
        if (frame_ == Partials) {
            stats.cycleUs = end - cycleStart_;
            clearedAt_ = millis();
        }
        Serial.printf("Display test | %dx%d | %s %u | %lu us\n", area.width, area.height,
                      frame_ ? "partial" : "full", frame_, static_cast<unsigned long>(stats.us[frame_]));
        ++frame_;
    }

    void report() const
    {
        if (state_ != State::Done) {
            Serial.println(running() ? "Display test | Running" : "Display test | Ready");
            return;
        }
        for (int i = 0; i < 2; ++i) {
            const auto& s = results_[i];
            Serial.printf("Display test | %s | Full %.1f ms | Partial avg %.1f ms | Max %.1f ms | Cycle %.2f fps\n",
                          i ? "160x120" : "240x320", s.us[0] / 1000.0, s.meanMs(), s.maxMs(), s.fps());
        }
        Serial.println("Display test | Done");
    }

    void draw(Adafruit_GFX& display) const
    {
        display.setTextSize(1);
        if (state_ == State::Done) {
            for (int i = 0; i < 2; ++i) {
                const auto& s = results_[i];
                const int y = 52 + i * 86;
                display.setTextSize(2);
                display.setCursor(12, y);
                display.printf("%s  %.2f fps", i ? "160x120" : "240x320", s.fps());
                display.setTextSize(1);
                display.setCursor(12, y + 25);
                display.printf("Full refresh   %.0f ms", s.us[0] / 1000.0);
                display.setCursor(12, y + 41);
                display.printf("Partial avg    %.0f ms", s.meanMs());
                display.setCursor(12, y + 57);
                display.printf("Partial max    %.0f ms", s.maxMs());
            }
            display.setCursor(12, 231);
            display.print("FPS includes 1 full + 5 partials.");
        } else {
            display.setCursor(12, 58);
            display.print("Two passes with flashing images.");
            display.setCursor(12, 85);
            display.print("1. Full area   240 x 320");
            display.setCursor(12, 103);
            display.print("2. Small area  160 x 120");
            display.setCursor(12, 141);
            display.print("Check for faint shapes when the");
            display.setCursor(12, 155);
            display.print("pattern clears for two seconds.");
            display.setCursor(12, 201);
            display.print("Tap or press Del to stop.");
        }
        Ui::button(display, backButton(), "Back");
        Ui::button(display, runButton(), state_ == State::Done ? "Run again" : "Run test", true);
        display.setCursor(12, 305);
        display.print("Enter Run    Del Diagnostics");
    }

private:
    static constexpr unsigned Partials = 5;
    struct Stats {
        uint32_t us[Partials + 1]{};
        uint32_t cycleUs = 0;
        double meanMs() const
        {
            uint32_t sum = 0;
            for (unsigned i = 1; i <= Partials; ++i) sum += us[i];
            return sum / (1000.0 * Partials);
        }
        double maxMs() const
        {
            uint32_t peak = 0;
            for (unsigned i = 1; i <= Partials; ++i) if (us[i] > peak) peak = us[i];
            return peak / 1000.0;
        }
        double fps() const { return cycleUs ? (Partials + 1) * 1e6 / cycleUs : 0; }
    };

    void drawPattern(Adafruit_GFX& display, Ui::Rect area) const
    {
        if (pass_ && frame_ == 0) {
            display.setTextSize(1);
            display.setCursor(40, 72);
            display.print("2/2  Small area  160x120");
            display.setCursor(40, 245);
            display.print("Tap or Del to stop");
        }
        if (frame_ == Partials) return;
        const int cell = area.width / 8;
        for (int row = 0; row < 2; ++row) {
            for (int col = (row + frame_) % 2; col < 8; col += 2) {
                display.fillRect(area.x + col * cell, area.y + row * cell, cell, cell, GxEPD_BLACK);
            }
        }
        const int radius = area.width / 10 - 1;
        const int cx = area.x + (2 * frame_ + 1) * area.width / 10;
        const int cy = area.y + area.height / 2 + cell / 2;
        display.fillCircle(cx, cy, radius, GxEPD_BLACK);
        display.setTextSize(1);
        display.setCursor(area.x + 8, area.y + area.height - 14);
        display.printf("%u/2   %dx%d    Frame %u", pass_ + 1, area.width, area.height, frame_ + 1);
    }

    enum class State { Idle, Running, Done };
    State state_ = State::Idle;
    Stats results_[2]{};
    unsigned pass_ = 0;
    unsigned frame_ = 0;
    uint32_t cycleStart_ = 0;
    uint32_t clearedAt_ = 0;
};
