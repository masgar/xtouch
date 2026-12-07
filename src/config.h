#pragma once
#include <Arduino.h>

struct Config {
    String ssid;
    String wifiPass;
    String printerIp;
    String serial;
    String accessCode;
    bool cloud = false;          // false = LAN mode
    String cloudUser;            // "u_<uid>"
    String cloudToken;           // empty = sign in needed
    uint32_t tokenExpiry = 0;    // unix time, 0 = unknown
    uint8_t brightness = 200;

    bool valid() const { return ssid.length() && serial.length() && (cloud || (printerIp.length() && accessCode.length())); }
};

namespace cfg {
    Config load();
    void save(const Config &c);
    void saveBrightness(uint8_t b);
    void saveMode(bool cloud);
    bool saveCloudAuth(const String &user, const String &token, uint32_t expiry);
    void clearCloudToken();                // keeps the expiry, so the login screen can say why
    void clearAll();                       // wipes Wi-Fi/printer settings and touch calibration
    bool loadFlip();                       // screen turned by 180 degrees; kept by clearAll()
    void saveFlip(bool flip);
    bool loadTouchCal(uint16_t out[8]);
    void saveTouchCal(const uint16_t in[8]);
    void clearTouchCal();
}
