#pragma once
#include <Arduino.h>

namespace display {
    void begin(uint8_t brightness);       // panel + LVGL + touch (runs touch calibration on first boot)
    void setBrightness(uint8_t b);
    void rotate();                        // turns screen and touch by 180 degrees, and remembers it
    void recalibrate();                   // forces a new touch calibration (blocking, on-screen)
    void loop();                          // call from the main loop
}
