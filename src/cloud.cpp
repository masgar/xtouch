#include "cloud.h"
#include "cloud_ca.h"
#include "display.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <lvgl.h>
#include <time.h>

const char *const cloud::CA = BAMBU_CLOUD_CA;

static const char *API = "https://api.bambulab.com";
static const time_t TIME_VALID = 1700000000;        // anything earlier means NTP has not answered yet

void cloud::startClock() { configTime(0, 0, "pool.ntp.org", "time.google.com"); }

bool cloud::tokenExpired(const Config &c) {
    time_t now = time(nullptr);
    return c.tokenExpiry && now > TIME_VALID && now >= (time_t)c.tokenExpiry;
}

int cloud::daysLeft(const Config &c) {
    time_t now = time(nullptr);
    if (!c.tokenExpiry || now <= TIME_VALID) return -1;
    return now >= (time_t)c.tokenExpiry ? 0 : (int)((c.tokenExpiry - now) / 86400);
}

// ---------- API ----------

// POST when `body` is not empty, GET otherwise. Returns the HTTP status, or a negative HTTPClient error.
static int request(const char *path, const String &body, const String &token, String &reply) {
    WiFiClientSecure tls;
    tls.setCACert(cloud::CA);
    HTTPClient http;
    http.setTimeout(15000);
    if (!http.begin(tls, String(API) + path)) return -1;
    http.setUserAgent("xtouch");
    http.addHeader("Content-Type", "application/json");
    if (token.length()) http.addHeader("Authorization", "Bearer " + token);
    int status = body.length() ? http.POST(body) : http.GET();
    if (status > 0) reply = http.getString();
    http.end();
    return status;
}

static String failure(const char *what, int status) {
    String s = String(what) + " failed";
    if (status < 0) s += ": cannot reach Bambu (" + HTTPClient::errorToString(status) + ")";
    else s += " (HTTP " + String(status) + ")";
    return s;
}

static bool sendCode(const String &email, String &err) {
    JsonDocument d;
    d["email"] = email;
    d["type"] = "codeLogin";
    String body, reply;
    serializeJson(d, body);
    int status = request("/v1/user-service/user/sendemail/code", body, "", reply);
    if (status != 200) { err = failure("Sending the code", status); return false; }
    return true;
}

static bool login(const String &email, const String &code, String &err) {
    String token, reply;
    uint32_t expiresIn = 0;
    {
        JsonDocument d;
        d["account"] = email;
        d["code"] = code;
        String body;
        serializeJson(d, body);
        int status = request("/v1/user-service/user/login", body, "", reply);
        if (status != 200) { err = failure("Sign in", status) + ". Check the code."; return false; }
        JsonDocument r;
        if (deserializeJson(r, reply)) { err = "Sign in: unreadable answer"; return false; }
        token = r["accessToken"] | "";
        expiresIn = r["expiresIn"] | 0;
        if (!token.length()) {
            const char *type = r["loginType"] | "";
            err = *type ? String("This account needs a login type not supported here: ") + type : String("Sign in: no token received");
            return false;
        }
    }
    reply = "";
    int status = request("/v1/design-user-service/my/preference", "", token, reply);
    if (status != 200) { err = failure("Reading the account", status); return false; }
    JsonDocument filter, r;
    filter["uid"] = true;
    if (deserializeJson(r, reply, DeserializationOption::Filter(filter)) || r["uid"].isNull()) {
        err = "Account id not found";
        return false;
    }
    time_t now = time(nullptr);
    uint32_t expiry = (now > TIME_VALID && expiresIn) ? (uint32_t)now + expiresIn : 0;
    if (!cfg::saveCloudAuth("u_" + r["uid"].as<String>(), token, expiry)) { err = "Could not store the token"; return false; }
    return true;
}

// ---------- sign-in page ----------

static String escapeHtml(String s) {
    s.replace("&", "&amp;");
    s.replace("<", "&lt;");
    s.replace(">", "&gt;");
    s.replace("\"", "&quot;");
    return s;
}

static String htmlPage(const String &content) {
    return String(F("<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
                    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>XTouch sign in</title>"
                    "<style>body{font-family:system-ui;background:#0b0f14;color:#e6edf3;max-width:420px;margin:24px auto;padding:0 16px}"
                    "input{width:100%;padding:12px;margin:4px 0 14px;border-radius:8px;border:1px solid #2a3340;background:#151b23;color:#e6edf3;box-sizing:border-box;font-size:16px}"
                    "button{width:100%;padding:14px;border:0;border-radius:8px;background:#00d1b2;color:#04201b;font-size:17px;font-weight:600}"
                    "label,p{color:#7d8896;font-size:13px}.err{color:#ff8078;font-size:15px}</style></head><body><h2>Bambu account</h2>")) +
           content + "</body></html>";
}

static String emailForm(const String &err) {
    String s = err.length() ? "<p class=\"err\">" + escapeHtml(err) + "</p>" : "";
    s += F("<p>Bambu will e-mail you a one time code. Your password is not needed.</p>"
           "<form method=\"POST\" action=\"/code\"><label>Account e-mail</label>"
           "<input name=\"email\" type=\"email\" autocapitalize=\"off\" required><button>Send me the code</button></form>");
    return htmlPage(s);
}

static String codeForm(const String &email, const String &err) {
    String s = err.length() ? "<p class=\"err\">" + escapeHtml(err) + "</p>" : "";
    s += "<form method=\"POST\" action=\"/login\"><input type=\"hidden\" name=\"email\" value=\"" + escapeHtml(email) + "\">";
    s += F("<label>Code received by e-mail</label><input name=\"code\" inputmode=\"numeric\" autocomplete=\"one-time-code\" required>"
           "<button>Sign in</button></form><p><a style=\"color:#7d8896\" href=\"/\">Start again</a></p>");
    return htmlPage(s);
}

static void onUseLan(lv_event_t *) {
    cfg::saveMode(false);
    ESP.restart();
}

void cloud::loginPortal(const Config &c) {
    WebServer web(80);
    uint32_t doneAt = 0;

    web.on("/", [&]() { web.send(200, "text/html", emailForm("")); });
    web.on("/code", HTTP_POST, [&]() {
        String email = web.arg("email"), err;
        email.trim();
        if (sendCode(email, err)) web.send(200, "text/html", codeForm(email, ""));
        else web.send(200, "text/html", emailForm(err));
    });
    web.on("/login", HTTP_POST, [&]() {
        String email = web.arg("email"), code = web.arg("code"), err;
        email.trim();
        code.trim();
        if (login(email, code, err)) {
            web.send(200, "text/html", htmlPage("<p>Signed in. The screen is restarting.</p>"));
            doneAt = millis();
        } else {
            web.send(200, "text/html", codeForm(email, err));
        }
    });
    web.begin();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0B0F14), 0);
    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text(t, "Sign in");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0x00D1B2), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 20);
    lv_obj_t *l = lv_label_create(scr);
    lv_label_set_text_fmt(l, "%sOn a phone or computer on the\nsame Wi-Fi, open\n\nhttp://%s",
                          c.tokenExpiry ? "Your session has expired.\n" : "",   // "Sign in again" resets the expiry
                          WiFi.localIP().toString().c_str());
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xE6EDF3), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 4);
    lv_obj_t *b = lv_button_create(scr);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x33373E), 0);
    lv_obj_t *bl = lv_label_create(b);
    lv_label_set_text(bl, "Use LAN mode instead");
    lv_obj_add_event_cb(b, onUseLan, LV_EVENT_CLICKED, nullptr);

    for (;;) {
        web.handleClient();
        display::loop();
        if (doneAt && millis() - doneAt > 1500) ESP.restart();
        delay(5);
    }
}
