#pragma once

#include <cstdint>
#include <string>

// Words over a character's head on the top screen.
namespace online {

struct Label {
    std::string name;         // small; empty for none
    std::string words;        // large, above the name; empty for none
    float       top[4] = {};  // the point in the world they stand on
    uint64_t    key = 0;      // the same character's from tick to tick
    int         depth = 0;    // set by Place: the larger, the nearer
    float       x = 0, y = 0; // set by Place: on the screen, in pixels
};

// Finds where a label stands. False when that is off the screen.
bool Place(Label &label);
// Draws a placed label; the furthest go first.
void DrawLabel(const Label &label);

} // namespace online
