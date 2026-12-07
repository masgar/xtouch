#include "portal.h"
#include "config.h"
#include "display.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <lvgl.h>

static const char *AP_NAME = "XTouch-Setup";

static const char PAGE[] PROGMEM = R"(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>XTouch setup</title>
<style>body{font-family:system-ui;background:#0b0f14;color:#e6edf3;max-width:420px;margin:24px auto;padding:0 16px}
input{width:100%;padding:12px;margin:4px 0 14px;border-radius:8px;border:1px solid #2a3340;background:#151b23;color:#e6edf3;box-sizing:border-box;font-size:16px}
button{width:100%;padding:14px;border:0;border-radius:8px;background:#00d1b2;color:#04201b;font-size:17px;font-weight:600}
label{font-size:13px;color:#7d8896}h2{margin-bottom:4px}p{color:#7d8896;font-size:13px}select{width:100%;padding:12px;margin:4px 0 14px;border-radius:8px;border:1px solid #2a3340;background:#151b23;color:#e6edf3;font-size:16px}</style></head><body>
<h2>XTouch setup</h2><p>IP, serial and access code are shown on the printer screen.</p>
<form method="POST" action="/save">
<label>Wi-Fi network</label><input name="ssid" autocapitalize="off" autocorrect="off" spellcheck="false" required>
<label>Wi-Fi password</label><input name="wpass" type="password" autocapitalize="off" autocorrect="off">
<label>Connection</label><select name="mode" id="mode">
<option value="cloud">Cloud (Bambu account)</option><option value="lan">LAN (printer on this network)</option></select>
<p id="hint"></p>
<label>Printer serial number</label><input name="serial" autocapitalize="characters" autocorrect="off" spellcheck="false" required>
<label id="ipl"></label><input name="ip" inputmode="url" pattern="[0-9.]*">
<label id="codel"></label><input name="code" autocapitalize="off" autocorrect="off" spellcheck="false">
<button>Save and restart</button></form>
<script>var m=document.getElementById('mode');function u(){var lan=m.value=='lan';
['ip','code'].forEach(function(n){document.getElementsByName(n)[0].required=lan});
var o=lan?'':' (optional, to print from the SD card)';
document.getElementById('ipl').textContent='Printer IP'+o;
document.getElementById('codel').textContent='Access code'+o;
document.getElementById('hint').textContent=lan?'The printer may need LAN Only mode to accept commands.':'After restarting, the screen shows where to sign in.';}
m.onchange=u;u();</script></body></html>)";

void portal::run() {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_NAME);
    IPAddress ip = WiFi.softAPIP();

    DNSServer dns;
    dns.start(53, "*", ip);
    WebServer web(80);
    bool saved = false;

    auto root = [&]() { web.send_P(200, "text/html", PAGE); };
    web.on("/", root);
    web.onNotFound(root);  // captive portal: any URL shows the form
    web.on("/save", HTTP_POST, [&]() {
        Config c;
        c.ssid = web.arg("ssid");
        c.wifiPass = web.arg("wpass");
        c.printerIp = web.arg("ip");
        c.serial = web.arg("serial");
        c.accessCode = web.arg("code");
        c.cloud = web.arg("mode") == "cloud";
        c.serial.trim(); c.printerIp.trim(); c.accessCode.trim();
        c.serial.toUpperCase();   // the MQTT topic is case sensitive
        if (!c.valid()) { web.send(400, "text/plain", "Missing fields"); return; }
        cfg::save(c);
        web.send(200, "text/html", "<body style='font-family:system-ui;background:#0b0f14;color:#e6edf3'><h2>Saved</h2>The screen is restarting.</body>");
        saved = true;
    });
    web.begin();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0B0F14), 0);
    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text(t, "Setup");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0x00D1B2), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_t *l = lv_label_create(scr);
    lv_label_set_text_fmt(l, "1. Connect your phone to Wi-Fi\n    \"%s\"\n\n2. Open  http://%s\n    (it should open by itself)", AP_NAME, ip.toString().c_str());
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xE6EDF3), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 20);

    uint32_t savedAt = 0;
    for (;;) {
        dns.processNextRequest();
        web.handleClient();
        display::loop();
        if (saved && !savedAt) savedAt = millis();
        if (savedAt && millis() - savedAt > 1500) ESP.restart();
        delay(5);
    }
}
