#pragma once

#include <stdint.h>

namespace Board {
// LILYGO T-Deck MAX pin map (TDeckMaxBoard.h).
constexpr int I2cSda = 13;
constexpr int I2cScl = 14;
constexpr uint8_t TouchAddress = 0x1A;
constexpr uint8_t AudioAddress = 0x18;
constexpr int TouchInterrupt = 12;
constexpr uint8_t ExpanderAddress = 0x20;
constexpr uint8_t KeypadAddress = 0x34;
constexpr int KeypadInterrupt = 15;
constexpr uint8_t FuelGaugeAddress = 0x55;
constexpr uint8_t HapticAddress = 0x5A;
constexpr uint8_t Sy6970Address = 0x6A;
constexpr uint8_t Bq25896Address = 0x6B;
constexpr uint8_t KeypadRows = 4;
constexpr uint8_t KeypadColumns = 10;

constexpr int SpiClock = 36;
constexpr int SpiMosi = 33;
constexpr int SpiMiso = 47;
constexpr int SdCs = 48;
constexpr int DisplayCs = 34;
constexpr int DisplayDc = 35;
constexpr int DisplayBusy = 37;
constexpr int DisplayReset = 9;
constexpr int DisplayLight = 41;
constexpr int KeyboardLight = 42;
constexpr int RadioCs = 3;
constexpr int RadioBusy = 6;
constexpr int RadioReset = 4;
constexpr int RadioIrq = 5;

// Pin names are from the ESP32-S3 perspective.
constexpr int ModemRx = 11;
constexpr int ModemTx = 10;
constexpr int GpsRx = 2;
constexpr int GpsTx = 16;
constexpr int AudioMclk = 38;
constexpr int AudioBclk = 39;
constexpr int AudioWs = 18;
// ESP32-side directions, verified on the MAX board.
constexpr int AudioDataOut = 40;
constexpr int AudioDataIn = 17;

// XL9555 pins, numbered from P00 = 0 and P10 = 8.
constexpr uint8_t ModemPower = 0;
constexpr uint8_t RadioPower = 1;
constexpr uint8_t GpsPower = 2;
constexpr uint8_t RadioAntenna = 4;
constexpr uint8_t MotorEnable = 5;
constexpr uint8_t AudioAmplifier = 6;
constexpr uint8_t TouchReset = 7;
constexpr uint8_t ModemPowerKey = 8;
constexpr uint8_t KeypadReset = 9;
constexpr uint8_t AudioRoute = 10;
}
