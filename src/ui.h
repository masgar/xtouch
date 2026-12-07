#pragma once
#include "config.h"

namespace ui {
    void begin(const Config &c);
    void showTab(int index);   // builds all screens and the periodic refresh timer
}
