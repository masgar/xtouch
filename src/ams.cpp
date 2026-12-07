#include "ams.h"
#include <stdio.h>
#include <stdlib.h>

// Meanings from Bambu's error table; C006, 8007 and C003 also seen on a real P1S
static const AmsPrompt PROMPTS[] = {
    {0x07FFC006, "Push the filament into the tube\nuntil it cannot go any farther.", "Continue", "resume", false},
    {0x07FFC009, "Push the filament into the tube\nuntil it cannot go any farther.", "Continue", "resume", false},
    {0x07FF8006, "Push the filament into the tube\nuntil it cannot go any farther.", "Retry", "resume", false},
    {0x07FF8007, "Look at the nozzle. Is filament\ncoming out? If not, push it in\na little and retry.", "Continue", "done", true},
    {0x07FFC00A, "Look at the nozzle. Is filament\ncoming out? If not, push it in\na little and retry.", "Continue", "done", true},
    {0x07FFC003, "Pull the filament out from\nthe spool holder.", nullptr, nullptr, false},
    {0x07FFC008, "Pull the filament out from\nthe spool holder.", nullptr, nullptr, false},
    {0x07FF8003, "Pull the filament out from\nthe spool holder.", "Retry", "resume", false},
    {0x07FF8001, "The filament was not cut.\nCheck the cutter.", nullptr, nullptr, false},
    {0x07FF8002, "The cutter is stuck. Check that\nthe cutter handle is out.", nullptr, nullptr, false},
    {0x07FF8004, "Could not pull the filament back.\nIs the filament or spool stuck?", "Retry", "resume", false},
    {0x07FF8005, "Could not feed the filament.\nCut its end flat, check the spool.", "Retry", "resume", false},
    {0x07FF8010, "Check whether the spool or the\nfilament is stuck.", "Retry", "resume", false},
    {0x07FF8013, "Purge timed out. Check for a\nstuck filament or a clog.", "Retry", "resume", false},
};

const AmsPrompt *amsPrompt(uint32_t code) {
    if ((code >> 24) != 0x07) return nullptr;
    for (const AmsPrompt &p : PROMPTS)
        if (p.code == code) return &p;
    static const AmsPrompt OTHER = {0, "The printer needs attention.\nSee its screen or Bambu Studio.", nullptr, nullptr, false};
    return &OTHER;
}

void amsFilter(JsonObject print) {
    JsonObject a = print["ams"].to<JsonObject>();
    for (const char *k : {"tray_now", "tray_tar", "ams_exist_bits", "tray_exist_bits"}) a[k] = true;
    JsonObject u = a["ams"].add<JsonObject>();
    for (const char *k : {"id", "humidity", "humidity_raw"}) u[k] = true;
    JsonObject t = u["tray"].add<JsonObject>();
    JsonObject ext = print["vt_tray"].to<JsonObject>();
    for (const char *k : {"id", "tray_type", "tray_sub_brands", "tray_color", "remain", "nozzle_temp_min", "nozzle_temp_max"}) {
        t[k] = true;
        ext[k] = true;
    }
}

// The printer sends most numbers as strings
static int toInt(JsonVariantConst v, int fallback) {
    if (v.is<const char *>()) {
        const char *s = v.as<const char *>();
        return *s ? atoi(s) : fallback;
    }
    return v.is<int>() ? v.as<int>() : fallback;
}

static void parseTray(AmsTray &t, JsonObjectConst j) {
    const char *type = j["tray_type"];
    const char *brand = j["tray_sub_brands"];
    if (type) snprintf(t.type, sizeof t.type, "%s", type);
    if (brand && *brand) snprintf(t.name, sizeof t.name, "%s", brand);
    else if (type) snprintf(t.name, sizeof t.name, "%s", type);

    const char *color = j["tray_color"];                 // "RRGGBBAA"
    if (color) {
        unsigned long rgba = strtoul(color, nullptr, 16);
        t.color = rgba >> 8;
        t.hasColor = (rgba & 0xFF) != 0;
    }
    t.remain = toInt(j["remain"], t.remain);
    t.tempMin = toInt(j["nozzle_temp_min"], t.tempMin);
    t.tempMax = toInt(j["nozzle_temp_max"], t.tempMax);
    if (type || brand || color) t.loaded = true;
}

// Returns the unit with this id, inserting it in order if needed; nullptr if the table is full.
static AmsUnit *unitById(AmsState &s, int id) {
    int i = 0;
    while (i < s.count && s.unit[i].id < id) i++;
    if (i < s.count && s.unit[i].id == id) return &s.unit[i];
    if (s.count >= AMS_MAX_UNITS) return nullptr;
    for (int k = s.count; k > i; k--) s.unit[k] = s.unit[k - 1];
    s.count++;
    s.unit[i] = AmsUnit();
    s.unit[i].id = id;
    return &s.unit[i];
}

void amsParse(AmsState &s, JsonObjectConst print, bool full) {
    JsonObjectConst ext = print["vt_tray"];
    if (!ext.isNull()) {
        if (full) s.external = AmsTray();
        parseTray(s.external, ext);
        s.external.loaded = s.external.name[0] != 0;     // no sensor: configured or not
    }

    JsonObjectConst a = print["ams"];
    if (a.isNull()) return;

    s.trayNow = toInt(a["tray_now"], s.trayNow);
    s.trayTar = toInt(a["tray_tar"], s.trayTar);

    JsonArrayConst units = a["ams"];
    if (full && !units.isNull()) s.count = 0;

    for (JsonObjectConst ju : units) {
        int id = toInt(ju["id"], -1);
        if (id < 0) continue;
        AmsUnit *u = unitById(s, id);
        if (!u) continue;
        u->humidity = toInt(ju["humidity"], u->humidity);
        u->humidityPct = toInt(ju["humidity_raw"], u->humidityPct);
        for (JsonObjectConst jt : ju["tray"].as<JsonArrayConst>()) {
            int slot = toInt(jt["id"], -1);
            if (slot < 0 || slot >= AMS_TRAYS) continue;
            if (slot >= u->trayCount) u->trayCount = slot + 1;
            parseTray(u->tray[slot], jt);
        }
    }

    // The bit masks tell what was unplugged or removed. They only cover the four regular AMS (ids 0..3).
    const char *unitBits = a["ams_exist_bits"];
    if (unitBits) {
        unsigned long bits = strtoul(unitBits, nullptr, 16);
        int kept = 0;
        for (int i = 0; i < s.count; i++) {
            int id = s.unit[i].id;
            if (id < 4 && !(bits & (1UL << id))) continue;
            if (kept != i) s.unit[kept] = s.unit[i];
            kept++;
        }
        s.count = kept;
    }

    const char *trayBits = a["tray_exist_bits"];
    if (trayBits) {
        unsigned long bits = strtoul(trayBits, nullptr, 16);
        for (int i = 0; i < s.count; i++) {
            AmsUnit &u = s.unit[i];
            if (u.id >= 4) continue;
            for (int slot = 0; slot < AMS_TRAYS; slot++) {
                if (bits & (1UL << (u.id * AMS_TRAYS + slot))) u.tray[slot].loaded = true;
                else u.tray[slot] = AmsTray();
            }
        }
    }
}
