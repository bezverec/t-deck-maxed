#pragma once

#include <Adafruit_GFX.h>

namespace BluetoothMenu {
enum class Action { None, Home, Settings };
void open(bool enabled);
void close();
bool update();
void draw(Adafruit_GFX& display);
Action handleKey(char key);
Action handleTap(int x, int y);
void printStatus();
}
