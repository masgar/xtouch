#include <Arduino.h>
#include <WiFi.h>
#include <lvgl.h>
#include "cloud.h"
#include "config.h"
#include "display.h"
#include "files.h"
#include "portal.h"
#include "printer.h"
#include "ui.h"

SET_LOOP_TASK_STACK_SIZE(12 * 1024);   // HTTPS with certificate checks runs in the loop task

static const int PIN_BOOT = 0;   // hold during power-up to erase the saved settings

static void splash(const char *text) {
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0B0F14), 0);
    lv_obj_clean(scr);
    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text(t, "XTouch");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0x00D1B2), 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -14);
    lv_obj_t *l = lv_label_create(scr);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(0x7D8896), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 20);
    lv_timer_handler();
}

void setup() {
#ifdef XT_DEBUG_SHOT
    Serial.begin(921600);
#else
    Serial.begin(115200);
#endif
    pinMode(PIN_BOOT, INPUT_PULLUP);

    if (digitalRead(PIN_BOOT) == LOW) {
        delay(1500);
        if (digitalRead(PIN_BOOT) == LOW) cfg::clearAll();
    }

    Config c = cfg::load();
    display::begin(c.brightness);

    if (!c.valid()) portal::run();     // never returns

    if (files::requested()) files::run(c);                       // never returns
    PrintJob job;
    bool havePrint = files::takeJob(job);

    splash("Connecting to Wi-Fi...");
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(c.ssid.c_str(), c.wifiPass.c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
        lv_timer_handler();
        delay(50);
    }
    if (WiFi.status() != WL_CONNECTED) {
        splash("Wi-Fi failed - opening setup");
        delay(2000);
        portal::run();
    }

    if (c.cloud) {
        splash("Connecting to Bambu cloud...");
        cloud::startClock();
        for (uint32_t t = millis(); time(nullptr) < 1700000000 && millis() - t < 5000;) delay(100);
        if (!c.cloudToken.length() || cloud::tokenExpired(c)) cloud::loginPortal(c);   // never returns
    }

    printer::begin(c);
    lv_obj_clean(lv_screen_active());
    ui::begin(c);
    if (havePrint) ui::startPrint(job);
    lv_timer_handler();      // draw the first frame before the network takes its memory
    printer::start();
    enableLoopWDT();         // a frozen interface restarts the board (5 s) instead of staying dead
}

void loop() {
    if (printer::authRejected()) {         // token expired or revoked: restart into the sign-in screen
        cfg::clearCloudToken();
        ESP.restart();
    }
    display::loop();
    delay(5);
}
