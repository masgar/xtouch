#pragma once
#include "config.h"
#include "printer.h"

namespace ui {
    void begin(const Config &c);
    void showTab(int index);   // builds all screens and the periodic refresh timer
    void startPrint(const PrintJob &job);   // sent once the printer is connected and idle
}
