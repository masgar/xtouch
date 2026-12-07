#pragma once
#include <ArduinoJson.h>
#include <stdint.h>

// AMS state as reported by the printer. No Arduino dependencies, so it can be tested on a PC.

constexpr int AMS_MAX_UNITS = 12;     // 4 AMS + 8 AMS HT
constexpr int AMS_TRAYS = 4;

struct AmsTray {
    bool loaded = false;
    char name[24] = "";               // sub brand ("PLA Basic") or type ("PLA"), empty if not configured
    char type[8] = "";                // material ("PLA"), to match it with what a file needs
    uint32_t color = 0;               // 0xRRGGBB
    bool hasColor = false;
    int remain = -1;                  // %, -1 = unknown
    int tempMin = 0, tempMax = 0;     // nozzle range of the filament, 0 = unknown
};

struct AmsUnit {
    int id = -1;                      // 0..3 AMS, 128+ AMS HT
    int humidity = -1;                // index reported by the printer, -1 = unknown
    int humidityPct = -1;             // relative humidity, only on newer units
    int trayCount = 0;                // highest slot seen + 1
    AmsTray tray[AMS_TRAYS];
};

// Steps of a filament change, in the order the printer performs them
enum AmsStep { STEP_HEAT, STEP_CUT, STEP_PULL, STEP_PUSH, STEP_PURGE, STEP_COUNT };

// Step reported by the low byte of "ams_status" while its high byte is 1, or -1 if it names none
inline int amsStep(int amsStatus) {
    switch (amsStatus & 0xFF) {
        case 2: return STEP_HEAT;
        case 3: return STEP_CUT;
        case 4: return STEP_PULL;
        case 5: case 6: return STEP_PUSH;
        case 7: return STEP_PURGE;
        default: return -1;
    }
}

// A pause in a filament change where the printer waits for the user ("print_error")
struct AmsPrompt {
    uint32_t code;
    const char *text;
    const char *button;      // nullptr: nothing to press, it goes away when the user has acted
    const char *action;      // "ams_control" parameter sent by that button
    bool retry;              // also offer "Retry" (parameter "resume")
};

// nullptr if `code` is not a filament system code (0x07......)
const AmsPrompt *amsPrompt(uint32_t code);

struct AmsState {
    int count = 0;                    // 0 = no AMS connected
    int trayNow = 255;                // 255 none, 254 external spool
    int trayTar = 255;                // target of the running change, 255 = unload
    AmsTray external;                 // spool outside the AMS ("vt_tray")
    AmsUnit unit[AMS_MAX_UNITS];      // sorted by id

    bool isActive(const AmsUnit &u, int slot) const {
        return trayNow == (u.id >= 128 ? u.id : u.id * AMS_TRAYS + slot);
    }
};

// Adds to `print` (the filter object for the "print" key) the fields amsParse() needs.
void amsFilter(JsonObject print);

// Merges a report into `s`. `full` is true for complete reports ("msg": 0), which replace the unit list;
// partial reports only change the fields they carry.
void amsParse(AmsState &s, JsonObjectConst print, bool full);
