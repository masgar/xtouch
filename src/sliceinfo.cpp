#include "sliceinfo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Copies the value of key="..." found between `at` and `end`.
static bool attr(const char *at, const char *end, const char *key, char *out, size_t n) {
    size_t len = strlen(key);
    for (const char *p = at; (p = strstr(p, key)) && p < end; p += len) {
        if (p == at || p[-1] != ' ' || p[len] != '=' || p[len + 1] != '"') continue;
        const char *from = p + len + 2, *to = strchr(from, '"');
        if (!to || to > end) return false;
        snprintf(out, n, "%.*s", (int)(to - from), from);
        return true;
    }
    return false;
}

std::vector<SlicePlate> parseSliceInfo(const char *xml) {
    std::vector<SlicePlate> plates;
    for (const char *p = xml; (p = strstr(p, "<plate>"));) {
        const char *end = strstr(p, "</plate>");
        if (!end) break;
        SlicePlate plate;
        const char *idx = strstr(p, "key=\"index\" value=\"");
        if (idx && idx < end) plate.index = atoi(idx + 19);
        for (const char *f = p; (f = strstr(f, "<filament ")) && f < end; f++) {
            const char *close = strchr(f, '>');
            if (!close || close > end) break;
            SliceFilament s;
            char v[16];
            if (attr(f, close, "id", v, sizeof v)) s.id = atoi(v);
            attr(f, close, "type", s.type, sizeof s.type);
            if (attr(f, close, "color", v, sizeof v) && v[0] == '#' && strlen(v) >= 7) {
                v[7] = 0;
                s.color = strtoul(v + 1, nullptr, 16);
                s.hasColor = true;
            }
            if (attr(f, close, "used_g", v, sizeof v)) s.grams = atof(v);
            plate.filaments.push_back(s);
        }
        if (plate.index > 0) plates.push_back(plate);
        p = end;
    }
    return plates;
}

uint32_t colorDistance(uint32_t a, uint32_t b) {
    uint32_t sum = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        int d = (int)((a >> shift) & 0xFF) - (int)((b >> shift) & 0xFF);
        sum += d * d;
    }
    return sum;
}
