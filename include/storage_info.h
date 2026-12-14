#pragma once

#include <Adafruit_GFX.h>

namespace StorageInfo {
void refresh();
void report();
void draw(Adafruit_GFX& display);
}
