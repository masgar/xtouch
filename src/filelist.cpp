#include "filelist.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool parseListLine(const char *line, ListLine &out) {
    // drw-rw-rw-   1 root  root         0 Jan 01 1980 name with spaces
    char perms[16], month[4], when[8];
    int day = 0, used = 0;
    unsigned long size = 0;
    if (sscanf(line, "%15s %*s %*s %*s %lu %3s %d %7s%n", perms, &size, month, &day, when, &used) != 5 || !used) return false;
    const char *name = line + used;
    if (*name != ' ') return false;
    name++;
    if (!*name) return false;
    static const char *MONTHS = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *m = strstr(MONTHS, month);
    if (!m || strlen(month) != 3 || (m - MONTHS) % 3) return false;

    out = ListLine();
    out.name = name;
    out.dir = perms[0] == 'd';
    out.size = size;
    out.month = (m - MONTHS) / 3 + 1;
    out.day = day;
    if (strchr(when, ':')) sscanf(when, "%d:%d", &out.hour, &out.minute);
    else out.year = atoi(when);
    return true;
}

static bool endsWith(const std::string &s, const char *tail) {
    size_t n = strlen(tail);
    return s.size() > n && s.compare(s.size() - n, n, tail) == 0;
}

std::string modelBase(const std::string &name) {
    if (!endsWith(name, ".3mf") || name[0] == '.') return "";
    std::string b = name.substr(0, name.size() - 4);
    if (endsWith(b, ".gcode")) b.resize(b.size() - 6);
    return b;
}

int plateSuffix(const std::string &base) {
    size_t at = base.rfind("_plate_");
    if (at == std::string::npos) return 0;
    const char *d = base.c_str() + at + 7;
    if (!*d || strspn(d, "0123456789") != strlen(d)) return 0;
    return atoi(d);
}

bool gcodePlate(const std::string &name, std::string &base, int &plate) {
    if (!endsWith(name, ".gcode")) return false;
    std::string b = name.substr(0, name.size() - 6);
    plate = plateSuffix(b);
    if (plate <= 0) return false;
    base = b.substr(0, b.rfind("_plate_"));
    return true;
}

uint32_t dateKey(const ListLine &l, int nowYear, int nowMonth) {
    int year = l.year;
    if (year < 0) year = nowYear <= 0 ? 4000 : (l.month > nowMonth ? nowYear - 1 : nowYear);
    return ((((uint32_t)year * 13 + l.month) * 32 + l.day) * 24 + l.hour) * 60 + l.minute;
}
