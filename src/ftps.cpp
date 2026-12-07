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

// Logs in, opens the data channel for `cmd` and hands the received bytes to onData (return false to stop early).
static bool transfer(const String &ip, const String &accessCode, const String &cmd, const char *type,
                     bool (*onData)(const uint8_t *, size_t, void *), void *ctx, String &err) {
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
    command(control, String("TYPE ") + type);

    String pasv;
    if (command(control, "PASV", &pasv) != 227) { err = "Passive mode refused"; return false; }
    int n[6], from = pasv.indexOf('(');
    if (from < 0 || sscanf(pasv.c_str() + from, "(%d,%d,%d,%d,%d,%d)", &n[0], &n[1], &n[2], &n[3], &n[4], &n[5]) != 6) {
        err = "Bad passive reply";
        return false;
    }

    // The command goes first: the server starts TLS on the data channel only once it has it.
    control.print(cmd + "\r\n");
    if (!data.connect(ip.c_str(), (uint16_t)(n[4] * 256 + n[5]))) { err = "Data channel failed"; return false; }
    Serial.printf("[ftps] transfer: free %u, lowest %u\n", ESP.getFreeHeap(), ESP.getMinFreeHeap());
    int code = reply(control);
    if (code != 150 && code != 125) { err = "Refused (" + String(code) + ")"; return false; }

    uint8_t buf[1024];          // on the stack: a static buffer would cost RAM in the normal screen too
    uint32_t last = millis();
    bool stopped = false;
    while (millis() - last < TIMEOUT_MS) {
        int avail = data.available();
        if (avail <= 0) {
            if (!data.connected()) break;
            delay(2);
            continue;
        }
        last = millis();
        int got = data.read(buf, min(avail, (int)sizeof buf));
        if (got > 0 && !onData(buf, got, ctx)) { stopped = true; break; }
    }
    data.stop();
    bool done = stopped || reply(control) == 226;
    if (!stopped) command(control, "QUIT");
    control.stop();
    if (!done) err = "Transfer not completed";
    return done;
}

struct Lines {
    String line;
    void (*onLine)(const char *, void *);
    void *ctx;
};

static bool splitLines(const uint8_t *p, size_t n, void *ctx) {
    Lines &l = *(Lines *)ctx;
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '\n') {
            l.onLine(l.line.c_str(), l.ctx);
            l.line = "";
        } else if (p[i] != '\r' && l.line.length() < 200) {
            l.line += (char)p[i];
        }
    }
    return true;
}

bool ftps::list(const String &ip, const String &accessCode, const char *dir,
                void (*onLine)(const char *, void *), void *ctx, String &err) {
    Lines l{String(), onLine, ctx};
    return transfer(ip, accessCode, String("LIST ") + dir, "A", splitLines, &l, err);
}

bool ftps::get(const String &ip, const String &accessCode, const String &path,
               bool (*onData)(const uint8_t *, size_t, void *), void *ctx, String &err) {
    return transfer(ip, accessCode, "RETR " + path, "I", onData, ctx, err);
}
