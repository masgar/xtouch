#pragma once
#include <stdint.h>
#include <vector>

// "Metadata/slice_info.config" of a sliced .3mf: which plates there are and what filament each one needs.
// No Arduino dependencies, so it can be tested on a PC.

struct SliceFilament {
    int id = 0;                // position in the project, 1-based
    char type[8] = "";         // "PLA", "PETG-CF"...
    uint32_t color = 0;        // 0xRRGGBB
    bool hasColor = false;
    float grams = 0;
};

struct SlicePlate {
    int index = 0;             // N of "Metadata/plate_N.gcode"
    std::vector<SliceFilament> filaments;
};

// Only complete <plate> elements are returned, in file order.
std::vector<SlicePlate> parseSliceInfo(const char *xml);

// Distance between two 0xRRGGBB colors, 0 = same.
uint32_t colorDistance(uint32_t a, uint32_t b);
