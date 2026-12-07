#pragma once
#include <stdint.h>
#include <string>

// Parsing of the printer's "LIST" output and file names. No Arduino dependencies, so it can be tested on a PC.

struct ListLine {
    std::string name;
    bool dir = false;
    uint32_t size = 0;            // bytes
    int month = 0, day = 0;       // 1..12, 1..31
    int hour = 0, minute = 0;
    int year = -1;                // -1: recent file, the line carries the time instead
};

bool parseListLine(const char *line, ListLine &out);

// "x.gcode.3mf" and "x.3mf" -> "x". Empty if the name is not a .3mf.
std::string modelBase(const std::string &name);

// Number of a trailing "_plate_N", 0 if there is none.
int plateSuffix(const std::string &base);

// For "x_plate_N.gcode" (what the printer extracts into /cache) returns true with base "x" and plate N.
bool gcodePlate(const std::string &name, std::string &base, int &plate);

// Newer files get a larger key. nowYear/nowMonth resolve the lines without a year; 0 if unknown.
uint32_t dateKey(const ListLine &l, int nowYear, int nowMonth);
