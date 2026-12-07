#pragma once
#include <Arduino.h>
#include "ams.h"
#include "config.h"
#include "printer.h"

// "Files mode": listing the SD card needs the memory used by MQTT and the main UI, so the board restarts
// into a small browser, and restarts again with the chosen print job.

namespace files {
    void open(const AmsState &ams);       // remembers the filaments and restarts into files mode
    bool requested();                     // true once after open()
    void run(const Config &c);            // the browser; never returns (it ends with a restart)
    bool takeJob(PrintJob &job);          // the job chosen in the browser, returned at most once
}
