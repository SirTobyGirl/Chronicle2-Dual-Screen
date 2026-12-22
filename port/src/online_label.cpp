#include "common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <string_view>
#include <vector>

#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "online_label.hpp"
#include "platform/overlay.hpp"

namespace online {
namespace {

// As platform/overlay.cpp has it, for its font.
struct FontGlyph {
    char                c;
    int                 advance;
    int                 x;
    int                 y;
    int                 w;
    int                 h;
    const std::uint8_t *bits;
};

#include "platform/overlay_font.inc"

constexpr int kSpace = 2; // round the letters, in font pixels
constexpr int kEdge = 4;  // to the screen's edge, in pixels

const FontGlyph *Find(char c) {
    const auto *glyph = std::ranges::find_if(kFont, [&](const FontGlyph &each) { return each.c == c; });
    return glyph != std::end(kFont) ? glyph : nullptr;
}

int Width(std::string_view text) {
    int width = 2 * kSpace;
    for (const char c : text) {
        const FontGlyph *glyph = Find(c);
        width += glyph != nullptr ? glyph->advance : 0;
    }
    return width;
}

// A rectangle in screen pixels, as two triangles. Not as a quad: the renderer takes a quad across the edge of the
// original's 4:3 picture for a piece of a fade and carries it on to the wide screen's edge (kazarov's FrameFlanks).
void Add(std::vector<gfx::Vertex2D> &out, const gfx::LogicalMapping &mapping, float left, float top, float right, float bottom,
         uint8_t grey, uint8_t alpha) {
    const float x[2] = {(left - mapping.offset_x) / mapping.scale_x, (right - mapping.offset_x) / mapping.scale_x};
    const float y[2] = {(top - mapping.offset_y) / mapping.scale_y, (bottom - mapping.offset_y) / mapping.scale_y};
    for (const int corner : {0, 1, 2, 2, 1, 3}) {
        out.push_back(gfx::Vertex2D{
            x[corner & 1], y[corner >> 1], 0.0f, 0.0f, 0.0f, {grey, grey, grey, alpha}
        });
    }
}

void Line(std::string_view text, const gfx::LogicalMapping &mapping, int pixel, int x, int y, gfx::InterpKey key) {
    const auto                 At = [&](int origin, int cells) { return static_cast<float>(origin + (cells * pixel)); };
    std::vector<gfx::Vertex2D> back;
    std::vector<gfx::Vertex2D> letters;
    Add(back, mapping, At(x, 0), At(y, 0), At(x, Width(text)), At(y, kFontHeight + (2 * kSpace)), 0, 0x50);
    int pen = kSpace;
    for (const char c : text) {
        const FontGlyph *glyph = Find(c);
        if (glyph == nullptr) {
            continue;
        }
        for (int row = 0; row < glyph->h; row++) {
            const std::uint8_t *line = glyph->bits + (static_cast<std::ptrdiff_t>(row) * glyph->w);
            for (int column = 0; column < glyph->w;) { // one rectangle for a run of the same strength
                int end = column + 1;
                while (end < glyph->w && line[end] == line[column]) {
                    end++;
                }
                if (line[column] != 0) {
                    const int down = kSpace + glyph->y + row;
                    Add(letters, mapping, At(x, pen + glyph->x + column), At(y, down), At(x, pen + glyph->x + end), At(y, down + 1),
                        0xFF, static_cast<uint8_t>(((line[column] * 0x80) + 127) / 255));
                }
                column = end;
            }
        }
        pen += glyph->advance;
    }
    gfx::DrawState blended;
    blended.blend = true;
    const gfx::Interp2DScope moving({.key = key, .generation = std::hash<std::string_view>{}(text)});
    gfx::Draw2D(gfx::Primitive::Triangles, back, {}, blended);
    if (!letters.empty()) {
        gfx::Draw2D(gfx::Primitive::Triangles, letters, {}, blended);
    }
}

} // namespace

bool Place(Label &label) {
    int at[4];
    if (mgTransWorldScreen(at, label.top) == 0) {
        return false; // behind the camera
    }
    const gfx::LogicalMapping world = gfx::GetPresentationMapping(false);
    label.x = world.offset_x + (static_cast<float>(at[0]) / 16.0f * world.scale_x);
    label.y = world.offset_y + (static_cast<float>(at[1]) / 16.0f * world.scale_y);
    label.depth = at[2];
    return label.x >= 0.0f && label.x <= static_cast<float>(world.pixel_width) && label.y >= 0.0f &&
           label.y <= static_cast<float>(world.pixel_height);
}

void DrawLabel(const Label &label) {
    const gfx::LogicalMapping world = gfx::GetPresentationMapping(false);
    const gfx::LogicalMapping ui = gfx::GetPresentationMapping(true);
    if (ui.scale_x <= 0.0f || ui.scale_y <= 0.0f) {
        return;
    }
    const int  small = OverlayPixelSize(world);
    const int  large = 2 * small;
    const int  line = kFontHeight + (2 * kSpace);
    const int  wide = static_cast<int>(world.pixel_width);
    const auto Left = [&](std::string_view text, int pixel) {
        const int width = Width(text) * pixel;
        return std::max(kEdge, std::min(static_cast<int>(std::lround(label.x)) - (width / 2), wide - width - kEdge));
    };
    const int name_height = label.name.empty() ? 0 : line * small;
    const int words_height = label.words.empty() ? 0 : line * large;
    // Both stand on the point, pushed down together where the top of the screen is in the way.
    const int y = std::max(kEdge, static_cast<int>(std::lround(label.y)) - name_height - words_height);
    if (!label.words.empty()) {
        Line(label.words, ui, large, Left(label.words, large), y, label.key + 1);
    }
    if (!label.name.empty()) {
        Line(label.name, ui, small, Left(label.name, small), y + words_height, label.key);
    }
}

} // namespace online
