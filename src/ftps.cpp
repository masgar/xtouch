#include "ftps.h"
#include <WiFiClientSecure.h>

static const uint16_t PORT = 990;
static const uint32_t TIMEOUT_MS = 10000;

// Reads one reply (possibly multi-line) and returns its code, or -1 on timeout.
static int reply(WiFiClientSecure &c, String *text = nullptr) {
    String line;
    uint32_t t0 = millis();
    while (millis() - t0 < TIMEOUT_MS) {
        if (!c.available()) {
            if (!c.connected()) break;
            delay(5);
            continue;
        }
        char ch = c.read();
        if (ch == '\r') continue;
        if (ch != '\n') {
            if (line.length() < 160) line += ch;
            continue;
        }
        if (line.length() >= 4 && isDigit(line[0]) && line[3] == ' ') {   // last line of the reply
            if (text) *text = line;
            return line.toInt();
        }
        line = "";
    }
    return -1;
}

static int command(WiFiClientSecure &c, const String &cmd, String *text = nullptr) {
    c.print(cmd + "\r\n");
    return reply(c, text);
}

bool ftps::list(const String &ip, const String &accessCode, const char *dir,
                void (*onLine)(const char *, void *), void *ctx, String &err) {
    WiFiClientSecure control, data;
    control.setInsecure();                 // self-signed certificate, as for LAN MQTT
    data.setInsecure();
    control.setHandshakeTimeout(10);
    data.setHandshakeTimeout(10);

    if (!control.connect(ip.c_str(), PORT)) { err = "Cannot reach the printer"; return false; }
    if (reply(control) != 220) { err = "No greeting"; return false; }
    if (command(control, "USER bblp") != 331 || command(control, "PASS " + accessCode) != 230) {
        err = "Access code refused";
        return false;
    }
    command(control, "PBSZ 0");
    if (command(control, "PROT P") != 200) { err = "No protected data channel"; return false; }
    command(control, "TYPE A");

    String pasv;
    if (command(control, "PASV", &pasv) != 227) { err = "Passive mode refused"; return false; }
    int n[6], from = pasv.indexOf('(');
    if (from < 0 || sscanf(pasv.c_str() + from, "(%d,%d,%d,%d,%d,%d)", &n[0], &n[1], &n[2], &n[3], &n[4], &n[5]) != 6) {
        err = "Bad passive reply";
        return false;
    }

    // The command goes first: the server starts TLS on the data channel only once it has it.
    control.print(String("LIST ") + dir + "\r\n");
    if (!data.connect(ip.c_str(), (uint16_t)(n[4] * 256 + n[5]))) { err = "Data channel failed"; return false; }
    Serial.printf("[ftps] LIST %s: free %u, lowest %u\n", dir, ESP.getFreeHeap(), ESP.getMinFreeHeap());
    int code = reply(control);
    if (code != 150 && code != 125) { err = "List refused (" + String(code) + ")"; return false; }

    String line;
    uint32_t last = millis();
    while (millis() - last < TIMEOUT_MS) {
        int avail = data.available();
        if (avail <= 0) {
            if (!data.connected()) break;
            delay(5);
            continue;
        }
        last = millis();
        uint8_t buf[256];
        int got = data.read(buf, min(avail, (int)sizeof buf));
        for (int i = 0; i < got; i++) {
            if (buf[i] == '\n') {
                onLine(line.c_str(), ctx);
                line = "";
            } else if (buf[i] != '\r' && line.length() < 200) {
                line += (char)buf[i];
            }
        }
    }
    data.stop();
    bool done = reply(control) == 226;
    command(control, "QUIT");
    control.stop();
    if (!done) err = "Transfer not completed";
    return done;
}
