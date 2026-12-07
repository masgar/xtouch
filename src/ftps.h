#pragma once
#include <Arduino.h>

// Minimal client for the printer's SD card: FTPS with implicit TLS on port 990, user "bblp".
// Needs two TLS sessions at once (control and data), so use it only with MQTT and the main UI not running.

namespace ftps {
    // Calls onLine for every line of "LIST dir". Returns false and sets `err` on failure.
    bool list(const String &ip, const String &accessCode, const char *dir,
              void (*onLine)(const char *line, void *ctx), void *ctx, String &err);

    // Downloads a file, passing the bytes to onData as they arrive; onData returns false to stop.
    // The printer does not support partial downloads (REST).
    bool get(const String &ip, const String &accessCode, const String &path,
             bool (*onData)(const uint8_t *data, size_t len, void *ctx), void *ctx, String &err);
}
