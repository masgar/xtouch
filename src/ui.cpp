#include "ui.h"
#include "cloud.h"
#include "display.h"
#include "files.h"
#include "printer.h"
#include <lvgl.h>

extern "C" const lv_image_dsc_t icon_bulb, icon_temp, icon_fan, icon_move, icon_spool, icon_folder;

// ---------- theme ----------
static const lv_color_t C_BG = lv_color_hex(0x15171A);
static const lv_color_t C_CARD = lv_color_hex(0x24272C);
static const lv_color_t C_CARD2 = lv_color_hex(0x33373E);
static const lv_color_t C_TEXT = lv_color_hex(0xE6EDF3);
static const lv_color_t C_MUTED = lv_color_hex(0x8C929B);
static const lv_color_t C_ACCENT = lv_color_hex(0xE8453C);
static const lv_color_t C_WARN = lv_color_hex(0xF2A93B);
static const lv_color_t C_DANGER = lv_color_hex(0xB3261E);

static Config conf;

// ---------- helpers ----------
static lv_obj_t *mkCard(lv_obj_t *parent, int w, int h) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, C_CARD, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 12, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *mkLabel(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

static lv_obj_t *mkBtn(lv_obj_t *parent, int w, int h, const char *text, lv_event_cb_t cb, void *user = nullptr,
                       lv_color_t bg = C_CARD2) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_color(b, C_ACCENT, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, C_TEXT, 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    return b;
}

static void setBtnText(lv_obj_t *b, const char *t) { lv_label_set_text(lv_obj_get_child(b, 0), t); }

static void styleSlider(lv_obj_t *s) {
    lv_obj_set_style_bg_color(s, C_CARD2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, C_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, C_TEXT, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 6, LV_PART_KNOB);
}

static void page(lv_obj_t *tab) {
    lv_obj_set_style_pad_all(tab, 6, 0);
    lv_obj_set_style_bg_opa(tab, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(tab, LV_OBJ_FLAG_SCROLLABLE);
}

// ---------- widgets that the refresh timer updates ----------
static lv_obj_t *arc, *lblPct, *lblState, *lblJob, *lblTime, *lblLayer;
static lv_obj_t *btnPause, *btnLight;
static lv_obj_t *homeTemp[3], *homeTgt[3];
static lv_obj_t *heatCur[3], *heatTgt[2];
static lv_obj_t *fanVal[3], *fanArc[3], *fanOnOff[3], *btnSpeed;
static lv_obj_t *bulb;
static const char *SPEEDS[4] = {"Silent", "Normal", "Sport", "Ludicrous"};
static lv_obj_t *moveBtns[7], *stepBtn[2];
static lv_obj_t *lblConn;
static float moveStep = 10;

// Buttons that send a command: disabled until the printer state is known.
static lv_obj_t *cmdBtns[24];
static int cmdCount = 0;
static lv_obj_t *lockable(lv_obj_t *b) {
    if (cmdCount < (int)(sizeof cmdBtns / sizeof cmdBtns[0])) cmdBtns[cmdCount++] = b;
    return b;
}

static void notice(const char *text) {
    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_obj_set_style_clip_corner(mb, false, 0);   // rounded clipping needs a layer buffer: not enough RAM
    lv_obj_set_style_bg_color(mb, C_CARD, 0);
    lv_obj_set_style_text_color(mb, C_TEXT, 0);
    lv_msgbox_add_text(mb, text);
    lv_obj_t *ok = lv_msgbox_add_footer_button(mb, "OK");
    lv_obj_add_event_cb(ok, [](lv_event_t *e) { lv_msgbox_close((lv_obj_t *)lv_event_get_user_data(e)); }, LV_EVENT_CLICKED, mb);
}

// A value the user just set is shown (in the warning color) until the printer confirms it.
// If that does not happen within 15 s, the real value comes back and a message says so.
struct Pending {
    int value = 0;
    uint32_t at = 0;
    bool active() const { return at != 0; }
    bool timedOut() {
        if (!at || millis() - at < 15000) return false;
        at = 0;
        return true;
    }
};
static Pending pendNozzle, pendBed;
static Pending pendFan[3];
static Pending pendSpeed;

// ---------- tab 1: home ----------
static void onPauseResume(lv_event_t *) {
    PrinterState s = printer::state();
    if (s.job == JobState::Pause) printer::resume();
    else if (s.job == JobState::Running) printer::pause();
}

static void onStopConfirm(lv_event_t *e) {
    lv_obj_t *mb = (lv_obj_t *)lv_event_get_user_data(e);
    printer::stop();
    lv_msgbox_close(mb);
}
static void onStopCancel(lv_event_t *e) { lv_msgbox_close((lv_obj_t *)lv_event_get_user_data(e)); }

static void onStop(lv_event_t *) {
    PrinterState s = printer::state();
    if (s.job != JobState::Running && s.job != JobState::Pause && s.job != JobState::Prepare) return;
    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_obj_set_style_clip_corner(mb, false, 0);   // rounded clipping needs a layer buffer: not enough RAM
    lv_obj_set_style_bg_color(mb, C_CARD, 0);
    lv_obj_set_style_text_color(mb, C_TEXT, 0);
    lv_msgbox_add_text(mb, "Stop the print?\nThis cannot be undone.");
    lv_obj_t *no = lv_msgbox_add_footer_button(mb, "Cancel");
    lv_obj_t *yes = lv_msgbox_add_footer_button(mb, "Stop");
    lv_obj_set_style_bg_color(yes, C_DANGER, 0);
    lv_obj_add_event_cb(no, onStopCancel, LV_EVENT_CLICKED, mb);
    lv_obj_add_event_cb(yes, onStopConfirm, LV_EVENT_CLICKED, mb);
}

static void onLight(lv_event_t *) { printer::setLight(!printer::state().light); }

// Speed popup: opened from the home button, closed by choosing a level or "Close"
static lv_obj_t *speedPopup = nullptr;

static void closeSpeed() {
    if (speedPopup) lv_obj_delete_async(speedPopup);     // async: we are inside one of its events
    speedPopup = nullptr;
}

static void onSpeed(lv_event_t *e) {
    if (printer::state().ready) {
        pendSpeed.value = (intptr_t)lv_event_get_user_data(e);
        pendSpeed.at = millis();
        printer::setSpeedLevel(pendSpeed.value);
    }
    closeSpeed();
}

static void openSpeed(lv_event_t *) {
    if (speedPopup) return;
    speedPopup = lv_obj_create(lv_layer_top());
    lv_obj_set_size(speedPopup, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(speedPopup, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(speedPopup, LV_OPA_70, 0);
    lv_obj_set_style_border_width(speedPopup, 0, 0);
    lv_obj_set_style_radius(speedPopup, 0, 0);
    lv_obj_set_style_pad_all(speedPopup, 0, 0);
    lv_obj_remove_flag(speedPopup, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *card = mkCard(speedPopup, 284, 200);
    lv_obj_center(card);
    lv_obj_t *title = mkLabel(card, "Print speed", &lv_font_montserrat_14, C_TEXT);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    int level = pendSpeed.active() ? pendSpeed.value : printer::state().speedLevel;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = mkBtn(card, 128, 50, SPEEDS[i], onSpeed, (void *)(intptr_t)(i + 1), level == i + 1 ? C_ACCENT : C_CARD2);
        lv_obj_set_pos(b, 10 + (i % 2) * 136, 34 + (i / 2) * 56);
    }
    lv_obj_t *close = mkBtn(card, 264, 40, "Close", [](lv_event_t *) { closeSpeed(); });
    lv_obj_set_pos(close, 10, 150);
}

static void buildHome(lv_obj_t *tab) {
    page(tab);
    arc = lv_arc_create(tab);
    lv_obj_set_size(arc, 116, 116);
    lv_obj_set_pos(arc, 0, 0);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 100);
    lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, C_CARD2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, C_ACCENT, LV_PART_INDICATOR);

    lblPct = mkLabel(tab, "--", &lv_font_montserrat_28, C_TEXT);
    lblState = mkLabel(tab, "", &lv_font_montserrat_12, C_MUTED);

    lblJob = mkLabel(tab, "", &lv_font_montserrat_14, C_TEXT);
    lv_obj_set_width(lblJob, 132);
    lv_label_set_long_mode(lblJob, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lblJob, 122, 4);
    lblTime = mkLabel(tab, "", &lv_font_montserrat_20, C_ACCENT);
    lv_obj_set_pos(lblTime, 122, 28);
    lblLayer = mkLabel(tab, "", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_pos(lblLayer, 122, 56);

    btnPause = lockable(mkBtn(tab, 42, 38, LV_SYMBOL_PAUSE, onPauseResume));
    lv_obj_set_pos(btnPause, 122, 76);
    lv_obj_t *stop = lockable(mkBtn(tab, 42, 38, LV_SYMBOL_STOP, onStop, nullptr, C_DANGER));
    lv_obj_set_pos(stop, 168, 76);
    btnLight = lockable(mkBtn(tab, 42, 38, "", onLight));
    lv_obj_set_pos(btnLight, 214, 76);
    bulb = lv_image_create(btnLight);
    lv_image_set_src(bulb, &icon_bulb);
    lv_obj_set_style_image_recolor_opa(bulb, LV_OPA_COVER, 0);
    lv_obj_set_style_image_recolor(bulb, C_TEXT, 0);
    lv_obj_center(bulb);

    const char *names[3] = {"NOZZLE", "BED", "CHAMBER"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = mkCard(tab, 80, 70);
        lv_obj_set_pos(c, i * 86, 122);
        lv_obj_t *n = mkLabel(c, names[i], &lv_font_montserrat_12, C_MUTED);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 10, 8);
        homeTemp[i] = mkLabel(c, "--", &lv_font_montserrat_20, C_TEXT);
        lv_obj_align(homeTemp[i], LV_ALIGN_LEFT_MID, 10, 6);
        homeTgt[i] = mkLabel(c, "", &lv_font_montserrat_12, C_ACCENT);
        lv_obj_align(homeTgt[i], LV_ALIGN_BOTTOM_LEFT, 10, -7);
    }
    btnSpeed = lockable(mkBtn(tab, 252, 32, "Speed", openSpeed));
    lv_obj_set_pos(btnSpeed, 0, 196);
}

// ---------- tab 2: heat ----------
static void onTempStep(lv_event_t *e) {
    intptr_t code = (intptr_t)lv_event_get_user_data(e);   // row*1000 + delta (+500 offset), row 0 nozzle / 1 bed
    int row = code / 1000;
    int delta = (int)(code % 1000) - 500;
    PrinterState s = printer::state();
    Pending &p = row == 0 ? pendNozzle : pendBed;
    int cur = p.active() ? p.value : (int)(row == 0 ? s.nozzleTarget : s.bedTarget);
    int max = row == 0 ? 300 : 120;
    int next = constrain(cur + delta, 0, max);
    if (cur == 0 && delta > 0) next = row == 0 ? 200 : 60;   // first press from off: jump to a typical PLA target
    if (delta == -500) next = 0;                            // "Off" button
    p.value = next;
    p.at = millis();
    if (row == 0) printer::setNozzleTarget(next); else printer::setBedTarget(next);
}

static void buildHeat(lv_obj_t *tab) {
    page(tab);
    const char *names[3] = {"NOZZLE", "BED", "CHAMBER"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = mkCard(tab, 252, 68);
        lv_obj_set_pos(c, 0, i * 74);
        lv_obj_t *n = mkLabel(c, names[i], &lv_font_montserrat_12, C_MUTED);
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 12, 8);
        heatCur[i] = mkLabel(c, "--", &lv_font_montserrat_28, C_TEXT);
        lv_obj_align(heatCur[i], LV_ALIGN_BOTTOM_LEFT, 12, -8);
        if (i == 2) {
            lv_obj_t *ro = mkLabel(c, "read only", &lv_font_montserrat_12, C_MUTED);
            lv_obj_align(ro, LV_ALIGN_RIGHT_MID, -12, 0);
            continue;
        }
        lv_obj_t *row = lv_obj_create(c);                 // - target + off
        lv_obj_set_size(row, 156, 44);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_set_style_pad_column(row, 3, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_align(row, LV_ALIGN_RIGHT_MID, -4, 0);
        lockable(mkBtn(row, 34, 40, LV_SYMBOL_MINUS, onTempStep, (void *)(intptr_t)(i * 1000 + 500 - 5)));
        heatTgt[i] = mkLabel(row, "--", &lv_font_montserrat_20, C_ACCENT);
        lv_obj_set_width(heatTgt[i], 44);
        lv_obj_set_style_text_align(heatTgt[i], LV_TEXT_ALIGN_CENTER, 0);
        lockable(mkBtn(row, 34, 40, LV_SYMBOL_PLUS, onTempStep, (void *)(intptr_t)(i * 1000 + 500 + 5)));
        lockable(mkBtn(row, 38, 40, "Off", onTempStep, (void *)(intptr_t)(i * 1000 + 0)));
    }
}

// ---------- tab 3: fans ----------
static void onFanStep(lv_event_t *e) {
    intptr_t code = (intptr_t)lv_event_get_user_data(e);   // idx*1000 + 500 + delta; delta -500 = toggle on/off
    int idx = code / 1000;                                  // 0..2
    int delta = (int)(code % 1000) - 500;
    PrinterState st = printer::state();
    int v[3] = {st.fanPart, st.fanAux, st.fanChamber};
    int cur = pendFan[idx].active() ? pendFan[idx].value : v[idx];
    int next;
    if (delta == -500) next = cur > 0 ? 0 : 100;
    else next = constrain(((cur + 5) / 10) * 10 + delta, 0, 100);
    pendFan[idx].value = next;
    pendFan[idx].at = millis();
    printer::setFan(idx + 1, next);
}

static void buildFans(lv_obj_t *tab) {
    page(tab);
    const char *names[3] = {"Part", "Aux", "Chamber"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = mkCard(tab, 82, 222);
        lv_obj_set_pos(c, i * 85, 0);
        lv_obj_t *n = mkLabel(c, names[i], &lv_font_montserrat_12, C_MUTED);
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 10);

        fanArc[i] = lv_arc_create(c);
        lv_obj_set_size(fanArc[i], 68, 68);
        lv_obj_align(fanArc[i], LV_ALIGN_TOP_MID, 0, 36);
        lv_arc_set_rotation(fanArc[i], 135);
        lv_arc_set_bg_angles(fanArc[i], 0, 270);
        lv_arc_set_range(fanArc[i], 0, 100);
        lv_obj_remove_style(fanArc[i], nullptr, LV_PART_KNOB);
        lv_obj_remove_flag(fanArc[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(fanArc[i], 7, LV_PART_MAIN);
        lv_obj_set_style_arc_width(fanArc[i], 7, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(fanArc[i], C_CARD2, LV_PART_MAIN);
        lv_obj_set_style_arc_color(fanArc[i], C_ACCENT, LV_PART_INDICATOR);
        fanVal[i] = mkLabel(c, "0%", &lv_font_montserrat_14, C_TEXT);
        lv_obj_align_to(fanVal[i], fanArc[i], LV_ALIGN_CENTER, 0, 0);

        lv_obj_t *m = mkBtn(c, 34, 44, LV_SYMBOL_MINUS, onFanStep, (void *)(intptr_t)(i * 1000 + 500 - 10));
        lv_obj_align(m, LV_ALIGN_TOP_LEFT, 5, 118);
        lockable(m);
        lv_obj_t *p = mkBtn(c, 34, 44, LV_SYMBOL_PLUS, onFanStep, (void *)(intptr_t)(i * 1000 + 500 + 10));
        lv_obj_align(p, LV_ALIGN_TOP_RIGHT, -5, 118);
        lockable(p);
        fanOnOff[i] = mkBtn(c, 72, 40, "OFF", onFanStep, (void *)(intptr_t)(i * 1000 + 0));
        lv_obj_align(fanOnOff[i], LV_ALIGN_TOP_MID, 0, 172);
        lockable(fanOnOff[i]);
    }
}

// ---------- tab 4: move ----------
static void onMove(lv_event_t *e) {
    intptr_t code = (intptr_t)lv_event_get_user_data(e);
    switch (code) {
        case 0: printer::home(); break;
        case 1: printer::move('Y', moveStep); break;     // toward the back
        case 2: printer::move('Y', -moveStep); break;
        case 3: printer::move('X', -moveStep); break;
        case 4: printer::move('X', moveStep); break;
        case 5: printer::move('Z', -moveStep); break;    // Z- = bed up
        case 6: printer::move('Z', moveStep); break;     // Z+ = bed down
    }
}

static void onStep(lv_event_t *e) {
    moveStep = (float)(intptr_t)lv_event_get_user_data(e);
    lv_obj_set_style_bg_color(stepBtn[0], moveStep == 1 ? C_ACCENT : C_CARD2, 0);
    lv_obj_set_style_bg_color(stepBtn[1], moveStep == 10 ? C_ACCENT : C_CARD2, 0);
}

static void buildMove(lv_obj_t *tab) {
    page(tab);
    lv_obj_t *wheel = lv_obj_create(tab);                  // circular pad, like the Panda Touch jog wheel
    lv_obj_set_size(wheel, 160, 160);
    lv_obj_set_pos(wheel, 0, 0);
    lv_obj_set_style_radius(wheel, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(wheel, C_CARD, 0);
    lv_obj_set_style_border_width(wheel, 2, 0);
    lv_obj_set_style_border_color(wheel, C_CARD2, 0);
    lv_obj_set_style_pad_all(wheel, 0, 0);
    lv_obj_remove_flag(wheel, LV_OBJ_FLAG_SCROLLABLE);
    const int B = 46, C = 160;
    struct Bt { int x, y; const char *txt; int code; };
    const Bt bs[] = {{(C - B) / 2, 6, "Y+", 1}, {6, (C - B) / 2, "X-", 3}, {(C - B) / 2, (C - B) / 2, LV_SYMBOL_HOME, 0},
                     {C - B - 6, (C - B) / 2, "X+", 4}, {(C - B) / 2, C - B - 6, "Y-", 2}};
    for (int i = 0; i < 5; i++) {
        moveBtns[i] = mkBtn(wheel, B, B, bs[i].txt, onMove, (void *)(intptr_t)bs[i].code, i == 2 ? C_ACCENT : C_CARD2);
        lv_obj_set_style_radius(moveBtns[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_pos(moveBtns[i], bs[i].x - 2, bs[i].y - 2);
    }
    lv_obj_t *zl = mkLabel(tab, "Z / bed", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_pos(zl, 172, 0);
    moveBtns[5] = mkBtn(tab, 38, 52, LV_SYMBOL_UP, onMove, (void *)(intptr_t)5);
    lv_obj_set_pos(moveBtns[5], 172, 18);
    moveBtns[6] = mkBtn(tab, 38, 52, LV_SYMBOL_DOWN, onMove, (void *)(intptr_t)6);
    lv_obj_set_pos(moveBtns[6], 214, 18);
    lv_obj_t *sl = mkLabel(tab, "Step (mm)", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_pos(sl, 172, 80);
    stepBtn[0] = mkBtn(tab, 38, 40, "1", onStep, (void *)(intptr_t)1);
    lv_obj_set_pos(stepBtn[0], 172, 98);
    stepBtn[1] = mkBtn(tab, 38, 40, "10", onStep, (void *)(intptr_t)10, C_ACCENT);
    lv_obj_set_pos(stepBtn[1], 214, 98);
    lv_obj_t *hint = mkLabel(tab, "Locked while\nprinting", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_pos(hint, 172, 146);
}

// ---------- tab 5: filament (AMS units, then the external spool) ----------
static const int TAB_AMS = 4;
static AmsState amsData;                     // static: too big for the stack
static int amsShown = 0;                     // page: 0..count-1 AMS units, count = external spool
static int amsSel = -1;                      // selected slot on this page
static lv_obj_t *amsTitle, *amsSub, *amsPrev, *amsNext, *btnLoad, *btnUnload;
static lv_obj_t *amsRow[AMS_TRAYS], *amsSwatch[AMS_TRAYS], *amsName[AMS_TRAYS], *amsInfo[AMS_TRAYS];
static struct { int amsId, slot, temp; } loadAsked;

static void ask(const char *text, const char *yesText, lv_event_cb_t onYes);
static void setEnabled(lv_obj_t *o, bool on);
static void refreshAms();

static bool onExternalPage() { return amsShown >= amsData.count; }

// Filament changes only with a known, idle printer
static bool canChangeFilament(const PrinterState &s) {
    bool printing = s.job == JobState::Running || s.job == JobState::Pause || s.job == JobState::Prepare;
    return s.ready && !printing && (s.amsStatus >> 8) != 1;
}

static int middleTemp(const AmsTray &t) { return t.tempMin > 0 && t.tempMax > 0 ? (t.tempMin + t.tempMax) / 2 : 0; }

static bool canLoadSelected(const PrinterState &s) {
    if (!canChangeFilament(s)) return false;
    if (onExternalPage())            // fed by hand: the toolhead must be empty
        return amsData.trayNow == 255 && !s.filamentInHead && amsData.external.loaded && middleTemp(amsData.external);
    if (amsData.trayNow == 254 || amsSel < 0) return false;       // unload the external spool first
    const AmsUnit &u = amsData.unit[amsShown];
    return u.id < 4 && u.tray[amsSel].loaded && middleTemp(u.tray[amsSel]) && !amsData.isActive(u, amsSel);
}

static int loadedTemp() {                    // temperature of the filament now in the toolhead
    int t = 0;
    if (amsData.trayNow == 254) t = middleTemp(amsData.external);
    for (int i = 0; i < amsData.count; i++)
        for (int k = 0; k < AMS_TRAYS; k++)
            if (amsData.isActive(amsData.unit[i], k)) t = middleTemp(amsData.unit[i].tray[k]);
    return t ? t : 210;
}

// ---------- filament change progress (full screen, like Bambu Studio) ----------
enum class Change : uint8_t { Load, Unload, Swap };

static struct {
    lv_obj_t *box = nullptr, *title, *mark[STEP_COUNT], *text[STEP_COUNT];
    Change kind;
    int step;                    // current AmsStep
    bool started;                // the printer has reported the change
    uint32_t openedAt, doneAt, hiddenAt = 0;
    lv_obj_t *msg, *act, *retry; // shown instead of the steps while the printer waits for the user
    const AmsPrompt *prompt;
    uint32_t code, answeredAt;
} prog;

static bool stepUsed(Change kind, int step) {
    if (kind == Change::Unload) return step <= STEP_PULL;
    if (kind == Change::Load) return step == STEP_HEAT || step >= STEP_PUSH;
    return true;                                          // swap: unload, then load
}

static void drawProgress(bool finished) {
    static const char *NAMES[STEP_COUNT] = {"Heat the nozzle", "Cut filament", "Pull back filament",
                                            "Push new filament", "Purge old filament"};
    lv_label_set_text(prog.title, finished ? "Done" : prog.kind == Change::Unload ? "Unloading" :
                                  prog.kind == Change::Load ? "Loading" : "Changing filament");
    const AmsPrompt *ask = finished ? nullptr : prog.prompt;
    if (ask) {
        lv_label_set_text(prog.title, "Action needed");
        lv_label_set_text(prog.msg, ask->text);
        lv_obj_remove_flag(prog.msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(prog.msg, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_text_color(prog.title, ask ? C_WARN : C_ACCENT, 0);
    bool waiting = prog.answeredAt && millis() - prog.answeredAt < 8000;      // no double sends
    if (ask && ask->button) {
        setBtnText(prog.act, ask->button);
        lv_obj_remove_flag(prog.act, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(prog.act, ask->retry ? 20 : 90);
        setEnabled(prog.act, !waiting);
    } else {
        lv_obj_add_flag(prog.act, LV_OBJ_FLAG_HIDDEN);
    }
    if (ask && ask->retry) {
        lv_obj_remove_flag(prog.retry, LV_OBJ_FLAG_HIDDEN);
        setEnabled(prog.retry, !waiting);
    } else {
        lv_obj_add_flag(prog.retry, LV_OBJ_FLAG_HIDDEN);
    }
    int row = 0;
    for (int i = 0; i < STEP_COUNT; i++) {
        if (ask || !stepUsed(prog.kind, i)) {
            lv_obj_add_flag(prog.mark[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(prog.text[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(prog.mark[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(prog.text[i], LV_OBJ_FLAG_HIDDEN);
        int y = 48 + row++ * 28;
        lv_obj_set_pos(prog.mark[i], 40, y);
        lv_obj_set_pos(prog.text[i], 72, y);
        bool done = finished || i < prog.step, now = !finished && i == prog.step;
        if (done) lv_label_set_text(prog.mark[i], LV_SYMBOL_OK);
        else lv_label_set_text_fmt(prog.mark[i], "%d", row);
        lv_obj_set_style_text_color(prog.mark[i], done || now ? C_ACCENT : C_MUTED, 0);
        PrinterState s = printer::state();
        if (i == STEP_HEAT && now && s.nozzleTarget > 0)         // live temperature while heating
            lv_label_set_text_fmt(prog.text[i], "%s   %d / %d\xC2\xB0", NAMES[i], (int)roundf(s.nozzle), (int)roundf(s.nozzleTarget));
        else
            lv_label_set_text(prog.text[i], NAMES[i]);
        lv_obj_set_style_text_color(prog.text[i], now ? C_TEXT : C_MUTED, 0);
    }
}

static void closeProgress() {
    if (prog.box) lv_obj_delete_async(prog.box);
    prog.box = nullptr;
}

static void openProgress(Change kind) {
    closeProgress();
    prog.kind = kind;
    prog.step = STEP_HEAT;
    prog.started = false;
    prog.openedAt = millis();
    prog.doneAt = 0;
    prog.hiddenAt = 0;
    prog.prompt = nullptr;
    prog.code = 0;
    prog.answeredAt = 0;
    prog.box = lv_obj_create(lv_layer_top());
    lv_obj_set_size(prog.box, 320, 240);
    lv_obj_set_style_bg_color(prog.box, C_BG, 0);
    lv_obj_set_style_border_width(prog.box, 0, 0);
    lv_obj_set_style_radius(prog.box, 0, 0);
    lv_obj_set_style_pad_all(prog.box, 0, 0);
    lv_obj_remove_flag(prog.box, LV_OBJ_FLAG_SCROLLABLE);
    prog.title = mkLabel(prog.box, "", &lv_font_montserrat_20, C_ACCENT);
    lv_obj_set_pos(prog.title, 40, 14);
    for (int i = 0; i < STEP_COUNT; i++) {
        prog.mark[i] = mkLabel(prog.box, "", &lv_font_montserrat_14, C_MUTED);
        prog.text[i] = mkLabel(prog.box, "", &lv_font_montserrat_14, C_MUTED);
    }
    lv_obj_t *hide = mkBtn(prog.box, 120, 36, "Hide", [](lv_event_t *) {
        prog.hiddenAt = millis();
        closeProgress();
    });
    lv_obj_set_pos(hide, 100, 196);
    prog.msg = mkLabel(prog.box, "", &lv_font_montserrat_14, C_TEXT);
    lv_obj_set_pos(prog.msg, 20, 56);
    prog.act = mkBtn(prog.box, 140, 44, "", [](lv_event_t *) {
        if (!prog.prompt || !prog.prompt->action) return;
        printer::amsControl(prog.prompt->action);
        prog.answeredAt = millis();
        drawProgress(false);
    }, nullptr, C_ACCENT);
    lv_obj_set_pos(prog.act, 20, 136);
    prog.retry = mkBtn(prog.box, 120, 44, "Retry", [](lv_event_t *) {
        printer::amsControl("resume");
        prog.answeredAt = millis();
        drawProgress(false);
    });
    lv_obj_set_pos(prog.retry, 180, 136);
    drawProgress(false);
}

static void updateProgress(const PrinterState &s) {
    bool printing = s.job == JobState::Running || s.job == JobState::Pause || s.job == JobState::Prepare;
    const AmsPrompt *prompt = printing ? nullptr : amsPrompt(s.printError);
    // a pause counts as part of the change, so the view stays open while it lasts
    bool changing = !printing && ((s.amsStatus >> 8) == 1 || (prompt && prog.box));
    static uint32_t seenCode = 0;
    uint32_t code = prompt ? s.printError : 0;
    if (code && code != seenCode) prog.hiddenAt = 0;            // a new request shows up even after "Hide"
    seenCode = code;
    if (!prog.box) {
        if (prog.hiddenAt && !changing && millis() - prog.hiddenAt > 20000) prog.hiddenAt = 0;
        if (changing && !prog.hiddenAt)                          // started from Studio or the printer
            openProgress(amsData.trayTar == 255 ? Change::Unload : s.filamentInHead ? Change::Swap : Change::Load);
        else return;
    }
    if (code != prog.code) {
        prog.code = code;
        prog.answeredAt = 0;
    }
    prog.prompt = prompt;
    if (changing) {
        prog.started = true;
        prog.doneAt = 0;
        int step = amsStep(s.amsStatus);
        if (step > prog.step) prog.step = step;
        if (prog.kind == Change::Load && (step == STEP_CUT || step == STEP_PULL)) prog.kind = Change::Swap;
        drawProgress(false);
    } else if (prog.started) {
        if (!prog.doneAt) {
            prog.doneAt = millis();
            drawProgress(true);
        } else if (millis() - prog.doneAt > 2000) {
            closeProgress();
            prog.hiddenAt = 0;
        }
    } else if (millis() - prog.openedAt > 20000) {
        closeProgress();
        notice("The printer did not start\nthe filament change.");
    } else {
        drawProgress(false);                                     // not started yet: keep the temperature fresh
    }
}

static void closeBox(lv_event_t *e) { lv_msgbox_close((lv_obj_t *)lv_event_get_user_data(e)); }

static void onLoadOk(lv_event_t *e) {
    closeBox(e);
    PrinterState s = printer::state();
    if (!canChangeFilament(s)) return;
    printer::loadFilament(loadAsked.amsId, loadAsked.slot, loadAsked.temp);
    openProgress(s.filamentInHead ? Change::Swap : Change::Load);
}
static void onUnloadOk(lv_event_t *e) {
    closeBox(e);
    if (!canChangeFilament(printer::state())) return;
    printer::unloadFilament(loadedTemp());
    openProgress(Change::Unload);
}

static void onLoadExternalOk(lv_event_t *e) {
    closeBox(e);
    PrinterState s = printer::state();
    if (!canChangeFilament(s) || amsData.trayNow != 255 || s.filamentInHead) return;
    printer::loadExternal(middleTemp(amsData.external));
    openProgress(Change::Load);
}

static void onLoad(lv_event_t *) {
    if (!canLoadSelected(printer::state())) return;
    if (onExternalPage()) {
        ask("Load the external spool?\nConnect it to the toolhead\nfirst. Nozzle heats up.", "Load", onLoadExternalOk);
        return;
    }
    const AmsUnit &u = amsData.unit[amsShown];
    loadAsked = {u.id, amsSel, middleTemp(u.tray[amsSel])};
    char text[96];
    snprintf(text, sizeof text, "Load slot %d (%s)?\nNozzle heats up.", amsSel + 1, u.tray[amsSel].name);
    ask(text, "Load", onLoadOk);
}
static void onUnload(lv_event_t *) {
    if (canChangeFilament(printer::state())) ask("Unload the filament?\nNozzle heats up.", "Unload", onUnloadOk);
}

static void onAmsPage(lv_event_t *e) {
    int pages = amsData.count + 1;
    amsShown = (amsShown + (int)(intptr_t)lv_event_get_user_data(e) + pages) % pages;
    amsSel = -1;
    refreshAms();
}

static void onAmsRow(lv_event_t *e) {
    amsSel = (int)(intptr_t)lv_event_get_user_data(e);
    refreshAms();
}

static void buildAms(lv_obj_t *tab) {
    page(tab);
    amsPrev = mkBtn(tab, 40, 30, LV_SYMBOL_LEFT, onAmsPage, (void *)(intptr_t)-1);
    lv_obj_set_pos(amsPrev, 0, 0);
    amsNext = mkBtn(tab, 40, 30, LV_SYMBOL_RIGHT, onAmsPage, (void *)(intptr_t)1);
    lv_obj_set_pos(amsNext, 212, 0);
    amsTitle = mkLabel(tab, "", &lv_font_montserrat_14, C_TEXT);
    lv_obj_set_width(amsTitle, 160);
    lv_obj_set_style_text_align(amsTitle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(amsTitle, 46, 0);
    amsSub = mkLabel(tab, "", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_width(amsSub, 160);
    lv_obj_set_style_text_align(amsSub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(amsSub, 46, 17);

    for (int i = 0; i < AMS_TRAYS; i++) {
        amsRow[i] = mkCard(tab, 252, 35);
        lv_obj_set_pos(amsRow[i], 0, 34 + i * 38);
        lv_obj_set_style_radius(amsRow[i], 8, 0);
        lv_obj_set_style_border_color(amsRow[i], C_ACCENT, 0);
        lv_obj_add_event_cb(amsRow[i], onAmsRow, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        amsSwatch[i] = lv_obj_create(amsRow[i]);
        lv_obj_set_size(amsSwatch[i], 22, 22);
        lv_obj_align(amsSwatch[i], LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_set_style_radius(amsSwatch[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(amsSwatch[i], 2, 0);
        lv_obj_set_style_border_color(amsSwatch[i], C_MUTED, 0);
        lv_obj_remove_flag(amsSwatch[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(amsSwatch[i], LV_OBJ_FLAG_CLICKABLE);     // taps go to the row

        amsName[i] = mkLabel(amsRow[i], "", &lv_font_montserrat_14, C_TEXT);
        lv_obj_set_size(amsName[i], 140, 18);
        lv_label_set_long_mode(amsName[i], LV_LABEL_LONG_DOT);
        lv_obj_align(amsName[i], LV_ALIGN_LEFT_MID, 40, 0);

        amsInfo[i] = mkLabel(amsRow[i], "", &lv_font_montserrat_12, C_MUTED);
        lv_obj_align(amsInfo[i], LV_ALIGN_RIGHT_MID, -10, 0);
    }

    btnLoad = mkBtn(tab, 122, 36, "Load", onLoad);
    lv_obj_set_pos(btnLoad, 0, 188);
    btnUnload = mkBtn(tab, 122, 36, "Unload", onUnload);
    lv_obj_set_pos(btnUnload, 130, 188);
}

static void showSlot(int i, const AmsTray &t, const char *label, bool inUse) {
    lv_obj_remove_flag(amsRow[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(amsRow[i], i == amsSel ? C_CARD2 : C_CARD, 0);
    lv_obj_set_style_bg_color(amsSwatch[i], lv_color_hex(t.color), 0);
    lv_obj_set_style_bg_opa(amsSwatch[i], t.loaded && t.hasColor ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_label_set_text_fmt(amsName[i], "%s  %s", label, !t.loaded ? "Empty" : t.name[0] ? t.name : "Unknown");
    lv_obj_set_style_text_color(amsName[i], t.loaded ? C_TEXT : C_MUTED, 0);
    lv_obj_set_style_border_width(amsRow[i], inUse ? 2 : 0, 0);
    if (inUse) lv_label_set_text(amsInfo[i], "IN USE");
    else if (t.loaded && t.remain >= 0) lv_label_set_text_fmt(amsInfo[i], "%d%%", t.remain);
    else lv_label_set_text(amsInfo[i], "");
    lv_obj_set_style_text_color(amsInfo[i], inUse ? C_ACCENT : C_MUTED, 0);
}

static void refreshAms() {
    PrinterState s = printer::state();
    if (amsShown > amsData.count) amsShown = 0;
    bool changing = (s.amsStatus >> 8) == 1;
    const char *busy = !changing ? nullptr : s.stage == 22 ? "Unloading..." : s.stage == 24 ? "Loading..." : "Changing filament...";

    setEnabled(amsPrev, amsData.count > 0);
    setEnabled(amsNext, amsData.count > 0);

    if (onExternalPage()) {
        lv_label_set_text(amsTitle, "External spool");
        lv_label_set_text(amsSub, busy ? busy : "");
        showSlot(0, amsData.external, "Ext", amsData.trayNow == 254);
        for (int i = 1; i < AMS_TRAYS; i++) lv_obj_add_flag(amsRow[i], LV_OBJ_FLAG_HIDDEN);
    } else {
        const AmsUnit &u = amsData.unit[amsShown];
        const char *kind = u.id >= 128 ? "AMS HT" : "AMS";
        lv_label_set_text_fmt(amsTitle, "%s %d", kind, (u.id >= 128 ? u.id - 128 : u.id) + 1);
        if (busy) lv_label_set_text(amsSub, busy);
        else if (u.humidityPct >= 0) lv_label_set_text_fmt(amsSub, "Humidity %d%%", u.humidityPct);
        else if (u.humidity >= 0) lv_label_set_text_fmt(amsSub, "Humidity level %d", u.humidity);
        else lv_label_set_text(amsSub, "");
        for (int i = 0; i < AMS_TRAYS; i++) {
            if (i >= u.trayCount) { lv_obj_add_flag(amsRow[i], LV_OBJ_FLAG_HIDDEN); continue; }   // AMS HT has one slot
            char label[4];
            snprintf(label, sizeof label, "%d", i + 1);
            showSlot(i, u.tray[i], label, amsData.isActive(u, i));
        }
    }
    lv_obj_set_style_text_color(amsSub, busy ? C_WARN : C_MUTED, 0);

    setEnabled(btnLoad, canLoadSelected(s));
    setEnabled(btnUnload, canChangeFilament(s) && amsData.trayNow != 255);
}

// ---------- tab 6: settings ----------
static void onBright(lv_event_t *e) {
    lv_obj_t *s = (lv_obj_t *)lv_event_get_target(e);
    int v = lv_slider_get_value(s);
    display::setBrightness(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) cfg::saveBrightness(v);
}
static void onRotate(lv_event_t *) { display::rotate(); }
static void onRecal(lv_event_t *) { cfg::clearTouchCal(); display::recalibrate(); }
static void onResetOk(lv_event_t *) { cfg::clearAll(); ESP.restart(); }
static void onResetNo(lv_event_t *e) { lv_msgbox_close((lv_obj_t *)lv_event_get_user_data(e)); }
static void onReset(lv_event_t *) {
    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_obj_set_style_clip_corner(mb, false, 0);   // rounded clipping needs a layer buffer: not enough RAM
    lv_obj_set_style_bg_color(mb, C_CARD, 0);
    lv_obj_set_style_text_color(mb, C_TEXT, 0);
    lv_msgbox_add_text(mb, "Erase Wi-Fi and printer\nsettings and restart?");
    lv_obj_t *no = lv_msgbox_add_footer_button(mb, "Cancel");
    lv_obj_t *yes = lv_msgbox_add_footer_button(mb, "Erase");
    lv_obj_set_style_bg_color(yes, C_DANGER, 0);
    lv_obj_add_event_cb(no, onResetNo, LV_EVENT_CLICKED, mb);
    lv_obj_add_event_cb(yes, onResetOk, LV_EVENT_CLICKED, nullptr);
}

static void onModeOk(lv_event_t *) { cfg::saveMode(!conf.cloud); ESP.restart(); }
static void onSignInOk(lv_event_t *) { cfg::saveCloudAuth("", "", 0); ESP.restart(); }

static void ask(const char *text, const char *yesText, lv_event_cb_t onYes) {
    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_obj_set_style_clip_corner(mb, false, 0);   // rounded clipping needs a layer buffer: not enough RAM
    lv_obj_set_style_bg_color(mb, C_CARD, 0);
    lv_obj_set_style_text_color(mb, C_TEXT, 0);
    lv_msgbox_add_text(mb, text);
    lv_obj_t *no = lv_msgbox_add_footer_button(mb, "Cancel");
    lv_obj_t *yes = lv_msgbox_add_footer_button(mb, yesText);
    lv_obj_add_event_cb(no, onResetNo, LV_EVENT_CLICKED, mb);
    lv_obj_add_event_cb(yes, onYes, LV_EVENT_CLICKED, mb);
}

static void onMode(lv_event_t *) {
    ask(conf.cloud ? "Switch to LAN mode\nand restart?" : "Switch to Cloud mode\nand restart?", "Switch", onModeOk);
}
static void onSignIn(lv_event_t *) { ask("Sign in to the Bambu\naccount again?", "Sign in", onSignInOk); }

static void updateInfo() {
    int days = conf.cloud ? cloud::daysLeft(conf) : -1;
    if (!conf.cloud) lv_label_set_text_fmt(lblConn, "LAN  %s\nWi-Fi  %s", conf.printerIp.c_str(), conf.ssid.c_str());
    else if (days < 0) lv_label_set_text_fmt(lblConn, "Cloud\nWi-Fi  %s", conf.ssid.c_str());
    else lv_label_set_text_fmt(lblConn, "Cloud  (sign in valid %d days)\nWi-Fi  %s", days, conf.ssid.c_str());
}

static void buildSettings(lv_obj_t *tab) {
    page(tab);
    lv_obj_t *info = mkCard(tab, 252, 62);
    lblConn = mkLabel(info, "", &lv_font_montserrat_14, C_TEXT);
    lv_obj_align(lblConn, LV_ALIGN_TOP_LEFT, 12, 8);
    updateInfo();

    lv_obj_t *b = mkCard(tab, 252, 44);
    lv_obj_set_pos(b, 0, 68);
    mkLabel(b, LV_SYMBOL_IMAGE, &lv_font_montserrat_14, C_MUTED);
    lv_obj_align(lv_obj_get_child(b, 0), LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_t *s = lv_slider_create(b);
    lv_obj_set_size(s, 112, 10);
    lv_obj_align(s, LV_ALIGN_LEFT_MID, 44, 0);
    lv_slider_set_range(s, 10, 255);
    lv_slider_set_value(s, conf.brightness, LV_ANIM_OFF);
    styleSlider(s);
    lv_obj_add_event_cb(s, onBright, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_add_event_cb(s, onBright, LV_EVENT_RELEASED, nullptr);
    lv_obj_t *turn = mkBtn(b, 74, 34, "Rotate", onRotate);
    lv_obj_align(turn, LV_ALIGN_RIGHT_MID, -5, 0);

    lv_obj_t *r = mkBtn(tab, 122, 44, "Recalibrate", onRecal);
    lv_obj_set_pos(r, 0, 118);
    lv_obj_t *x = mkBtn(tab, 122, 44, "Reset", onReset, nullptr, C_DANGER);
    lv_obj_set_pos(x, 130, 118);

    lv_obj_t *m = mkBtn(tab, conf.cloud ? 122 : 252, 44, conf.cloud ? "Use LAN" : "Use Cloud", onMode);
    lv_obj_set_pos(m, 0, 168);
    if (conf.cloud) {
        lv_obj_t *again = mkBtn(tab, 122, 44, "Sign in again", onSignIn);
        lv_obj_set_pos(again, 130, 168);
    }
}

// ---------- sidebar ----------
static lv_obj_t *tabs;
static lv_obj_t *tabIcon[7];                 // image icons, nullptr where an LVGL symbol is used

// Images do not follow the button's text color, so the selected one is tinted here.
static void paintTabIcons() {
    int active = lv_tabview_get_tab_active(tabs);
    for (int i = 0; i < 7; i++)
        if (tabIcon[i]) lv_obj_set_style_image_recolor(tabIcon[i], i == active ? C_ACCENT : C_MUTED, 0);
}
static void onTabClicked(lv_event_t *) { paintTabIcons(); }

static void setTabIcon(int i, const lv_image_dsc_t *src) {
    lv_obj_t *btn = lv_obj_get_child(lv_tabview_get_tab_bar(tabs), i);
    tabIcon[i] = lv_image_create(btn);
    lv_image_set_src(tabIcon[i], src);
    lv_obj_set_style_image_recolor_opa(tabIcon[i], LV_OPA_COVER, 0);
    lv_obj_center(tabIcon[i]);
    lv_obj_add_event_cb(btn, onTabClicked, LV_EVENT_CLICKED, nullptr);   // runs after the tab has changed
}

// ---------- tab 6: files on the printer's SD card ----------
static lv_obj_t *btnBrowse, *lblFiles;

// A print chosen in files mode: sent once, only to a connected and idle printer
static PrintJob job;
static uint32_t jobWaiting = 0, jobSent = 0;      // millis() when queued / sent, 0 = none

void ui::startPrint(const PrintJob &j) {
    job = j;
    jobWaiting = millis() | 1;
}

static bool isIdle(const PrinterState &s) {
    return s.ready && s.job != JobState::Running && s.job != JobState::Pause && s.job != JobState::Prepare &&
           (s.amsStatus >> 8) != 1;
}

static void updateJob(const PrinterState &s) {
    if (jobWaiting) {
        if (s.ready) {
            jobWaiting = 0;
            if (!isIdle(s)) notice("The printer is busy:\nprint not started.");
            else {
                printer::startPrint(job);
                jobSent = millis() | 1;
            }
        } else if ((int32_t)(millis() - jobWaiting) > 60000) {
            jobWaiting = 0;
            notice("Printer not reachable:\nprint not started.");
        }
    }
    if (jobSent) {
        if (s.job == JobState::Prepare || s.job == JobState::Running) jobSent = 0;
        else if ((int32_t)(millis() - jobSent) > 30000) {
            jobSent = 0;
            notice("The printer did not\nstart the print.\nCheck its screen.");
        }
    }
}

static void onBrowse(lv_event_t *) {
    if (!isIdle(printer::state())) return;
    printer::amsState(amsData);
    files::open(amsData);                // restarts
}

static void buildFiles(lv_obj_t *tab) {
    page(tab);
    lv_obj_t *t = mkLabel(tab, "SD card files", &lv_font_montserrat_20, C_TEXT);
    lv_obj_set_pos(t, 4, 6);
    lblFiles = mkLabel(tab, "", &lv_font_montserrat_12, C_MUTED);
    lv_obj_set_pos(lblFiles, 4, 40);
    lv_obj_set_width(lblFiles, 244);
    btnBrowse = mkBtn(tab, 252, 56, "Browse files", onBrowse, nullptr, C_ACCENT);
    lv_obj_set_pos(btnBrowse, 0, 120);
}

static void refreshFiles(const PrinterState &s) {
    bool configured = conf.printerIp.length() && conf.accessCode.length();
    lv_label_set_text(lblFiles, !configured ? "Needs the printer IP and access\ncode: set up the board again." :
                      isIdle(s) ? "The board restarts to read the\ncard, and again when you leave." :
                      "Available when the printer\nis idle.");
    setEnabled(btnBrowse, configured && isIdle(s));
}

// ---------- periodic refresh ----------

static void fmtTemp(char *out, size_t n, float cur, float tgt, bool hasTarget) {
    if (hasTarget && tgt > 0) snprintf(out, n, "%d / %d" "\xC2\xB0", (int)roundf(cur), (int)roundf(tgt));
    else snprintf(out, n, "%d" "\xC2\xB0", (int)roundf(cur));
}

static void setEnabled(lv_obj_t *o, bool on) {
    if (on) lv_obj_remove_state(o, LV_STATE_DISABLED);
    else lv_obj_add_state(o, LV_STATE_DISABLED);
}

static void refresh(lv_timer_t *) {
    PrinterState s = printer::state();
    char buf[64];

    static bool warned = false;
    int days = conf.cloud ? cloud::daysLeft(conf) : -1;
    if (!warned && days >= 0 && days <= 7) {
        warned = true;
        char text[96];
        snprintf(text, sizeof text, "Cloud sign in expires in\n%d days. Use Settings,\n\"Sign in again\".", days);
        notice(text);
    }
    static int shownDays = -2;
    if (conf.cloud && days != shownDays) {
        shownDays = days;
        updateInfo();
    }

    printer::amsState(amsData);
    refreshAms();
    updateProgress(s);
    updateJob(s);
    refreshFiles(s);
    paintTabIcons();

    // home
    bool active = s.job == JobState::Running || s.job == JobState::Pause || s.job == JobState::Prepare;
    // The printer keeps reporting FAILED after a failed or cancelled print, until the next one starts:
    // show it only for a print seen running since the board started.
    static bool jobSeen = false;
    if (active) jobSeen = true;
    else if (s.job == JobState::Idle || s.job == JobState::Finish) jobSeen = false;
    bool failed = s.job == JobState::Failed && jobSeen;
    const char *stateTxt = !s.connected ? "OFFLINE" :
        s.job == JobState::Running ? "PRINTING" : s.job == JobState::Pause ? "PAUSED" :
        s.job == JobState::Prepare ? "PREPARING" : s.job == JobState::Finish ? "FINISHED" :
        failed ? "FAILED" : "IDLE";
    lv_color_t col = !s.connected ? C_DANGER : s.job == JobState::Pause ? C_WARN :
                     failed ? C_DANGER : C_ACCENT;
    lv_label_set_text(lblState, stateTxt);
    lv_obj_set_style_text_color(lblState, col, 0);
    lv_obj_set_style_arc_color(arc, col, LV_PART_INDICATOR);
    lv_arc_set_value(arc, active || s.job == JobState::Finish ? s.progress : 0);
    if (s.connected && (active || s.job == JobState::Finish)) lv_label_set_text_fmt(lblPct, "%d%%", s.progress);
    else lv_label_set_text(lblPct, "--");
    lv_obj_align_to(lblPct, arc, LV_ALIGN_CENTER, 0, -6);
    lv_obj_align_to(lblState, arc, LV_ALIGN_CENTER, 0, 18);

    lv_label_set_text(lblJob, active && s.jobName[0] ? s.jobName : (jobWaiting || jobSent ? "Starting print..." : s.connected ? "No active job" : "Connecting to printer..."));
    if (active) {
        snprintf(buf, sizeof buf, "%dh %02dm left", s.remainingMin / 60, s.remainingMin % 60);
        lv_label_set_text(lblTime, buf);
        lv_label_set_text_fmt(lblLayer, "Layer %d / %d", s.layer, s.totalLayers);
    } else {
        lv_label_set_text(lblTime, "");
        lv_label_set_text(lblLayer, "");
    }
    int speed = pendSpeed.active() ? pendSpeed.value : s.speedLevel;     // orange until confirmed
    if (s.ready && speed >= 1 && speed <= 4) snprintf(buf, sizeof buf, "Speed: %s", SPEEDS[speed - 1]);
    else snprintf(buf, sizeof buf, "Speed");
    setBtnText(btnSpeed, buf);
    lv_obj_set_style_bg_color(btnSpeed, pendSpeed.active() ? C_WARN : C_CARD2, 0);
    setBtnText(btnPause, s.job == JobState::Pause ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    lv_obj_set_style_bg_color(btnLight, s.light ? C_WARN : C_CARD2, 0);
    lv_obj_set_style_image_recolor(bulb, s.light ? lv_color_hex(0x15171A) : C_TEXT, 0);

    float cur[3] = {s.nozzle, s.bed, s.chamber}, tgt[3] = {s.nozzleTarget, s.bedTarget, 0};
    for (int i = 0; i < 3; i++) {
        lv_label_set_text_fmt(homeTemp[i], "%d\xC2\xB0", (int)roundf(cur[i]));
        if (tgt[i] > 0) lv_label_set_text_fmt(homeTgt[i], "/ %d\xC2\xB0", (int)roundf(tgt[i]));
        else lv_label_set_text(homeTgt[i], "");
    }

    // drop pending values once the printer reports them back
    if (pendNozzle.at && abs((int)s.nozzleTarget - pendNozzle.value) <= 1) pendNozzle.at = 0;
    if (pendBed.at && abs((int)s.bedTarget - pendBed.value) <= 1) pendBed.at = 0;
    {
        int fv0[3] = {s.fanPart, s.fanAux, s.fanChamber};
        for (int i = 0; i < 3; i++)
            if (pendFan[i].at && abs(fv0[i] - pendFan[i].value) <= 4) pendFan[i].at = 0;   // reports come in 15 steps
    }
    bool unconfirmed = pendNozzle.timedOut();
    unconfirmed |= pendBed.timedOut();
    for (Pending &p : pendFan) unconfirmed |= p.timedOut();
    if (pendSpeed.at && s.speedLevel == pendSpeed.value) pendSpeed.at = 0;
    unconfirmed |= pendSpeed.timedOut();
    if (unconfirmed) notice(conf.cloud ? "The printer did not\nconfirm the change."
                                       : "The printer did not\nconfirm the change.\nIt may need LAN Only mode.");

    // heat
    snprintf(buf, sizeof buf, "%d" "\xC2\xB0", (int)roundf(s.nozzle)); lv_label_set_text(heatCur[0], buf);
    snprintf(buf, sizeof buf, "%d" "\xC2\xB0", (int)roundf(s.bed));    lv_label_set_text(heatCur[1], buf);
    snprintf(buf, sizeof buf, "%d" "\xC2\xB0", (int)roundf(s.chamber)); lv_label_set_text(heatCur[2], buf);
    int tn = pendNozzle.active() ? pendNozzle.value : (int)s.nozzleTarget;
    int tb = pendBed.active() ? pendBed.value : (int)s.bedTarget;
    lv_label_set_text_fmt(heatTgt[0], "%d", tn);
    lv_label_set_text_fmt(heatTgt[1], "%d", tb);
    lv_obj_set_style_text_color(heatTgt[0], pendNozzle.active() ? C_WARN : C_ACCENT, 0);
    lv_obj_set_style_text_color(heatTgt[1], pendBed.active() ? C_WARN : C_ACCENT, 0);

    int fv[3] = {s.fanPart, s.fanAux, s.fanChamber};
    for (int i = 0; i < 3; i++) {
        int pv = pendFan[i].active() ? pendFan[i].value : fv[i];
        lv_label_set_text_fmt(fanVal[i], "%d%%", pv);
        lv_arc_set_value(fanArc[i], pv);
        lv_obj_set_style_text_color(fanVal[i], pendFan[i].active() ? C_WARN : C_TEXT, 0);
        lv_obj_align_to(fanVal[i], fanArc[i], LV_ALIGN_CENTER, 0, 0);
        setBtnText(fanOnOff[i], pv > 0 ? "ON" : "OFF");
        lv_obj_set_style_bg_color(fanOnOff[i], pv > 0 ? C_ACCENT : C_CARD2, 0);
    }
    // commands need a known printer state; moves are also locked during a print
    for (int i = 0; i < cmdCount; i++) setEnabled(cmdBtns[i], s.ready);
    for (int i = 0; i < 7; i++) setEnabled(moveBtns[i], s.ready && !active);
}

// ---------- entry point ----------

void ui::begin(const Config &c) {
    conf = c;
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *tv = lv_tabview_create(scr);
    tabs = tv;
    lv_tabview_set_tab_bar_position(tv, LV_DIR_LEFT);
    lv_tabview_set_tab_bar_size(tv, 56);
    lv_obj_set_style_bg_color(tv, C_BG, 0);
    lv_obj_remove_flag(lv_tabview_get_content(tv), LV_OBJ_FLAG_SCROLLABLE);   // no swipe: only tab buttons switch pages

    lv_obj_t *bar = lv_tabview_get_tab_bar(tv);
    lv_obj_set_style_bg_color(bar, C_CARD, 0);
    lv_obj_set_style_text_color(bar, C_MUTED, 0);
    lv_obj_set_style_text_color(bar, C_ACCENT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(bar, C_CARD, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(bar, C_ACCENT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_font(bar, &lv_font_montserrat_20, LV_PART_ITEMS);

    buildHome(lv_tabview_add_tab(tv, LV_SYMBOL_HOME));
    buildHeat(lv_tabview_add_tab(tv, ""));
    buildFans(lv_tabview_add_tab(tv, ""));
    buildMove(lv_tabview_add_tab(tv, ""));
    buildAms(lv_tabview_add_tab(tv, ""));                  // must be tab number TAB_AMS
    buildFiles(lv_tabview_add_tab(tv, ""));
    buildSettings(lv_tabview_add_tab(tv, LV_SYMBOL_SETTINGS));

    setTabIcon(1, &icon_temp);
    setTabIcon(2, &icon_fan);
    setTabIcon(3, &icon_move);
    setTabIcon(TAB_AMS, &icon_spool);
    setTabIcon(5, &icon_folder);
    for (int i : {0, 6})
        lv_obj_add_event_cb(lv_obj_get_child(lv_tabview_get_tab_bar(tv), i), onTabClicked, LV_EVENT_CLICKED, nullptr);

    lv_timer_create(refresh, 500, nullptr);
    refresh(nullptr);
}
