#include "common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <string_view>
#include <vector>

#include "gfx/gfx.hpp"
#include "log/log.hpp"
#include "mglib.hpp"
#include "online_label.hpp"
#include "online_words.hpp"
#include "platform/datapacks.hpp"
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

// The overlay's font has capitals only: the few small letters a name of its own needs, drawn after it.
constexpr std::uint8_t kSmall_i[] = {0, 185, 255, 0, 110, 60, 0, 0, 0, 0, 255, 255, 0, 255, 255, 185, 255, 60, 185, 255, 0, 255, 255, 0, 255, 255, 0, 110, 255, 0};
constexpr std::uint8_t kSmall_l[] = {0, 255, 255, 0, 255, 255, 0, 255, 255, 185, 255, 60, 185, 255, 0, 185, 255, 0, 255, 255, 0, 255, 255, 0, 255, 255, 60, 110, 255, 185};
constexpr std::uint8_t kSmall_r[] = {255, 255, 0, 185, 255, 255, 255, 255, 255, 185, 255, 255, 185, 0, 0, 255, 255, 0, 0, 0, 255, 255, 0, 0, 0, 255, 185, 0, 0, 0, 255, 110, 0, 0, 0};
constexpr std::uint8_t kSmall_o[] = {0, 110, 255, 255, 185, 0, 185, 255, 185, 0, 255, 255, 255, 255, 0, 0, 255, 255, 255, 255, 0, 0, 255, 255, 255, 255, 0, 0, 255, 255, 255, 255, 0, 185, 255, 110, 0, 185, 255, 255, 110, 0};
constexpr std::uint8_t kSmall_b[] = {0, 255, 255, 0, 0, 0, 0, 255, 255, 0, 0, 0, 185, 255, 185, 0, 0, 0, 185, 255, 185, 185, 255, 185, 255, 255, 255, 255, 185, 255, 255, 255, 185, 0, 0, 255, 255, 255, 0, 0, 185, 255, 255, 255, 0, 0, 255, 255, 255, 255, 185, 255, 255, 110, 185, 255, 255, 255, 110, 0};
constexpr std::uint8_t kSmall_y[] = {255, 255, 0, 0, 185, 255, 185, 255, 0, 0, 255, 255, 110, 255, 110, 0, 255, 185, 0, 255, 255, 185, 255, 110, 0, 185, 255, 255, 255, 0, 0, 0, 255, 255, 185, 0, 0, 0, 255, 255, 0, 0, 0, 185, 255, 110, 0, 0, 0, 255, 185, 0, 0, 0};
constexpr FontGlyph    kSmall[] = {
    {'i', 4, 1, 0, 3, 10, kSmall_i},
    {'l', 4, 1, 0, 3, 10, kSmall_l},
    {'r', 6, 1, 3, 5, 7,  kSmall_r},
    {'o', 7, 1, 3, 6, 7,  kSmall_o},
    {'b', 7, 1, 0, 6, 10, kSmall_b},
    {'y', 7, 0, 3, 6, 9,  kSmall_y},
};

constexpr int kSpace = 2; // round the letters, in font pixels
constexpr int kEdge = 4;  // to the screen's edge, in pixels

using Colour = std::array<uint8_t, 3>;

constexpr std::array<std::string_view, 10> kBug = {".g.....g.", "..g...g..", "...ddd...", "g.ddddd.g", ".ggglggg.", "..gglgg..", "gggglgggg", "..gglgg..", ".ggglggg.", "g..ggg..g"};
constexpr std::array<std::string_view, 10> kUp = {"....yy...", "...yyy...", "...yy....", "..yyy....", "wyyyyyyy.", "wyyyyyyy.", "wyyyyyyy.", "wyyyyyy..", "wyyyyyy..", "........."};
constexpr std::array<std::string_view, 10> kDown = {".........", "wrrrrrr..", "wrrrrrr..", "wrrrrrrr.", "wrrrrrrr.", "wrrrrrrr.", "..rrr....", "...rr....", "...rrr...", "....rr..."};

constexpr std::array<std::string_view, 10> kGem = {".........", "..ccccc..", ".cwwcccb.", "cwwcccbbb", "bbbbbbbbb", ".cwccbbb.", "..cwcbb..", "...ccb...", "....c....", "........."};

// A flair's pixels, in the size of a letter; nothing for one this build does not know.
const std::array<std::string_view, 10> *Icon(int flair) {
    switch (flair) {
        case kBugHunter:
            return &kBug;
        case kThumbsUp:
            return &kUp;
        case kThumbsDown:
            return &kDown;
        case kDiamond:
            return &kGem;
        default:
            return nullptr;
    }
}

constexpr int kIconAdvance = 11;
constexpr int kItemSize = 14; // finer than the marks drawn here, so as tall as the line

// The cell of the weapons' icon sheet a flair is shown by, as comdat.cfg.json has it for the item; -1 for the marks drawn here.
int ItemCell(int flair) {
    switch (flair) {
        case kHandyStick:
            return 8; // item 9
        case kDarkCloud:
            return 57; // item 57, the sword
        default:
            return -1;
    }
}

// The game's own icon, read from the player's data: none of its pictures are in the app.
gfx::TextureHandle LoadItem(int item_cell) {
    const auto           asset = datapacks::Asset("textures/img/allitem_1.png");
    std::vector<uint8_t> png;
    std::vector<uint8_t> rgba;
    std::string          error;
    uint32_t             width = 0;
    uint32_t             height = 0;
    if (!asset || !datapacks::ReadFileBytes(*asset, png) || !datapacks::DecodePng(png, width, height, rgba, error)) {
        CT_LOG_WARN(Menu, "flair: no icon sheet {}", error);
        return gfx::kNullTexture;
    }
    // Its cell alone, without the border: 30x30 of the sheet's 256x768, or more from a redrawn one.
    const uint32_t       scale = std::max(width / 256, 1U);
    const uint32_t       size = 30 * scale;
    const uint32_t       left = (((static_cast<uint32_t>(item_cell) % 8) * 32) + 1) * scale;
    const uint32_t       top = (((static_cast<uint32_t>(item_cell) / 8) * 32) + 1) * scale;
    std::vector<uint8_t> cell;
    if (width < left + size || height < top + size) {
        return gfx::kNullTexture;
    }
    for (uint32_t row = 0; row < size; row++) {
        const auto from = rgba.begin() + ((static_cast<std::ptrdiff_t>(top + row) * width) + left) * 4;
        cell.insert(cell.end(), from, from + static_cast<std::ptrdiff_t>(size) * 4);
    }
    gfx::TextureDesc desc;
    desc.width = size;
    desc.height = size;
    desc.logical_width = 30;
    desc.logical_height = 30;
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    if (texture != gfx::kNullTexture && gfx::UpdateTextureNow(texture, 0, 0, 0, size, size, cell.data())) {
        return texture;
    }
    return gfx::kNullTexture;
}

gfx::TextureHandle ItemPicture(int flair) {
    static std::map<int, gfx::TextureHandle> pictures; // tried once each
    const int                                item_cell = ItemCell(flair);
    if (item_cell < 0) {
        return gfx::kNullTexture;
    }
    const auto found = pictures.find(flair);
    return found != pictures.end() ? found->second : pictures.emplace(flair, LoadItem(item_cell)).first->second;
}

bool HasIcon(int flair) { return Icon(flair) != nullptr || ItemPicture(flair) != gfx::kNullTexture; }

int IconAdvance(int flair) {
    if (!HasIcon(flair)) {
        return 0;
    }
    return Icon(flair) != nullptr ? kIconAdvance : kItemSize;
}

Colour Ink(char ink) {
    switch (ink) {
        case 'g':
            return {0x50, 0xD8, 0x48}; // the beetle
        case 'd':
            return {0x20, 0x80, 0x28}; // its head
        case 'l':
            return {0x18, 0x60, 0x20}; // between its wings
        case 'y':
            return {0xFF, 0xD0, 0x48}; // a thumb up
        case 'c':
            return {0x78, 0xE8, 0xFF}; // a diamond
        case 'b':
            return {0x28, 0x90, 0xE0}; // its shaded side
        case 'r':
            return {0xF0, 0x58, 0x48}; // and down
        default:
            return {0xFF, 0xFF, 0xFF};
    }
}

const FontGlyph *Find(char c) {
    const auto *glyph = std::ranges::find_if(kFont, [&](const FontGlyph &each) { return each.c == c; });
    if (glyph != std::end(kFont)) {
        return glyph;
    }
    const auto *small = std::ranges::find_if(kSmall, [&](const FontGlyph &each) { return each.c == c; });
    return small != std::end(kSmall) ? small : nullptr;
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
         Colour colour, uint8_t alpha) {
    const float x[2] = {(left - mapping.offset_x) / mapping.scale_x, (right - mapping.offset_x) / mapping.scale_x};
    const float y[2] = {(top - mapping.offset_y) / mapping.scale_y, (bottom - mapping.offset_y) / mapping.scale_y};
    for (const int corner : {0, 1, 2, 2, 1, 3}) {
        out.push_back(gfx::Vertex2D{
            x[corner & 1], y[corner >> 1], 0.0f, 0.0f, 0.0f, {colour[0], colour[1], colour[2], alpha}
        });
    }
}

void Line(std::string_view text, const gfx::LogicalMapping &mapping, int pixel, int x, int y, gfx::InterpKey key, Colour colour = {0xFF, 0xFF, 0xFF},
          int flair = 0, bool faint = false) {
    const auto                 At = [&](int origin, int cells) { return static_cast<float>(origin + (cells * pixel)); };
    std::vector<gfx::Vertex2D> back;
    std::vector<gfx::Vertex2D> letters;
    std::vector<gfx::Vertex2D> picture;
    Add(back, mapping, At(x, 0), At(y, 0), At(x, Width(text) + IconAdvance(flair)), At(y, kFontHeight + (2 * kSpace)), {0, 0, 0}, 0x50);
    int pen = kSpace;
    if (const auto *icon = Icon(flair)) {
        for (int row = 0; row < 10; row++) {
            const std::string_view line = (*icon)[static_cast<std::size_t>(row)];
            for (int column = 0; column < 9; column++) {
                if (const char ink = line[static_cast<std::size_t>(column)]; ink != '.') {
                    Add(letters, mapping, At(x, pen + column), At(y, kSpace + 1 + row), At(x, pen + column + 1), At(y, kSpace + 2 + row), Ink(ink), faint ? 0x50 : 0x80);
                }
            }
        }
        pen += kIconAdvance;
    } else if (HasIcon(flair)) {
        const uint8_t light = 0xE0; // they are dark on the label
        const float   edge[4] = {(At(x, pen - 1) - mapping.offset_x) / mapping.scale_x, (At(y, 0) - mapping.offset_y) / mapping.scale_y,
                                 (At(x, pen - 1 + kItemSize) - mapping.offset_x) / mapping.scale_x, (At(y, kItemSize) - mapping.offset_y) / mapping.scale_y};
        for (const int corner : {0, 1, 2, 2, 1, 3}) {
            const bool right = (corner & 1) != 0;
            const bool low = (corner >> 1) != 0;
            picture.push_back(gfx::Vertex2D{
                edge[right ? 2 : 0], edge[low ? 3 : 1], 0.0f, right ? 30.0f : 0.0f, low ? 30.0f : 0.0f, {light, light, light, static_cast<uint8_t>(faint ? 0x50 : 0x80)}
            });
        }
        pen += kItemSize;
    }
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
                        colour, static_cast<uint8_t>(((line[column] * 0x80) + 127) / 255));
                }
                column = end;
            }
        }
        pen += glyph->advance;
    }
    gfx::DrawState blended;
    blended.blend = true;
    const gfx::Interp2DScope moving({.key = key, .generation = std::hash<std::string_view>{}(text) + static_cast<std::size_t>(flair)});
    gfx::Draw2D(gfx::Primitive::Triangles, back, {}, blended);
    if (!picture.empty()) {
        gfx::TextureBinding binding;
        binding.texture = ItemPicture(flair);
        gfx::Draw2D(gfx::Primitive::Triangles, picture, binding, blended);
    }
    if (!letters.empty()) {
        gfx::Draw2D(gfx::Primitive::Triangles, letters, {}, blended);
    }
}

Colour NameColour(bool gold, bool faint) {
    if (gold) {
        return faint ? Colour{0xC0, 0x9A, 0x40} : Colour{0xFF, 0xD0, 0x30};
    }
    return faint ? Colour{0x90, 0x90, 0x90} : Colour{0xFF, 0xFF, 0xFF};
}

// Where a label's two lines go before it is lifted.
struct Layout {
    int small = 0, large = 0;                     // a font pixel of the name and of what is said
    int left = 0, top = 0, right = 0, bottom = 0; // round both lines
    int name_left = 0, name_top = 0, words_left = 0;
};

Layout LayoutOf(const Label &label) {
    const gfx::LogicalMapping world = gfx::GetPresentationMapping(false);
    Layout                    out;
    out.small = OverlayPixelSize(world);
    out.large = 2 * out.small;
    out.small += label.gold ? 1 : 0;
    const int  line = kFontHeight + (2 * kSpace);
    const int  wide = static_cast<int>(world.pixel_width);
    const int  middle = static_cast<int>(std::lround(label.x));
    const auto Left = [&](int width) { return std::max(kEdge, std::min(middle - (width / 2), wide - width - kEdge)); };
    const int  name_width = label.name.empty() ? 0 : (Width(label.name) + IconAdvance(label.flair)) * out.small;
    const int  words_width = label.words.empty() ? 0 : Width(label.words) * out.large;
    const int  words_height = label.words.empty() ? 0 : line * out.large;
    const int  height = words_height + (label.name.empty() ? 0 : line * out.small);
    out.name_left = Left(name_width);
    out.words_left = Left(words_width);
    // Both stand on the point, pushed down together where the top of the screen is in the way.
    out.top = std::max(kEdge, static_cast<int>(std::lround(label.y)) - height);
    out.name_top = out.top + words_height;
    out.bottom = out.top + height;
    out.left = Left(std::max(name_width, words_width));
    out.right = out.left + std::max(name_width, words_width);
    return out;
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

void Arrange(std::vector<Label> &labels) {
    static std::map<uint64_t, float> lifts; // eased, so that nobody's name jumps as others pass
    std::map<uint64_t, float>        next;
    std::vector<Layout>              taken;
    std::vector<Label>               kept;
    std::ranges::sort(labels, std::ranges::greater{}, &Label::depth);
    for (Label &label : labels) {
        const auto Lift = [&](const Layout &at) {
            int lift = 0;
            for (bool moved = true; moved;) {
                moved = false;
                for (const Layout &other : taken) {
                    if (at.left < other.right && other.left < at.right && at.top - lift < other.bottom && other.top < at.bottom - lift) {
                        lift = at.bottom - other.top + 1;
                        moved = true;
                    }
                }
            }
            return lift;
        };
        Layout at = LayoutOf(label);
        int    lift = Lift(at);
        // What is said goes as far up as it must; a name alone stays by its owner or is left out.
        const int name_room = 2 * (kFontHeight + (2 * kSpace)) * at.small;
        if (lift > name_room || at.top - lift < kEdge) {
            if (label.words.empty()) {
                continue;
            }
            label.name.clear();
            at = LayoutOf(label);
            lift = std::min(Lift(at), at.top - kEdge);
        }
        const auto before = lifts.find(label.key);
        label.lift = before != lifts.end() ? before->second + ((static_cast<float>(lift) - before->second) * 0.3f) : static_cast<float>(lift);
        next[label.key] = label.lift;
        at.top -= lift;
        at.bottom -= lift;
        taken.push_back(at);
        kept.push_back(std::move(label));
    }
    lifts = std::move(next);
    std::ranges::reverse(kept);
    labels = std::move(kept);
}

void DrawLabel(const Label &label) {
    const gfx::LogicalMapping ui = gfx::GetPresentationMapping(true);
    if (ui.scale_x <= 0.0f || ui.scale_y <= 0.0f) {
        return;
    }
    const Layout at = LayoutOf(label);
    const int    lift = static_cast<int>(std::lround(label.lift));
    if (!label.words.empty()) {
        Line(label.words, ui, at.large, at.words_left, at.top - lift, label.key + 1);
    }
    if (!label.name.empty()) {
        Line(label.name, ui, at.small, at.name_left, at.name_top - lift, label.key,
             NameColour(label.gold, label.faint), label.flair, label.faint);
    }
}

int NameWidth(const std::string &name, int flair) { return Width(name) + IconAdvance(flair); }

void DrawName(const std::string &name, int flair, bool gold, bool faint, const gfx::LogicalMapping &mapping, int pixel, int x, int y) {
    Line(name, mapping, pixel, x, y, 0x6F6E6D796E616D65, NameColour(gold, faint), flair, faint); // a key of its own
}

void DrawPanel(const std::vector<std::vector<std::pair<std::string, int>>> &rows, int columns) {
    constexpr Colour kLooks[] = {
        {0xFF, 0xFF, 0xFF},
        {0xFF, 0xD0, 0x30},
        {0x90, 0x90, 0x90}
    };
    constexpr int             kGap = 8, kBetween = 1; // in font pixels
    const gfx::LogicalMapping ui = gfx::GetPresentationMapping(true);
    if (ui.scale_x <= 0.0f || ui.scale_y <= 0.0f || rows.empty()) {
        return;
    }
    const int        pixel = OverlayPixelSize(gfx::GetPresentationMapping(false)) + 1;
    std::vector<int> wide(static_cast<std::size_t>(std::max(columns, 1)), 0);
    for (std::size_t row = 1; row < rows.size(); row++) {
        for (std::size_t i = 0; i < rows[row].size() && i < wide.size(); i++) {
            wide[i] = std::max(wide[i], Width(rows[row][i].first));
        }
    }
    const int      step = (kFontHeight + (2 * kSpace) + kBetween) * pixel;
    const int      left = static_cast<int>(ui.pixel_width) / 12;
    int            y = (static_cast<int>(ui.pixel_height) * 9 / 10) - (step * static_cast<int>(rows.size()));
    gfx::InterpKey key = 0x6F6E6D656E750000; // none of the labels'
    for (std::size_t row = 0; row < rows.size(); row++, y += step) {
        int x = left;
        for (std::size_t i = 0; i < rows[row].size(); i++) {
            const auto &[words, look] = rows[row][i];
            Line(words, ui, pixel, x, y, ++key, kLooks[look]);
            x += ((row == 0 ? Width(words) : wide[std::min(i, wide.size() - 1)]) + kGap) * pixel;
        }
    }
}

} // namespace online
