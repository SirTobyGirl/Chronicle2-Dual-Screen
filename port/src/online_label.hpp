#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "gfx/gfx.hpp"

// Words over a character's head on the top screen.
namespace online {

struct Label {
    std::string name;          // small; empty for none
    std::string words;         // large, above the name; empty for none
    bool        faint = false; // the name in grey: a ghost's
    bool        gold = false;  // the name in gold, a little larger: someone the server knows
    int         flair = 0;     // Flair, drawn before the name
    float       top[4] = {};   // the point in the world they stand on
    uint64_t    key = 0;       // the same character's from tick to tick
    int         depth = 0;     // set by Place: the larger, the nearer
    float       x = 0, y = 0;  // set by Place: on the screen, in pixels
    float       lift = 0.0f;   // set by Arrange: how far above that it is drawn, in pixels
};

// Finds where a label stands. False when that is off the screen.
bool Place(Label &label);
// Moves placed labels up off each other, the nearest first, and leaves out a name with no room near its owner. What is left is
// in drawing order, the furthest first.
void Arrange(std::vector<Label> &labels);
// Draws a placed label; the furthest go first.
void DrawLabel(const Label &label);
// Rows of words at the lower left, in up to `columns` columns below the first row, the page's titles. Each with how it looks: 0 white,
// 1 gold, 2 grey.
void DrawPanel(const std::vector<std::vector<std::pair<std::string, int>>> &rows, int columns);

// A name and its flair as over a head, for the bottom screen: `pixel` is a font pixel's size, and the width is in font pixels.
int  NameWidth(const std::string &name, int flair);
void DrawName(const std::string &name, int flair, bool gold, bool faint, const gfx::LogicalMapping &mapping, int pixel, int x, int y);

} // namespace online
