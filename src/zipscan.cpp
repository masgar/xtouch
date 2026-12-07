#include "zipscan.h"
#include <string.h>

ZipScan::ZipScan(const char *entry, size_t maxBytes) : name(entry), nameLen(strlen(entry)), limit(maxBytes) {}

void ZipScan::checkHeader() {
    // local file header: 30 bytes before the name
    size_t need = 30 + nameLen;
    if (need > sizeof tail || seen < need) return;
    uint8_t h[30];
    for (size_t i = 0; i < 30; i++) h[i] = tail[(seen - need + i) % sizeof tail];
    if (memcmp(h, "PK\x03\x04", 4) || h[26] + (h[27] << 8) != (int)nameLen) return;     // e.g. the central directory
    uint16_t flags = h[6] | (h[7] << 8);
    method = h[8] | (h[9] << 8);
    uint32_t size = h[18] | (h[19] << 8) | ((uint32_t)h[20] << 16) | ((uint32_t)h[21] << 24);
    skip = h[28] | (h[29] << 8);
    // with a data descriptor the size is unknown here: take up to the limit, inflating stops by itself
    want = (flags & 8) || !size ? limit : (size < limit ? size : limit);
    state = skip ? Extra : Body;
    out.reserve(want < limit ? want : 1024);
}

bool ZipScan::feed(const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len && state != Done; i++) {
        uint8_t c = data[i];
        if (state == Search) {
            tail[seen % sizeof tail] = c;
            seen++;
            if (c == (uint8_t)name[matched]) matched++;
            else matched = c == (uint8_t)name[0] ? 1 : 0;   // enough: the first letter does not repeat in our names
            if (matched == nameLen) {
                matched = 0;
                checkHeader();
            }
        } else if (state == Extra) {
            if (--skip == 0) state = Body;
        } else {
            out.push_back(c);
            if (out.size() >= want) state = Done;
        }
    }
    return state != Done;
}
