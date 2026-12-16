#include "thor_panel.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "gamedata.hpp"
#include "gfx/gfx.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "platform/datapacks.hpp"
#include "platform/overlay.hpp"
#include "thor_bridge.hpp"
#include "video/movie_playback.hpp"

namespace thor {

namespace {

// Everything is laid out in design units (kWidth x kHeight) and scaled to the render target's real pixel size.
constexpr float kWidth = 1240.0f;
constexpr float kHeight = 1080.0f;

struct Box {
    float x, y, w, h;

    bool Contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// The three active-item buttons, across the panel below the status lines.
constexpr Box kSlot[3] = {
    {40,  220, 360, 130},
    {440, 220, 360, 130},
    {840, 220, 360, 130},
};

// The bag grid: columns x visible rows of cells, scrolled by rows with the two buttons beside it.
constexpr int   kColumns = 5;
constexpr int   kRows = 4;
constexpr float kCellW = 210.0f;
constexpr float kCellH = 120.0f;
constexpr float kGap = 12.0f;
constexpr float kGridX = 40.0f;
constexpr float kGridY = 380.0f;
constexpr Box   kScrollUp{1150, kGridY, 70, 252};
constexpr Box   kScrollDown{1150, kGridY + 264, 70, 252};
constexpr Box   kHelp{40, 920, 960, 130};
constexpr Box   kTrash{1020, 920, 180, 130};
// What the lower screen shows: the panel (a dungeon in free play), the top screen's picture carried on below it, or nothing
// (a movie). A change waits until it has held for a moment, as the renderer remakes its raster for it.
enum class Mode {
    Panel,
    Extended,
    Movie
};
Mode g_mode_current = Mode::Movie; // no extension, as the renderer starts
Mode g_mode_pending = Mode::Movie;
int  g_mode_held = 0;
int  g_reduced = 0; // 0: full size; 1 or 2: the extended raster is capped (kReducedHeights) because the scene is too heavy

// Output rows the extended raster is capped to at reduction level 1 and 2 (1280x1353 and 960x1015 of the 1920x2030), and the
// display GPU time under which a scene at that level is light enough to go back to full size.
constexpr uint32_t kReducedHeights[2] = {720, 540};
constexpr double   kRestoreBelowMs[2] = {9.0, 5.0};
constexpr double   kHeavyAboveMs = 22.0;          // a display frame needing more GPU time than this (about 45 fps) is too heavy as it is
constexpr uint32_t kExtensionRows = 950;          // rows of the extended picture the lower screen shows, in top-screen pixels
constexpr float    kExtensionShownWidth = 0.568f; // and its width as a share of the top screen's (1091 of 1920)
constexpr float    kDragStart = 14.0f;            // design units a finger must travel before a press becomes a drag

struct TouchEvent {
    int   action;
    float x, y;
    int   w, h;
};

gfx::TextureHandle      g_panel = gfx::kNullTexture;
std::atomic<float>      g_scale_x{1.0f}; // target pixels per design unit, as last drawn
std::atomic<float>      g_scale_y{1.0f};
std::atomic<bool>       g_active{false}; // a second display is up (set from the Android UI thread)
std::mutex              g_touch_lock;
std::vector<TouchEvent> g_touches;

// Touch state (the game thread's, from ProcessTick and DrawPanel).
enum class Hit {
    None,
    Place,
    ScrollUp,
    ScrollDown
};
Hit   g_hit = Hit::None; // what the finger went down on
Place g_src;             // for Hit::Place
bool  g_dragging = false;
float g_down_x = 0, g_down_y = 0;
float g_x = 0, g_y = 0; // the finger, in design units
Place g_selected{false, -1};
int   g_scroll = 0;   // first visible row
int   g_bag_size = 0; // places in the bag, as last read

Box CellBox(int index) {
    const int row = index / kColumns - g_scroll;
    const int col = index % kColumns;
    return {kGridX + col * (kCellW + kGap), kGridY + row * (kCellH + kGap), kCellW, kCellH};
}

bool CellVisible(int index) {
    const int row = index / kColumns - g_scroll;
    return row >= 0 && row < kRows;
}

int MaxScroll() { return std::max(0, (g_bag_size + kColumns - 1) / kColumns - kRows); }

// The place under a point, or false.
bool PlaceAt(float x, float y, Place &out) {
    for (int i = 0; i < 3; i++) {
        if (kSlot[i].Contains(x, y)) {
            out = {true, i};
            return true;
        }
    }
    for (int i = 0; i < g_bag_size; i++) {
        if (CellVisible(i) && CellBox(i).Contains(x, y)) {
            out = {false, i};
            return true;
        }
    }
    return false;
}

// Colours are ordinary 0..255 values; the renderer's vertex colours are PS2-style (0x80 is full), so they are halved here.
void Rect(const Box &box, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha = 255) {
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const gfx::LogicalMapping m = gfx::GetLogicalMapping(g_panel);
    auto                      V = [&](float x, float y) {
        return gfx::Vertex2D{
            (x * sx - m.offset_x) / m.scale_x,
            (y * sy - m.offset_y) / m.scale_y,
            0.0f,
            0.0f,
            0.0f,
            {static_cast<uint8_t>(r / 2), static_cast<uint8_t>(g / 2), static_cast<uint8_t>(b / 2), static_cast<uint8_t>(alpha / 2)}
        };
    };
    const std::vector<gfx::Vertex2D> quad = {V(box.x, box.y), V(box.x + box.w, box.y), V(box.x + box.w, box.y + box.h),
                                             V(box.x, box.y + box.h)};
    gfx::DrawState                   state;
    state.blend = alpha < 255;
    gfx::Draw2D(gfx::Primitive::Quads, quad, {}, state);
}

void Frame(const Box &box, float t, uint8_t r, uint8_t g, uint8_t b) {
    Rect({box.x, box.y, box.w, t}, r, g, b);
    Rect({box.x, box.y + box.h - t, box.w, t}, r, g, b);
    Rect({box.x, box.y, t, box.h}, r, g, b);
    Rect({box.x + box.w - t, box.y, t, box.h}, r, g, b);
}

// The game's menu look: gold line-work on brown leather, taken from the menu's own background picture.
struct Rgb {
    uint8_t r, g, b;
};

constexpr Rgb kGold{0xD6, 0xAA, 0x4A};
constexpr Rgb kGoldDim{0x8E, 0x6C, 0x30};
constexpr Rgb kGoldBright{0xFF, 0xE6, 0x90};
constexpr Rgb kPlate{0x2C, 0x18, 0x0C}; // dark leather, drawn translucent over the background

void Plate(const Box &box, Rgb edge = kGoldDim, uint8_t alpha = 170) {
    Rect(box, kPlate.r, kPlate.g, kPlate.b, alpha);
    Frame(box, 3, edge.r, edge.g, edge.b);
}

// A gauge: a dark well with a coloured fill, gold edged.
void Bar(const Box &box, float fraction, Rgb fill) {
    Rect(box, 0x12, 0x0A, 0x06);
    fraction = std::clamp(fraction, 0.0f, 1.0f);
    if (fraction > 0.0f) {
        Rect({box.x + 2, box.y + 2, (box.w - 4) * fraction, box.h - 4}, fill.r, fill.g, fill.b);
        Rect({box.x + 2, box.y + 2, (box.w - 4) * fraction, (box.h - 4) / 3}, std::min(255, fill.r + 60), std::min(255, fill.g + 60),
             std::min(255, fill.b + 60), 150); // a sheen along the top, as the game's gauges have
    }
    Frame(box, 2, kGold.r, kGold.g, kGold.b);
}

// Text at a design position; `size` is design units per font pixel.
void Text(const char *text, float x, float y, float size) {
    const gfx::LogicalMapping m = gfx::GetLogicalMapping(g_panel);
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const int                 pixel = std::max(1, static_cast<int>(std::lround(std::min(sx, sy) * size)));
    OverlayDrawText(text, m, pixel, static_cast<int>(x * sx), static_cast<int>(y * sy));
}

// The game's two icon sheets (256x768, 32x32 cells, 8 to a row), decoded from the user's data at first use and kept here:
// the dungeon loads them only for a moment to fill its status bar and then deletes them, so the game's own copies are gone
// by the time the panel draws. Sheet 0 (_0) holds items, 1 (_1) weapons and attachments.
gfx::TextureHandle g_sheet[2] = {gfx::kNullTexture, gfx::kNullTexture};
bool               g_sheets_tried = false;

void LoadSheets() {
    g_sheets_tried = true;
    for (int i = 0; i < 2; i++) {
        const std::string    name = "textures/img/allitem_" + std::to_string(i) + ".png";
        const auto           asset = datapacks::Asset(name);
        std::vector<uint8_t> png;
        std::vector<uint8_t> rgba;
        std::string          error;
        uint32_t             width = 0;
        uint32_t             height = 0;
        if (!asset || !datapacks::ReadFileBytes(*asset, png) || !datapacks::DecodePng(png, width, height, rgba, error)) {
            CT_LOG_WARN(Menu, "thor icons: cannot load {}", name);
            continue;
        }
        gfx::TextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.logical_width = 256; // a redrawn, larger sheet is addressed in the same texels
        desc.logical_height = 768;
        const gfx::TextureHandle texture = gfx::CreateTexture(desc);
        if (texture != gfx::kNullTexture && gfx::UpdateTextureNow(texture, 0, 0, 0, width, height, rgba.data())) {
            g_sheet[i] = texture;
        }
    }
}

// An item's icon from those sheets, drawn into a design-unit square. False when the sheet is missing or the item has none.
bool Icon(int item_no, float x, float y, float size) {
    if (!g_sheets_tried) {
        LoadSheets();
    }
    const CDataCommon *common = GetCommonItemData(item_no);
    const int          icon = GetItemIconNo(item_no);
    if (common == nullptr || icon < 0 || common->icon_texture_no > 1) {
        return false;
    }
    // icon_texture_no 0 is the weapon sheet (_1) and 1 the item sheet (_0), as the menu names them (wepicon, itemicon).
    const gfx::TextureHandle handle = g_sheet[1 - common->icon_texture_no];
    if (handle == gfx::kNullTexture) {
        return false;
    }
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const gfx::LogicalMapping m = gfx::GetLogicalMapping(g_panel);
    const float               u = static_cast<float>(icon % 8) * 32.0f + 1.0f; // the cell's 30x30 picture, inside its border
    const float               v = static_cast<float>(icon / 8) * 32.0f + 1.0f;
    auto                      V = [&](float px, float py, float tu, float tv) {
        return gfx::Vertex2D{
            (px * sx - m.offset_x) / m.scale_x, (py * sy - m.offset_y) / m.scale_y, 0.0f, tu, tv, {0x80, 0x80, 0x80, 0x80}
        };
    };
    const std::vector<gfx::Vertex2D> quad = {V(x, y, u, v), V(x + size, y, u + 30, v), V(x + size, y + size, u + 30, v + 30),
                                             V(x, y + size, u, v + 30)};
    gfx::TextureBinding              binding;
    binding.texture = handle;
    gfx::DrawState state;
    state.blend = true;
    gfx::Draw2D(gfx::Primitive::Quads, quad, binding, state);
    return true;
}

// The menu's leather background (textures/menu/0/mn_bg_0.png, 512x512), decoded from the user's data at first use.
gfx::TextureHandle g_background = gfx::kNullTexture;
bool               g_background_tried = false;

void DrawBackground() {
    if (!g_background_tried) {
        g_background_tried = true;
        const auto           asset = datapacks::Asset("textures/menu/0/mn_bg_0.png");
        std::vector<uint8_t> png;
        std::vector<uint8_t> rgba;
        std::string          error;
        uint32_t             width = 0;
        uint32_t             height = 0;
        if (asset && datapacks::ReadFileBytes(*asset, png) && datapacks::DecodePng(png, width, height, rgba, error)) {
            gfx::TextureDesc desc;
            desc.width = width;
            desc.height = height;
            desc.logical_width = 512;
            desc.logical_height = 512;
            const gfx::TextureHandle texture = gfx::CreateTexture(desc);
            if (texture != gfx::kNullTexture && gfx::UpdateTextureNow(texture, 0, 0, 0, width, height, rgba.data())) {
                g_background = texture;
            }
        } else {
            CT_LOG_WARN(Menu, "thor: cannot load the menu background");
        }
    }
    if (g_background == gfx::kNullTexture) {
        Rect({0, 0, kWidth, kHeight}, 0x4A, 0x2E, 0x1C);
        return;
    }
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const gfx::LogicalMapping m = gfx::GetLogicalMapping(g_panel);
    auto                      V = [&](float px, float py, float tu, float tv) {
        return gfx::Vertex2D{
            (px * sx - m.offset_x) / m.scale_x, (py * sy - m.offset_y) / m.scale_y, 0.0f, tu, tv, {0x80, 0x80, 0x80, 0x80}
        };
    };
    // One picture stretched over the whole panel.
    const std::vector<gfx::Vertex2D> quad = {V(0, 0, 0, 0), V(kWidth, 0, 512, 0), V(kWidth, kHeight, 512, 512), V(0, kHeight, 0, 512)};
    gfx::TextureBinding              binding;
    binding.texture = g_background;
    gfx::DrawState state;
    gfx::Draw2D(gfx::Primitive::Quads, quad, binding, state);
}

// Where the view's pixel lands in design units.
void ToDesign(const TouchEvent &event, float &x, float &y) {
    const float sx = g_scale_x.load();
    const float sy = g_scale_y.load();
    const float tw = kWidth * sx;
    const float th = kHeight * sy;
    const float fit = std::min(static_cast<float>(event.w) / tw, static_cast<float>(event.h) / th);
    x = (event.x - (static_cast<float>(event.w) - tw * fit) / 2.0f) / fit / sx;
    y = (event.y - (static_cast<float>(event.h) - th * fit) / 2.0f) / fit / sy;
}

void Reset() {
    g_hit = Hit::None;
    g_dragging = false;
}

bool Filled(const Snapshot &now, Place place) {
    if (place.active) {
        return place.index >= 0 && place.index < 3 && now.active[place.index].filled;
    }
    return place.index >= 0 && place.index < static_cast<int>(now.bag.size()) && now.bag[place.index].filled;
}

} // namespace

void SetPanelActive(bool active) { g_active.store(active); }

void PanelTouch(int action, float x, float y, int view_width, int view_height) {
    CT_LOG_DEBUG_LIMIT(std::chrono::milliseconds(200), Menu, "thor: touch {} at {:.0f},{:.0f} in {}x{}", action, x, y, view_width, view_height);
    std::lock_guard guard(g_touch_lock);
    if (g_touches.size() < 256) {
        g_touches.push_back({action, x, y, view_width, view_height});
    }
}

void ProcessTick() {
    std::vector<TouchEvent> events;
    {
        std::lock_guard guard(g_touch_lock);
        events.swap(g_touches);
    }
    if (events.empty()) {
        return;
    }
    const Snapshot now = ReadSnapshot();
    for (const TouchEvent &event : events) {
        if (event.w <= 0 || event.h <= 0) {
            continue;
        }
        float x = 0, y = 0;
        ToDesign(event, x, y);
        g_x = x;
        g_y = y;
        if (event.action == 0) {
            Reset();
            Place place;
            if (kScrollUp.Contains(x, y)) {
                g_hit = Hit::ScrollUp;
            } else if (kScrollDown.Contains(x, y)) {
                g_hit = Hit::ScrollDown;
            } else if (PlaceAt(x, y, place)) {
                g_hit = Hit::Place;
                g_src = place;
                g_down_x = x;
                g_down_y = y;
            }
        } else if (event.action == 2) {
            if (g_hit == Hit::Place && !g_dragging && Filled(now, g_src) &&
                std::hypot(x - g_down_x, y - g_down_y) > kDragStart) {
                g_dragging = true;
            }
        } else if (event.action == 1) {
            if (g_hit == Hit::ScrollUp && kScrollUp.Contains(x, y)) {
                g_scroll = std::max(0, g_scroll - 1);
            } else if (g_hit == Hit::ScrollDown && kScrollDown.Contains(x, y)) {
                g_scroll = std::min(MaxScroll(), g_scroll + 1);
            } else if (g_hit == Hit::Place) {
                Place target;
                if (g_dragging) {
                    if (kTrash.Contains(x, y)) {
                        DiscardItem(g_src);
                    } else if (PlaceAt(x, y, target)) {
                        MoveItem(g_src, target);
                    }
                } else if (g_src.active) {
                    UseActiveItem(g_src.index); // a tap on an active slot uses it
                } else {
                    g_selected = g_src; // a tap on a bag cell shows its name
                }
            }
            Reset();
        } else {
            Reset();
        }
    }
}

namespace {

void ApplyExtension() {
    gfx::SetCanvasExtension(g_mode_current == Mode::Extended ? kExtensionRows : 0, kExtensionShownWidth, g_reduced > 0 ? kReducedHeights[g_reduced - 1] : 0);
}

const char *ModeName(Mode mode) {
    switch (mode) {
        case Mode::Panel:
            return "panel";
        case Mode::Extended:
            return "extended";
        case Mode::Movie:
            return "movie";
    }
    return "?";
}

// A line in the log about how the game and the display are keeping up: once a second the renderer's collected timings are
// taken, and a line is written for a window with a stall (a presented frame or a game tick over 50 ms), else for one window
// in ten. It says which mode and raster the lower screen was in, so a hitch can be put to a scene. Called once per game tick.
void LogPerformance() {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point window_start{};
    static Clock::time_point last_tick{};
    static double            tick_max_ms = 0.0;
    static int               ticks = 0;
    static int               quiet_windows = 0;
    const Clock::time_point  now = Clock::now();
    if (window_start == Clock::time_point{}) {
        gfx::SetFrameTimingEnabled(true);
        window_start = last_tick = now;
        return;
    }
    tick_max_ms = std::max(tick_max_ms, std::chrono::duration<double, std::milli>(now - last_tick).count());
    last_tick = now;
    ticks++;
    const double elapsed = std::chrono::duration<double>(now - window_start).count();
    if (elapsed < 1.0) {
        return;
    }
    const gfx::FrameTimings timings = gfx::TakeFrameTimings();
    const bool              stall = timings.present_interval.max_ms > 50.0 || tick_max_ms > 50.0;
    // A scene the GPU draws too slowly at the extended raster's size (a cutscene's full-screen effects, say) is drawn at a
    // lower one, and a lower one still if that is not enough, until it lightens. It is read from the same timings: the
    // display frames' GPU time.
    {
        static int   heavy_windows = 0;
        static int   light_windows = 0;
        const bool   measured = timings.display_gpu.count > 0;
        const double gpu_ms = timings.display_gpu.Average();
        if (g_mode_current != Mode::Extended) {
            heavy_windows = light_windows = 0;
        } else {
            heavy_windows = measured && gpu_ms > kHeavyAboveMs ? heavy_windows + 1 : 0;
            light_windows = g_reduced > 0 && measured && gpu_ms < kRestoreBelowMs[g_reduced - 1] ? light_windows + 1 : 0;
            if (heavy_windows >= 3 && g_reduced < 2) {
                g_reduced++;
                heavy_windows = light_windows = 0;
                ApplyExtension();
                CT_LOG_INFO(Gfx, "perf: extended view too heavy ({:.0f} ms of GPU per display frame); raster capped to {} rows", gpu_ms,
                            kReducedHeights[g_reduced - 1]);
            } else if (light_windows >= 5) {
                g_reduced = 0;
                heavy_windows = light_windows = 0;
                ApplyExtension();
                CT_LOG_INFO(Gfx, "perf: scene is light again; extended raster restored to full size");
            }
        }
    }
    if (stall || ++quiet_windows >= 10) {
        quiet_windows = 0;
        const uint32_t *bucket = timings.interval_buckets;
        CT_LOG_INFO(Gfx,
                    "perf{}: loop {} mode {} raster {}  ticks {:.0f}/s (max {:.0f} ms)  presented {:.0f}/s (max {:.0f} ms; "
                    "<=1.25p {} <=2.25p {} <=3.25p {} longer {})  cpu display {:.1f}/{:.1f} ms  gpu display {:.1f}/{:.1f} ms  canonical cpu {:.1f}/{:.1f} ms gpu {:.1f}/{:.1f} ms",
                    stall ? " STALL" : "", GetNowLoopNo(), ModeName(g_mode_current), g_mode_current == Mode::Extended ? (g_reduced == 0 ? "2030" : g_reduced == 1 ? "1353 (capped)"
                                                                                                                                                                  : "1015 (capped)")
                                                                                                                      : "1080",
                    static_cast<double>(ticks) / elapsed, tick_max_ms, static_cast<double>(timings.present_interval.count) / elapsed,
                    timings.present_interval.max_ms, bucket[0], bucket[1], bucket[2], bucket[3], timings.display_cpu.Average(),
                    timings.display_cpu.max_ms, timings.display_gpu.Average(), timings.display_gpu.max_ms, timings.canonical_cpu.Average(),
                    timings.canonical_cpu.max_ms, timings.canonical_gpu.Average(), timings.canonical_gpu.max_ms);
    }
    window_start = now;
    tick_max_ms = 0.0;
    ticks = 0;
}

} // namespace

void DrawPanel() {
    static bool was_active = false;
    if (!g_active.load()) {
        if (was_active) {
            g_reduced = 0;
            gfx::SetCanvasExtension(0, 1.0f); // the second display went away: the extension has nowhere to show
            g_mode_current = g_mode_pending = Mode::Movie;
            was_active = false;
        }
        if (g_panel != gfx::kNullTexture) {
            gfx::SetSecondarySource(gfx::kNullTexture);
        }
        return;
    }
    was_active = true;
    LogPerformance();
    if (g_panel == gfx::kNullTexture) {
        g_panel = gfx::CreateRenderTarget(static_cast<uint32_t>(kWidth), static_cast<uint32_t>(kHeight), false);
        if (g_panel == gfx::kNullTexture) {
            return;
        }
    }
    // What the lower screen shows, and why. In free play in a dungeon: the panel. A movie: nothing (the picture is the top
    // screen's alone). Anything else (towns, the title, the pause menu, cutscenes, loading): the top screen's picture carried
    // on below it, which the renderer draws into a raster that goes on past the top screen's part. The Thor's lower screen
    // is 1240x1080 pixels at 417 ppi and the upper 1920x1080 at 367, so it spans 1091x950 of the upper's pixels.
    // A change waits until it has held for a moment, as the raster is remade for it.
    const Mode wanted = MoviePortOpen() ? Mode::Movie : (InDungeon() && InPlay() ? Mode::Panel : Mode::Extended);
    if (wanted != g_mode_pending) {
        g_mode_pending = wanted;
        g_mode_held = 0;
    } else if (g_mode_pending != g_mode_current && ++g_mode_held >= (g_mode_pending == Mode::Movie ? 2 : 20)) {
        g_mode_current = g_mode_pending;
        g_reduced = 0;
        ApplyExtension();
    }
    if (g_mode_current != Mode::Panel) {
        Reset();
        {
            std::lock_guard guard(g_touch_lock);
            g_touches.clear();
        }
        gfx::SetSecondarySource(gfx::kNullTexture); // black, where the extension does not take the screen
        return;
    }
    // Every tick: the second display goes away with the app in the background and comes back with a new surface.
    gfx::SetSecondarySource(g_panel);

    const gfx::TextureHandle before = gfx::CurrentRenderTarget();
    gfx::SetRenderTarget(g_panel);
    const uint8_t black[4] = {0, 0, 0, 255};
    gfx::Clear(true, black, true, 0.0f);

    const gfx::LogicalMapping mapping = gfx::GetLogicalMapping(g_panel);
    g_scale_x.store(static_cast<float>(mapping.pixel_width) / kWidth);
    g_scale_y.store(static_cast<float>(mapping.pixel_height) / kHeight);

    const Snapshot now = ReadSnapshot();
    char           line[96];
    DrawBackground();

    // The status band: the top screen's health gauge and weapon gauges, as the game's own status bar shows them.
    {
        std::snprintf(line, sizeof line, "%s", now.character == 1 ? "MONICA" : "MAX");
        Text(line, 40, 22, 4);
        std::snprintf(line, sizeof line, "DUNGEON %d  FLOOR %d", now.dungeon + 1, now.floor + 1);
        Text(line, 1200 - 6.0f * 3 * static_cast<float>(std::strlen(line)), 28, 3);

        const Box hp_box{40, 62, 1160, 44};
        Bar(hp_box, now.max_hp > 0 ? static_cast<float>(now.hp) / static_cast<float>(now.max_hp) : 0.0f, {0x3C, 0xC0, 0x4C});
        std::snprintf(line, sizeof line, "HP %d/%d", now.hp, now.max_hp);
        Text(line, hp_box.x + 14, hp_box.y + 11, 3);

        for (int i = 0; i < 2; i++) {
            const Snapshot::Weapon &weapon = now.weapon[i];
            const Box               box{40.0f + 590.0f * static_cast<float>(i), 120, 570, 84};
            Plate(box);
            if (!weapon.filled) {
                continue;
            }
            const bool  has_icon = Icon(weapon.item_no, box.x + 10, box.y + 10, 64);
            const float inner = box.x + (has_icon ? 88.0f : 14.0f);
            const float room = box.x + box.w - 12 - inner;
            std::snprintf(line, sizeof line, "%.*s", std::max(4, static_cast<int>(room / 12.0f)), weapon.name.c_str());
            Text(line, inner, box.y + 8, 2);
            const Box whp_bar{inner, box.y + 28, room, 22};
            Bar(whp_bar, weapon.whp_max > 0 ? static_cast<float>(weapon.whp) / static_cast<float>(weapon.whp_max) : 0.0f,
                {0xD8, 0x3A, 0x32});
            std::snprintf(line, sizeof line, "WHP %d/%d", weapon.whp, weapon.whp_max);
            Text(line, whp_bar.x + 8, whp_bar.y + 4, 2);
            const Box abs_bar{inner, box.y + 56, room, 20};
            Bar(abs_bar, weapon.abs_max > 0 ? static_cast<float>(weapon.abs) / static_cast<float>(weapon.abs_max) : 0.0f,
                {0x3E, 0x8C, 0xE6});
            std::snprintf(line, sizeof line, "ABS %d/%d", weapon.abs, weapon.abs_max);
            Text(line, abs_bar.x + 8, abs_bar.y + 3, 2);
        }
    }

    g_bag_size = static_cast<int>(now.bag.size());
    g_scroll = std::clamp(g_scroll, 0, MaxScroll());

    auto Cell = [&](const Box &box, const Snapshot::ActiveSlot &slot, Place place, float size) {
        const bool held = g_hit == Hit::Place && g_src.active == place.active && g_src.index == place.index;
        const bool selected = g_selected.active == place.active && g_selected.index == place.index;
        const bool chosen = place.active ? place.index == now.selected : selected;
        Rect(box, kPlate.r, kPlate.g, kPlate.b, held && g_dragging ? 90 : 170);
        const Rgb edge = chosen ? kGoldBright : kGoldDim;
        Frame(box, chosen ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
        if (!slot.filled || (held && g_dragging)) {
            return;
        }
        const float icon_size = box.h - 24.0f;
        const bool  has_icon = Icon(slot.item_no, box.x + 10, box.y + 12, icon_size);
        const float text_x = box.x + (has_icon ? icon_size + 22.0f : 12.0f);
        // The name wraps to the room beside the icon; characters are 6 font pixels wide.
        const int per_line = std::max(4, static_cast<int>((box.x + box.w - 8.0f - text_x) / (6.0f * size)));
        std::snprintf(line, sizeof line, "%.*s", per_line, slot.name.c_str());
        Text(line, text_x, box.y + 12, size);
        if (static_cast<int>(slot.name.size()) > per_line) {
            std::snprintf(line, sizeof line, "%.*s", per_line, slot.name.c_str() + per_line);
            Text(line, text_x, box.y + 12 + 9 * size + 4, size);
        }
        std::snprintf(line, sizeof line, "X%d", slot.count);
        Text(line, text_x, box.y + box.h - 12 - 7 * size, size);
    };

    for (int i = 0; i < 3; i++) {
        Cell(kSlot[i], now.active[i], {true, i}, 3);
        if (!CanAct()) {
            Rect(kSlot[i], 0, 0, 0, 110); // the character is busy (attacking...): taps wait
        }
    }
    for (int i = 0; i < g_bag_size; i++) {
        if (CellVisible(i)) {
            Cell(CellBox(i), now.bag[i], {false, i}, 2);
        }
    }
    // Scroll buttons.
    Plate(kScrollUp);
    Plate(kScrollDown);
    Text("UP", kScrollUp.x + 8, kScrollUp.y + 100, 3);
    Text("DN", kScrollDown.x + 8, kScrollDown.y + 100, 3);

    // The tapped bag item's name and description.
    Plate(kHelp);
    if (g_selected.index >= 0 && !g_selected.active && g_selected.index < g_bag_size && now.bag[g_selected.index].filled) {
        const Snapshot::ActiveSlot &picked = now.bag[g_selected.index];
        const bool                  has_icon = Icon(picked.item_no, kHelp.x + 16, kHelp.y + 16, 98);
        const float                 text_x = kHelp.x + (has_icon ? 130.0f : 20.0f);
        std::snprintf(line, sizeof line, "%.28s  X%d", picked.name.c_str(), picked.count);
        Text(line, text_x, kHelp.y + 12, 3);
        // The item's help text, wrapped to the room beside the icon (a font pixel is 2 design units, a character 6 of them).
        const int   per_line = static_cast<int>((kHelp.x + kHelp.w - 16.0f - text_x) / 12.0f);
        float       text_y = kHelp.y + 46;
        int         lines = 0;
        std::string rest = ItemHelp(picked.item_no);
        size_t      start = 0;
        while (start < rest.size() && lines < 3) {
            size_t end = rest.find('\n', start);
            if (end == std::string::npos) {
                end = rest.size();
            }
            std::string paragraph = rest.substr(start, end - start);
            start = end + 1;
            while (!paragraph.empty() && lines < 3) {
                size_t cut = std::min(paragraph.size(), static_cast<size_t>(per_line));
                if (cut < paragraph.size()) {
                    const size_t space = paragraph.rfind(' ', cut);
                    cut = space != std::string::npos && space > 0 ? space : cut;
                }
                std::snprintf(line, sizeof line, "%s", paragraph.substr(0, cut).c_str());
                Text(line, text_x, text_y, 2);
                text_y += 22;
                lines++;
                paragraph.erase(0, std::min(paragraph.size(), cut + (cut < paragraph.size() && paragraph[cut] == ' ' ? 1u : 0u)));
            }
        }
    }

    // The trash: drop an item here to throw it away (only what the item menu would let you throw away).
    {
        const bool over = g_dragging && kTrash.Contains(g_x, g_y);
        const bool allowed = g_dragging && g_hit == Hit::Place && CanDiscard(g_src);
        Rect(kTrash, over && allowed ? 0x70 : kPlate.r, kPlate.g, kPlate.b, 190);
        const Rgb edge = allowed ? Rgb{0xFF, 0x60, 0x50} : kGoldDim;
        Frame(kTrash, 3, edge.r, edge.g, edge.b);
        Text("TRASH", kTrash.x + 28, kTrash.y + 50, 3);
    }

    // The item being dragged follows the finger.
    if (g_dragging && g_hit == Hit::Place) {
        const Snapshot::ActiveSlot &slot = g_src.active ? now.active[g_src.index] : now.bag[g_src.index];
        const Box                   box{g_x - kCellW / 2, g_y - kCellH / 2, kCellW, kCellH};
        Rect(box, kPlate.r, kPlate.g, kPlate.b, 230);
        Frame(box, 3, kGoldBright.r, kGoldBright.g, kGoldBright.b);
        if (!Icon(slot.item_no, box.x + 10, box.y + 12, kCellH - 24.0f)) {
            std::snprintf(line, sizeof line, "%.15s", slot.name.c_str());
            Text(line, box.x + 12, box.y + 12, 2);
        }
    }
    if (!InPlay()) {
        // Paused, in a cutscene or loading: the panel waits, dimmed, and taps made now are not kept.
        Rect({0, 0, kWidth, kHeight}, 0, 0, 0, 150);
        Reset();
        std::lock_guard guard(g_touch_lock);
        g_touches.clear();
    }
    gfx::SetRenderTarget(before);
}

} // namespace thor
