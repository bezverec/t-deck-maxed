#include "touch_buttons.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_io.h"
#include "board_pins.h"

namespace {
enum class Controller { None, Cst3530, Cst3xx };
Controller controller = Controller::None;
volatile bool pending = false;
uint8_t held = 0;
bool fingerHeld = false;
uint32_t lastRead = 0;
constexpr uint8_t ButtonCount = 3;
constexpr uint8_t MaxRecords = 10;

struct TouchReport {
    uint8_t down = 0;
    uint8_t up = 0;
    bool positionReport = false;
    int16_t x = -1;
    int16_t y = -1;
};

void IRAM_ATTR onTouch()
{
    pending = true;
}

bool command(uint32_t value, uint8_t length = 4)
{
    Wire.beginTransmission(Board::TouchAddress);
    for (int byte = length - 1; byte >= 0; --byte) {
        Wire.write(static_cast<uint8_t>(value >> (byte * 8)));
    }
    return Wire.endTransmission() == 0;
}

bool readBytes(uint8_t* data, uint8_t length)
{
    if (Wire.requestFrom(Board::TouchAddress, length) != length) {
        return false;
    }
    for (uint8_t i = 0; i < length; ++i) {
        data[i] = Wire.read();
    }
    return true;
}

bool resetTouch()
{
    if (!BoardIO::setExpanderOutput(Board::TouchReset, false)) {
        return false;
    }
    delay(10);
    if (!BoardIO::writeExpanderPin(Board::TouchReset, true)) {
        return false;
    }
    delay(60);
    return true;
}

bool detectCst3530()
{
    command(0xD0000400);
    delay(2);
    if (!command(0xD0000400) || !command(0xD0000000) ||
        !command(0xD0000C00) || !command(0xD0000100)) {
        return false;
    }
    uint8_t info[50];
    if (!command(0xD0030000) || !readBytes(info, sizeof(info)) ||
        info[2] != 0xCA || info[3] != 0xCA) {
        return false;
    }
    Serial.printf("Touch buttons: CST3530 ready (%u keys reported).\n", static_cast<unsigned>(info[27]));
    return true;
}

bool detectCst3xx()
{
    if (!command(0xD101, 2)) {
        return false;
    }
    delay(2);
    uint8_t info[28];
    if (!command(0xD1F4, 2) || !readBytes(info, sizeof(info)) || !command(0xD109, 2)) {
        return false;
    }
    const uint16_t width = static_cast<uint16_t>(info[5] << 8) | info[4];
    const uint16_t height = static_cast<uint16_t>(info[7] << 8) | info[6];
    if (!width || !height || width > 1024 || height > 1024) {
        return false;
    }
    Serial.printf("Touch buttons: CST3xx ready (%u keys reported).\n", static_cast<unsigned>(info[3]));
    return true;
}

void recordKey(TouchReport& report, int id, bool down)
{
    if (id >= 0 && id < ButtonCount) {
        uint8_t& mask = down ? report.down : report.up;
        mask |= 1U << id;
    }
}

TouchReport readCst3530()
{
    uint8_t frame[4 + MaxRecords * 5];
    if (!command(0xD0070000) || !readBytes(frame, 9)) {
        command(0xD00002AB);
        return {};
    }
    const int keys = frame[3] >> 4;
    const int fingers = frame[3] & 0x0F;
    const int records = keys + fingers;
    const bool validLength = records <= MaxRecords &&
                             (records < 2 || readBytes(frame + 9, (records - 1) * 5));
    if (!command(0xD00002AB) || !validLength || frame[2] != 0xFF) {
        return {};
    }

    uint16_t checksum = 0x55;
    for (int i = 0; i < records * 5; ++i) {
        checksum += frame[4 + i];
    }
    if (checksum != (frame[0] | frame[1] << 8)) {
        return {};
    }
    TouchReport report;
    for (int i = 0; i < keys; ++i) {
        const uint8_t key = frame[8 + i * 5];
        recordKey(report, key & 0x0F, (key & 0xF0) != 0);
    }
    report.positionReport = fingers > 0 || keys == 0;
    for (int i = keys; i < records; ++i) {
        const uint8_t* point = frame + 4 + i * 5;
        if (point[4] >> 4) {
            report.x = point[0] | ((point[3] & 0x0F) << 8);
            report.y = point[1] | ((point[3] & 0xF0) << 4);
            break;
        }
    }
    return report;
}

TouchReport readCst3xx()
{
    uint8_t head[7];
    TouchReport report;
    if (command(0xD000, 2) && readBytes(head, sizeof(head)) &&
        head[6] == 0xAB && head[0] != 0xAB) {
        const int fingers = head[5] & 0x7F;
        const bool hasKeys = head[5] & 0x80;
        report.positionReport = fingers <= MaxRecords && (fingers > 0 || !hasKeys);
        if (report.positionReport && fingers > 0 && (head[0] & 0x0F) == 6) {
            report.x = (head[1] << 4) | (head[3] >> 4);
            report.y = (head[2] << 4) | (head[3] & 0x0F);
        }
        if (!hasKeys) {
            command(0xD000AB, 3);
            return report;
        }
        uint8_t state = head[0];
        uint8_t id = head[1];
        if (fingers > 0) {
            uint8_t tail[(MaxRecords - 1) * 5 + 3];
            const int length = (fingers - 1) * 5 + 3;
            if (fingers <= MaxRecords && command(0xD007, 2) && readBytes(tail, length)) {
                state = tail[length - 3];
                id = tail[length - 2];
            } else {
                state = 0;
            }
        }
        if (state & 0x80) {
            recordKey(report, (id >> 4) - 1, state == 0x83);
        }
    }
    command(0xD000AB, 3);
    return report;
}
}

namespace TouchInput {
void begin()
{
    pinMode(Board::TouchInterrupt, INPUT_PULLUP);
    if (resetTouch() && detectCst3530()) {
        controller = Controller::Cst3530;
    } else if (resetTouch() && detectCst3xx()) {
        controller = Controller::Cst3xx;
    } else {
        Serial.println("Touch buttons: controller unavailable.");
        return;
    }
    attachInterrupt(digitalPinToInterrupt(Board::TouchInterrupt), onTouch, FALLING);
}

Events read()
{
    if (controller == Controller::None || millis() - lastRead < 10) {
        return {};
    }
    noInterrupts();
    const bool received = pending;
    pending = false;
    interrupts();
    if (!received && digitalRead(Board::TouchInterrupt) == HIGH) {
        return {};
    }
    lastRead = millis();
    const TouchReport report = controller == Controller::Cst3530 ? readCst3530() : readCst3xx();
    Events events;
    events.buttons = report.down & ~held;
    held = (held | report.down) & ~report.up;
    if (report.positionReport) {
        const bool touching = report.x >= 0;
        if (touching && !fingerHeld) {
            events.x = report.x;
            events.y = report.y;
        }
        fingerHeld = touching;
    }
    return events;
}
}
