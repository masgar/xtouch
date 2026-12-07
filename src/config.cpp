#include "config.h"
#include <Preferences.h>

static const char *NS = "xtouch";

Config cfg::load() {
    Preferences p;
    p.begin(NS, true);
    Config c;
    c.ssid = p.getString("ssid");
    c.wifiPass = p.getString("wpass");
    c.printerIp = p.getString("ip");
    c.serial = p.getString("serial");
    c.accessCode = p.getString("code");
    c.cloud = p.getBool("cloud", false);
    c.cloudUser = p.getString("cuser");
    c.cloudToken = p.getString("ctoken");
    c.tokenExpiry = p.getULong("cexp", 0);
    c.brightness = p.getUChar("bright", 200);
    p.end();
    return c;
}

void cfg::save(const Config &c) {
    Preferences p;
    p.begin(NS, false);
    p.putString("ssid", c.ssid);
    p.putString("wpass", c.wifiPass);
    p.putString("ip", c.printerIp);
    p.putString("serial", c.serial);
    p.putString("code", c.accessCode);
    p.putBool("cloud", c.cloud);
    p.putUChar("bright", c.brightness);
    p.end();
}

void cfg::saveBrightness(uint8_t b) {
    Preferences p;
    p.begin(NS, false);
    p.putUChar("bright", b);
    p.end();
}

void cfg::saveMode(bool cloud) {
    Preferences p;
    p.begin(NS, false);
    p.putBool("cloud", cloud);
    p.end();
}

bool cfg::saveCloudAuth(const String &user, const String &token, uint32_t expiry) {
    Preferences p;
    p.begin(NS, false);
    bool ok = p.putString("cuser", user) == user.length() && p.putString("ctoken", token) == token.length();
    p.putULong("cexp", expiry);
    p.end();
    return ok;
}

void cfg::clearCloudToken() {
    Preferences p;
    p.begin(NS, false);
    p.remove("ctoken");
    p.end();
}

void cfg::clearAll() {
    Preferences p;
    p.begin(NS, false);
    bool flip = p.getBool("flip", false);   // depends on how the board is mounted, not on the user
    p.clear();
    if (flip) p.putBool("flip", true);
    p.end();
}

bool cfg::loadFlip() {
    Preferences p;
    p.begin(NS, true);
    bool flip = p.getBool("flip", false);
    p.end();
    return flip;
}

void cfg::saveFlip(bool flip) {
    Preferences p;
    p.begin(NS, false);
    p.putBool("flip", flip);
    p.end();
}

bool cfg::loadTouchCal(uint16_t out[8]) {
    Preferences p;
    p.begin(NS, true);
    bool ok = p.getBytesLength("cal") == 16;
    if (ok) p.getBytes("cal", out, 16);
    p.end();
    return ok;
}

void cfg::saveTouchCal(const uint16_t in[8]) {
    Preferences p;
    p.begin(NS, false);
    p.putBytes("cal", in, 16);
    p.end();
}

void cfg::clearTouchCal() {
    Preferences p;
    p.begin(NS, false);
    p.remove("cal");
    p.end();
}
