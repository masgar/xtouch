#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vector>

// Picks one entry out of a zip file received as a stream, without keeping the rest.
// No Arduino dependencies, so it can be tested on a PC.

class ZipScan {
public:
    explicit ZipScan(const char *entry, size_t maxBytes = 4096);
    bool feed(const uint8_t *data, size_t len);      // false once the entry is complete: stop sending

    bool complete() const { return state == Done; }
    bool deflated() const { return method == 8; }
    const std::vector<uint8_t> &bytes() const { return out; }   // as stored in the zip (maybe compressed)

private:
    enum State { Search, Extra, Body, Done };
    const char *name;
    size_t nameLen, matched = 0, limit, skip = 0, want = 0;
    State state = Search;
    uint16_t method = 0;
    uint8_t tail[96] = {0};                          // last bytes seen: header + name
    size_t seen = 0;
    std::vector<uint8_t> out;

    void checkHeader();
};
