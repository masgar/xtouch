#include "files.h"
#include "cloud.h"
#include "display.h"
#include "filelist.h"
#include "ftps.h"
#include <Preferences.h>
#include <WiFi.h>
#include <esp_system.h>
#include <lvgl.h>
#include <algorithm>
#include <time.h>
#include <vector>

static const char *NS = "xtfiles";
static const int MAX_FILES = 150;          // per folder, the newest are kept
static const int ROWS = 4;
static const uint32_t IDLE_MS = 3 * 60 * 1000;

// ---------- what survives the restarts ----------

struct SlotInfo {
    int8_t tray;              // global AMS tray 0..15, -1 = external spool
    bool hasColor;
    uint32_t color;
    char name[24];
};

struct JobBlob {
    char file[160];
    bool inCache, leveling, timelapse;
    int8_t tray;
    uint8_t plate;
};

void files::open(const AmsState &ams) {
    SlotInfo slots[17];
    int n = 0;
    auto add = [&](int tray, const AmsTray &t) {
        SlotInfo &s = slots[n++];
        s = SlotInfo();
        s.tray = tray;
        s.hasColor = t.hasColor;
        s.color = t.color;
        strlcpy(s.name, t.name, sizeof s.name);
    };
    for (int u = 0; u < ams.count; u++) {
        const AmsUnit &unit = ams.unit[u];
        if (unit.id < 0 || unit.id > 3) continue;                  // AMS HT is not supported for printing
        for (int i = 0; i < unit.trayCount && i < AMS_TRAYS; i++)
            if (unit.tray[i].loaded) add(unit.id * AMS_TRAYS + i, unit.tray[i]);
    }
    add(-1, ams.external);

    Preferences p;
    p.begin(NS, false);
    p.putBytes("slots", slots, n * sizeof(SlotInfo));
    p.putBool("open", true);
    p.end();
    ESP.restart();
}

bool files::requested() {
    Preferences p;
    p.begin(NS, false);
    bool open = p.getBool("open", false);
    if (open) p.remove("open");          // once: a crash in files mode leads back to the normal screen
    p.end();
    return open;
}

bool files::takeJob(PrintJob &job) {
    Preferences p;
    p.begin(NS, false);
    JobBlob b;
    bool ok = p.getBytesLength("job") == sizeof b && p.getBytes("job", &b, sizeof b) == sizeof b;
    p.remove("job");                     // erased before use: a print is never started twice
    p.end();
    if (!ok || esp_reset_reason() != ESP_RST_SW) return false;     // only right after the browser's restart
    b.file[sizeof b.file - 1] = 0;
    job.file = b.file;
    job.inCache = b.inCache;
    job.leveling = b.leveling;
    job.timelapse = b.timelapse;
    job.tray = b.tray;
    job.plate = b.plate;
    return true;
}

// ---------- listing ----------

struct SdFile {
    std::string name;
    uint32_t key;
    uint32_t plateKey;       // date of the extracted gcode that gave the plate
    uint8_t month, day, plate;
};

struct Extracted { uint32_t hash, key; uint8_t plate; };

struct Folder {
    const char *dir, *title;
    std::vector<SdFile> files;
    std::vector<Extracted> gcode;
};

static Folder folders[2] = {{"/cache", "Recent", {}, {}}, {"/", "SD card", {}, {}}};
static int nowYear = 0, nowMonth = 0;

static uint32_t hashOf(const std::string &s) {
    uint32_t h = 2166136261u;
    for (char c : s) h = (h ^ (uint8_t)c) * 16777619u;
    return h;
}

static void onLine(const char *line, void *ctx) {
    Folder &f = *(Folder *)ctx;
    ListLine l;
    if (!parseListLine(line, l) || l.dir) return;
    uint32_t key = dateKey(l, nowYear, nowMonth);
    std::string base;
    int plate;
    if (gcodePlate(l.name, base, plate)) {
        if (f.gcode.size() < 600) f.gcode.push_back({hashOf(base), key, (uint8_t)plate});
        return;
    }
    if (modelBase(l.name).empty() || l.name.size() >= sizeof(JobBlob::file)) return;
    SdFile file{l.name, key, 0, (uint8_t)l.month, (uint8_t)l.day, 0};
    if ((int)f.files.size() < MAX_FILES) {
        f.files.push_back(file);
        return;
    }
    auto oldest = std::min_element(f.files.begin(), f.files.end(), [](const SdFile &a, const SdFile &b) { return a.key < b.key; });
    if (oldest->key < key) *oldest = file;
}

// Newest first; the plate comes from the extracted gcode, else from the name, else it is the first one.
static void finish(Folder &f) {
    for (SdFile &file : f.files) {
        std::string base = modelBase(file.name);
        uint32_t h = hashOf(base);
        for (const Extracted &e : f.gcode)
            if (e.hash == h && e.key >= file.plateKey) {
                file.plateKey = e.key;
                file.plate = e.plate;
            }
        if (!file.plate) file.plate = plateSuffix(base) > 0 ? plateSuffix(base) : 1;
    }
    f.gcode.clear();
    f.gcode.shrink_to_fit();
    std::sort(f.files.begin(), f.files.end(), [](const SdFile &a, const SdFile &b) { return a.key > b.key; });
}

// ---------- screens ----------

static const lv_color_t C_BG = lv_color_hex(0x15171A);
static const lv_color_t C_CARD = lv_color_hex(0x24272C);
static const lv_color_t C_CARD2 = lv_color_hex(0x33373E);
static const lv_color_t C_TEXT = lv_color_hex(0xE6EDF3);
static const lv_color_t C_MUTED = lv_color_hex(0x8C929B);
static const lv_color_t C_ACCENT = lv_color_hex(0xE8453C);

static SlotInfo slots[17];
static int slotCount = 0;
static int folder = 0, pageNo = 0, selected = -1, slotSel = -1;
static bool leveling = true, timelapse = false;
static lv_obj_t *slotBtn[17], *btnPrint, *btnLevel, *btnLapse;

static void showList();
static void showFile();

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, const char *text, lv_event_cb_t cb, intptr_t user = 0,
                        lv_color_t bg = C_CARD2) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_color(b, C_ACCENT, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 4, 0);
    lv_obj_t *l = label(b, text, &lv_font_montserrat_14, C_TEXT);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)user);
    return b;
}

// Screens are rebuilt from inside button events, so the old widgets are deleted asynchronously.
static lv_obj_t *current = nullptr;
static lv_obj_t *newScreen() {
    if (current) {
        lv_obj_add_flag(current, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(current);
    }
    current = lv_obj_create(lv_screen_active());
    lv_obj_set_size(current, 320, 240);
    lv_obj_set_style_bg_color(current, C_BG, 0);
    lv_obj_set_style_border_width(current, 0, 0);
    lv_obj_set_style_radius(current, 0, 0);
    lv_obj_set_style_pad_all(current, 0, 0);
    lv_obj_remove_flag(current, LV_OBJ_FLAG_SCROLLABLE);
    return current;
}

static void message(const char *text, bool close) {
    lv_obj_t *s = newScreen();
    lv_obj_t *l = label(s, text, &lv_font_montserrat_14, C_TEXT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -16);
    if (close) button(s, 100, 180, 120, 40, "Back", [](lv_event_t *) { ESP.restart(); });
    lv_refr_now(nullptr);        // draw now, even from inside an event: blocking work or a restart follows
}

static void showList() {
    const Folder &f = folders[folder];
    int pages = max(1, ((int)f.files.size() + ROWS - 1) / ROWS);
    pageNo = constrain(pageNo, 0, pages - 1);
    lv_obj_t *s = newScreen();

    button(s, 4, 3, 56, 32, LV_SYMBOL_CLOSE, [](lv_event_t *) { ESP.restart(); });
    for (int i = 0; i < 2; i++)
        button(s, 66 + i * 126, 3, 122, 32, folders[i].title, [](lv_event_t *e) {
            folder = (int)(intptr_t)lv_event_get_user_data(e);
            pageNo = 0;
            showList();
        }, i, i == folder ? C_ACCENT : C_CARD2);

    if (f.files.empty()) {
        lv_obj_t *l = label(s, "No printable files here", &lv_font_montserrat_14, C_MUTED);
        lv_obj_center(l);
    }
    for (int r = 0; r < ROWS && pageNo * ROWS + r < (int)f.files.size(); r++) {
        int i = pageNo * ROWS + r;
        const SdFile &file = f.files[i];
        lv_obj_t *b = button(s, 4, 39 + r * 41, 312, 38, "", [](lv_event_t *e) {
            selected = (int)(intptr_t)lv_event_get_user_data(e);
            slotSel = -1;
            showFile();
        }, i, C_CARD);
        lv_obj_t *name = lv_obj_get_child(b, 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_label_set_text(name, modelBase(file.name).c_str());
        lv_obj_set_style_text_font(name, &lv_font_montserrat_12, 0);
        lv_obj_set_size(name, 258, 30);                       // two lines
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 4, 0);
        char when[8];
        snprintf(when, sizeof when, "%02d/%02d", file.day, file.month);
        lv_obj_t *d = label(b, when, &lv_font_montserrat_12, C_MUTED);
        lv_obj_align(d, LV_ALIGN_RIGHT_MID, -2, 0);
    }

    button(s, 4, 204, 90, 32, LV_SYMBOL_LEFT, [](lv_event_t *) { pageNo--; showList(); });
    button(s, 226, 204, 90, 32, LV_SYMBOL_RIGHT, [](lv_event_t *) { pageNo++; showList(); });
    char t[16];
    snprintf(t, sizeof t, "%d / %d", pageNo + 1, pages);
    lv_obj_t *l = label(s, t, &lv_font_montserrat_14, C_MUTED);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -12);
}

static void slotText(const SlotInfo &s, char *out, size_t n) {
    const char *name = s.name[0] ? s.name : "?";
    if (s.tray < 0) snprintf(out, n, "External\n%s", name);
    else if (s.tray < AMS_TRAYS) snprintf(out, n, "Slot %d\n%s", s.tray + 1, name);
    else snprintf(out, n, "%c%d\n%s", 'A' + s.tray / AMS_TRAYS, s.tray % AMS_TRAYS + 1, name);
}

static void paintChoices() {
    for (int i = 0; i < slotCount; i++)
        lv_obj_set_style_border_width(slotBtn[i], i == slotSel ? 3 : 0, 0);
    lv_label_set_text(lv_obj_get_child(btnLevel, 0), leveling ? "Leveling: ON" : "Leveling: OFF");
    lv_label_set_text(lv_obj_get_child(btnLapse, 0), timelapse ? "Timelapse: ON" : "Timelapse: OFF");
    if (slotSel < 0) lv_obj_add_state(btnPrint, LV_STATE_DISABLED);
    else lv_obj_remove_state(btnPrint, LV_STATE_DISABLED);
}

static void startChosen() {
    const SdFile &file = folders[folder].files[selected];
    JobBlob b = {};
    strlcpy(b.file, file.name.c_str(), sizeof b.file);
    b.inCache = folder == 0;
    b.leveling = leveling;
    b.timelapse = timelapse;
    b.tray = slots[slotSel].tray;
    b.plate = file.plate;
    Preferences p;
    p.begin(NS, false);
    bool ok = p.putBytes("job", &b, sizeof b) == sizeof b;
    p.end();
    if (!ok) { message("Could not save the print job", true); return; }
    message("Starting the print...", false);
    delay(500);
    ESP.restart();
}

static void confirmPrint(lv_event_t *) {
    if (slotSel < 0) return;
    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_obj_set_style_clip_corner(mb, false, 0);   // rounded clipping needs a layer buffer: not enough RAM
    lv_obj_set_style_bg_color(mb, C_CARD, 0);
    lv_obj_set_style_text_color(mb, C_TEXT, 0);
    lv_msgbox_add_text(mb, "Start the print?\nCheck that the bed is clear.\nThe whole file uses the\nchosen filament.");
    lv_obj_t *no = lv_msgbox_add_footer_button(mb, "Cancel");
    lv_obj_t *yes = lv_msgbox_add_footer_button(mb, "Print");
    lv_obj_add_event_cb(no, [](lv_event_t *e) { lv_msgbox_close((lv_obj_t *)lv_event_get_user_data(e)); }, LV_EVENT_CLICKED, mb);
    lv_obj_add_event_cb(yes, [](lv_event_t *e) {
        lv_msgbox_close((lv_obj_t *)lv_event_get_user_data(e));
        startChosen();
    }, LV_EVENT_CLICKED, mb);
}

static void showFile() {
    const SdFile &file = folders[folder].files[selected];
    lv_obj_t *s = newScreen();
    char title[200];
    snprintf(title, sizeof title, "%s  (plate %d)", modelBase(file.name).c_str(), file.plate);
    lv_obj_t *t = label(s, title, &lv_font_montserrat_12, C_TEXT);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(t, 8, 5);
    lv_obj_set_size(t, 304, 32);

    lv_obj_t *grid = lv_obj_create(s);                 // filament choice, scrolls with several AMS units
    lv_obj_set_pos(grid, 0, 40);
    lv_obj_set_size(grid, 320, 112);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_style_pad_all(grid, 0, 0);
    for (int i = 0; i < slotCount; i++) {
        char text[40];
        slotText(slots[i], text, sizeof text);
        slotBtn[i] = button(grid, 4 + (i % 3) * 105, (i / 3) * 56, 102, 52, text, [](lv_event_t *e) {
            slotSel = (int)(intptr_t)lv_event_get_user_data(e);
            paintChoices();
        }, i);
        lv_obj_set_style_border_color(slotBtn[i], C_TEXT, 0);
        lv_obj_t *l = lv_obj_get_child(slotBtn[i], 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(l, 90);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        if (slots[i].hasColor) {                       // readable text on the filament color
            uint32_t c = slots[i].color;
            int luma = (((c >> 16) & 0xFF) * 30 + ((c >> 8) & 0xFF) * 59 + (c & 0xFF) * 11) / 100;
            lv_obj_set_style_bg_color(slotBtn[i], lv_color_hex(c), 0);
            lv_obj_set_style_text_color(l, lv_color_hex(luma > 140 ? 0x15171A : 0xE6EDF3), 0);
        }
    }
    btnLevel = button(s, 4, 156, 154, 36, "", [](lv_event_t *) { leveling = !leveling; paintChoices(); });
    btnLapse = button(s, 162, 156, 154, 36, "", [](lv_event_t *) { timelapse = !timelapse; paintChoices(); });
    button(s, 4, 196, 154, 40, "Back", [](lv_event_t *) { showList(); });
    btnPrint = button(s, 162, 196, 154, 40, "Print", confirmPrint, 0, C_ACCENT);
    paintChoices();
}

// ---------- entry point ----------

static void pump(uint32_t ms) {
    for (uint32_t t = millis(); millis() - t < ms;) {
        display::loop();
        delay(5);
    }
}

static void waitForRestart() {
    enableLoopWDT();         // from here on nothing blocks: a frozen screen restarts the board
    for (;;) {
        feedLoopWDT();
        pump(100);
        if (lv_display_get_inactive_time(nullptr) > IDLE_MS) ESP.restart();   // back to the live screen
    }
}

void files::run(const Config &c) {
    Preferences p;
    p.begin(NS, true);
    slotCount = p.getBytes("slots", slots, sizeof slots) / sizeof(SlotInfo);
    p.end();

    lv_obj_set_style_bg_color(lv_screen_active(), C_BG, 0);
    message("Loading files...", false);

    WiFi.mode(WIFI_STA);
    WiFi.begin(c.ssid.c_str(), c.wifiPass.c_str());
    for (uint32_t t = millis(); WiFi.status() != WL_CONNECTED && millis() - t < 20000;) pump(50);
    if (WiFi.status() != WL_CONNECTED) {
        message("Wi-Fi not available", true);
        waitForRestart();
    }

    cloud::startClock();                                    // only to sort the dates across the new year
    for (uint32_t t = millis(); time(nullptr) < 1700000000 && millis() - t < 3000;) pump(50);
    time_t now = time(nullptr);
    if (now > 1700000000) {
        struct tm tm;
        gmtime_r(&now, &tm);
        nowYear = tm.tm_year + 1900;
        nowMonth = tm.tm_mon + 1;
    }

    for (Folder &f : folders) {
        String err;
        if (!ftps::list(c.printerIp, c.accessCode, f.dir, onLine, &f, err)) {
            Serial.printf("[files] %s: %s\n", f.dir, err.c_str());
            message(("Cannot read the SD card\n" + err).c_str(), true);
            waitForRestart();
        }
        finish(f);
        Serial.printf("[files] %s: %u files, free %u\n", f.dir, (unsigned)f.files.size(), ESP.getFreeHeap());
    }
    WiFi.disconnect(true);

    showList();
    waitForRestart();
}
