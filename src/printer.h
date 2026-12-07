#pragma once
#include <Arduino.h>
#include "config.h"
#include "ams.h"

enum class JobState : uint8_t { Unknown, Idle, Prepare, Running, Pause, Finish, Failed };

struct PrinterState {
    bool connected = false;      // MQTT session up and at least one report received
    bool ready = false;          // connected and job state known: commands are accepted
    float nozzle = 0, nozzleTarget = 0;
    float bed = 0, bedTarget = 0;
    float chamber = 0;
    int progress = 0;            // %
    int remainingMin = 0;
    int layer = 0, totalLayers = 0;
    int speedLevel = 2;          // 1 silent, 2 standard, 3 sport, 4 ludicrous
    int fanPart = 0, fanAux = 0, fanChamber = 0;  // %
    bool light = false;
    JobState job = JobState::Unknown;
    char jobName[48] = "";
    int wifiDbm = 0;
    int amsStatus = 0;           // high byte 1 = changing filament
    int stage = 0;               // 22 unloading, 24 loading filament
    bool filamentInHead = false; // toolhead filament sensor
    uint32_t printError = 0;     // 0 = none; filament pauses are reported here too
};

// A print of a file already on the printer's SD card
struct PrintJob {
    String file;                 // "name.gcode.3mf" in the root, or "name.3mf" in /cache
    bool inCache = false;
    int plate = 1;
    int tray = 0;                // global AMS tray 0..15, -1 = external spool
    bool leveling = true, timelapse = false;
};

namespace printer {
    void begin(const Config &c);          // prepares the state, call before building the UI
    void start();                         // starts the network task (Wi-Fi up, UI already built)
    PrinterState state();                 // thread-safe copy
    void amsState(AmsState &out);         // thread-safe copy

    bool authRejected();                  // cloud mode: the server refuses the token

    // Commands: thread-safe, queued and sent by the network task. Dropped while the state is not ready.
    void home();
    void move(char axis, float mm);       // relative, axis X/Y/Z (Z+ = bed down, as on the printer)
    void setNozzleTarget(int c);
    void setBedTarget(int c);
    void setFan(int index, int percent);  // 1 = part cooling, 2 = auxiliary, 3 = chamber
    void setSpeedLevel(int level);        // 1..4
    void setLight(bool on);
    void loadFilament(int amsId, int slot, int nozzleTemp);   // regular AMS only (ids 0..3)
    void loadExternal(int nozzleTemp);
    void amsControl(const char *action);                      // "resume" or "done": answers a pause
    void unloadFilament(int nozzleTemp);
    void pause();
    void resume();
    void stop();
    void startPrint(const PrintJob &job);
}
