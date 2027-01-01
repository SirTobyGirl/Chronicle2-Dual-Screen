#include "thor_panel.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "gamedata.hpp"
#include "gfx/gfx.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "online_hub.hpp"
#include "online_label.hpp"
#include "online_visitor.hpp"
#include "online_words.hpp"
#include "partner.hpp"
#include "platform/config.hpp"
#include "platform/datapacks.hpp"
#include "platform/face_buttons.hpp"
#include "platform/gpu_driver.hpp"
#include "platform/overlay.hpp"
#include "platform/save_sync.hpp"
#include "platform/thor_lights.hpp"
#include "platform/thor_settings.hpp"
#include "thor_bridge.hpp"
#include "thor_idea_hints.hpp"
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

// The bar along the foot of the lower screen, always there in play: the tabs on the left, the three active-item buttons
// on the right. A tab opens its page over the rest of the screen.
constexpr Box   kBar{0, 930, 1240, 150};
constexpr float kBarShare = 150.0f / 1080.0f;
constexpr Box   kSlot[3] = {
    {776,  940, 144, 130},
    {928,  940, 144, 130},
    {1080, 940, 144, 130},
};
constexpr int         kTabs = 7;
constexpr const char *kTabName[kTabs] = {"ITEMS", "MAP", "WEAPONS", "PARTY", "RIDEPOD", "INVENT", "SETTINGS"};
constexpr bool        kTabUsable[kTabs] = {true, true, true, true, false, true, true};
// The Ridepod tab is off the bar for now: it has nothing to show yet. The plan is for the lower screen to show the
// ridepod's information and controls once the Party tab has switched Max into it (docs/ANDROID_THOR.md).
constexpr bool kTabShown[kTabs] = {true, true, true, true, false, true, true};

constexpr int ShownTabCount() {
    int n = 0;
    for (const bool shown : kTabShown) {
        n += shown ? 1 : 0;
    }
    return n;
}

// The shown tabs share the bar left of the active-item buttons (x 16..768), 8 apart; a hidden tab has no box (it
// contains nothing). Page numbers stay the same whichever tabs are shown.
constexpr Box TabBox(int i) {
    if (!kTabShown[i]) {
        return {0, 0, 0, 0};
    }
    int slot = 0;
    for (int k = 0; k < i; k++) {
        slot += kTabShown[k] ? 1 : 0;
    }
    constexpr float kLeft = 16.0f, kRight = 768.0f, kGap = 8.0f;
    const float     pitch = (kRight - kLeft + kGap) / static_cast<float>(ShownTabCount());
    return {kLeft + pitch * static_cast<float>(slot), 940, pitch - kGap, 130};
}

constexpr int kPageItems = 0;
constexpr int kPageMap = 1;
constexpr int kPageWeapons = 2;
constexpr int kPageParty = 3;

// The Party tab's cards and switch buttons.
Box PartyCard(int c) { return {40, 30.0f + 450.0f * static_cast<float>(c), 1160, 420}; }

Box PartyFormBox(int c) { return {PartyCard(c).x + 470, PartyCard(c).y + 20, 320, 100}; }

Box PartySwitchBox(int c) { return {PartyCard(c).x + 810, PartyCard(c).y + 20, 330, 100}; }

int g_party_press = -1; // the switch button a finger went down on

constexpr int kPageInvent = 5;
constexpr int kPageSettings = 6;
constexpr int kPageChat = 7;     // the hub's; no tab of its own
constexpr int kPagePartners = 8; // the Party tab's in town, and behind a button of its page in a dungeon

// The three partners who are kept, and in town who could be one.
Box PartnerRow(int i) { return {40, 150.0f + (165.0f * static_cast<float>(i)), 1160, 150}; }

Box PartnerButton(int i) { return {PartnerRow(i).x + 860, PartnerRow(i).y + 25, 280, 100}; }

Box PartnerNear(int i) { return {40.0f + (590.0f * static_cast<float>(i % 2)), 710.0f + (105.0f * static_cast<float>(i / 2)), 570, 95}; }

constexpr Box         kPartnersOpen{255, 50, 240, 100}; // on Max's card, beside his name
constexpr Box         kPartnersBack{960, 40, 220, 80};
constexpr std::size_t kNearShown = 4;

std::vector<std::function<void()>> g_setting_jobs; // the Settings tab's changes, run by ProcessTick

// The items page: the bag grid, scrolled by rows with the two buttons beside it, the help text and the trash.
constexpr int   kColumns = 6; // the game's own item board: six across
constexpr int   kRows = 5;
constexpr float kCellW = 164.0f;
constexpr float kCellH = 106.0f;
constexpr float kGap = 6.0f;
constexpr float kGridX = 58.0f;
constexpr float kGridY = 232.0f;
constexpr Box   kGridPanel{30, 218, 1070, 582};
constexpr Box   kSlider{1120, kGridY, 80, kRows * (kCellH + kGap) - kGap}; // the scroll bar's track, beside the grid
constexpr Box   kHelp{40, 812, 940, 100};
constexpr Box   kTrash{1000, 812, 200, 100};
// The inventions page: two columns of ideas, scrolled by rows with a bar at the right edge.
constexpr int                    kIdeaRows = 9;
constexpr float                  kIdeaRowH = 76.0f;
constexpr Box                    kIdeaSlider{1160, 140, 50, kIdeaRows * kIdeaRowH - 8};
constexpr Box                    kIdeaFilter{880, 46, 300, 64};
bool                             g_hide_found = false;
std::vector<std::pair<Box, int>> g_idea_rows;       // each ideas row on screen with its idea, for taps
constexpr int                    kAlertId = 100000; // the alert banner's place in g_idea_rows and g_idea_popup
int                              g_idea_popup = -1; // the idea whose hint is open (kAlertId: the alerts), or -1
int                              g_idea_press = -1; // the idea a finger went down on
float                            g_idea_down_x = 0, g_idea_down_y = 0;
bool                             g_idea_filter_down = false;
int                              g_idea_scroll = 0; // rows scrolled
int                              g_idea_total = 0;  // rows the list has, set when it is drawn

int IdeaMaxScroll() { return std::max(0, g_idea_total - kIdeaRows); }

float IdeaThumbLength() {
    return std::max(70.0f, kIdeaSlider.h * static_cast<float>(kIdeaRows) / static_cast<float>(std::max(kIdeaRows, g_idea_total)));
}

void SetIdeaScroll(float y) {
    const float span = kIdeaSlider.h - IdeaThumbLength();
    if (span <= 0.0f || IdeaMaxScroll() <= 0) {
        return;
    }
    const float share = std::clamp((y - kIdeaSlider.y - IdeaThumbLength() / 2.0f) / span, 0.0f, 1.0f);
    g_idea_scroll = static_cast<int>(std::lround(share * static_cast<float>(IdeaMaxScroll())));
}
// What the lower screen shows: the top screen's picture carried on below it, with the bar and its pages over it, or nothing
// (a movie). A change waits until it has held for a moment, as the renderer remakes its raster for it.
enum class Mode {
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
constexpr double   kHeavyAboveMs = 22.0; // a display frame needing more GPU time than this (about 45 fps) is too heavy as it is
constexpr float    kDragStart = 14.0f;   // design units a finger must travel before a press becomes a drag

struct TouchEvent {
    int   action;
    float x, y;
    int   w, h;
};

gfx::TextureHandle g_panel = gfx::kNullTexture;
std::atomic<float> g_scale_x{1.0f}; // target pixels per design unit, as last drawn
std::atomic<float> g_scale_y{1.0f};

// The lower screen's shape. The Thor's own numbers until another screen says otherwise (SetPanelShape): a wider one gets
// a wider panel, with everything where it is on the Thor and the backgrounds carried on to both sides.
// The Thor's were measured from photos of a test picture across both screens (2026-12-25): the top screen is 132.8 mm wide, the
// lower 75.2, and 20.5 mm between the two pictures are hinge. In the top screen's pixels: 1087 x 947, 296 rows below it.
constexpr float       kThorShare = 75.2f / 132.8f; // how much of the top screen's width the lower spans
constexpr uint32_t    kThorRows = 947;
constexpr uint32_t    kThorHinge = 296;
std::atomic<float>    g_margin{0.0f};                // design units of panel to each side of the kWidth the pages use
std::atomic<uint32_t> g_hinge_rows{kThorHinge};      // rows between the two screens: the picture goes on behind the hinge
std::atomic<uint32_t> g_extension_rows{kThorRows};   // rows of the extended picture the lower screen shows, in top-screen pixels
std::atomic<float>    g_extension_width{kThorShare}; // and its width as a share of the top screen's

float PanelWidth() { return kWidth + g_margin.load() * 2.0f; }

// The panel's mapping with x = 0 at the pages' left edge.
gfx::LogicalMapping PanelMapping() {
    gfx::LogicalMapping m = gfx::GetLogicalMapping(g_panel);
    m.offset_x -= g_margin.load() * g_scale_x.load();
    return m;
}

std::atomic<bool> g_active{false}; // a second display is up (set from the Android UI thread)
// Never destroyed: the Android UI thread can still deliver a touch while the process is exiting.
std::mutex              &g_touch_lock = *new std::mutex;
std::vector<TouchEvent> &g_touches = *new std::vector<TouchEvent>;

// Touch state (the game thread's, from ProcessTick and DrawPanel).
enum class Hit {
    None,
    Tab,
    Place,
    Slider
};
int   g_page = -1;       // the open page (a tab index), or -1 for none
int   g_tab_src = -1;    // for Hit::Tab
Hit   g_hit = Hit::None; // what the finger went down on
Place g_src;             // for Hit::Place
bool  g_dragging = false;
float g_down_x = 0, g_down_y = 0;
float g_x = 0, g_y = 0; // the finger, in design units
Place g_selected{false, -1};
int   g_scroll = 0;    // first visible row
int   g_edge_held = 0; // frames a dragged item has waited at the grid's top or bottom edge
int   g_bag_size = 0;  // places in the bag, as last read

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

// The slider's thumb: its length is the share of the bag the grid shows, its place the scroll.
Box ThumbBox() {
    const int   total = std::max(kRows, (g_bag_size + kColumns - 1) / kColumns);
    const float length = std::max(80.0f, kSlider.h * static_cast<float>(kRows) / static_cast<float>(total));
    const int   most = MaxScroll();
    const float along = most > 0 ? (kSlider.h - length) * static_cast<float>(g_scroll) / static_cast<float>(most) : 0.0f;
    return {kSlider.x, kSlider.y + along, kSlider.w, length};
}

// A finger on the track puts the thumb's middle under it.
void SetScrollFromSlider(float y) {
    const float length = ThumbBox().h;
    const float span = kSlider.h - length;
    const int   most = MaxScroll();
    if (span <= 0.0f || most <= 0) {
        return;
    }
    const float share = std::clamp((y - kSlider.y - length / 2.0f) / span, 0.0f, 1.0f);
    g_scroll = static_cast<int>(std::lround(share * static_cast<float>(most)));
}

// The place under a point, or false.
bool PlaceAt(float x, float y, Place &out) {
    for (int i = 0; i < 3; i++) {
        if (kSlot[i].Contains(x, y)) {
            out = {true, i};
            return true;
        }
    }
    for (int i = 0; g_page == kPageItems && i < g_bag_size; i++) {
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
    const gfx::LogicalMapping m = PanelMapping();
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

// Where the finger went down and whether it is still down, so a button can show it is being pressed. A tap lights its button
// for a moment after the finger lifts too, so a quick tap is seen.
bool                                  g_finger = false;
float                                 g_finger_x = 0, g_finger_y = 0, g_finger_dx = 0, g_finger_dy = 0;
bool                                  g_finger_moved = false; // a drag, not a press
std::chrono::steady_clock::time_point g_finger_up;
float                                 g_up_x = 0, g_up_y = 0;
bool                                  g_up_was_tap = false;

bool Pressed(const Box &box) {
    if (g_finger) {
        return !g_finger_moved && box.Contains(g_finger_dx, g_finger_dy);
    }
    return g_up_was_tap && box.Contains(g_up_x, g_up_y) &&
           std::chrono::duration<float>(std::chrono::steady_clock::now() - g_finger_up).count() < 0.22f;
}

// A bright wash over a button under the finger.
void PressTint(const Box &box) {
    if (Pressed(box)) {
        Rect(box, 0xFF, 0xE6, 0x90, 110);
        Frame(box, 4, 0xFF, 0xFF, 0xFF);
    }
}

// Text at a design position; `size` is design units per font pixel.
void Text(const char *text, float x, float y, float size) {
    const gfx::LogicalMapping m = PanelMapping();
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const int                 pixel = std::max(1, static_cast<int>(std::lround(std::min(sx, sy) * size)));
    OverlayDrawText(text, m, pixel, static_cast<int>(x * sx), static_cast<int>(y * sy));
}

// The overlay's font: every character 7 font pixels wide, with 2 of backing round the line, which is 16 tall with it.
constexpr float kTextRows = 16.0f;

float TextWidth(const char *text, float size) { return (7.0f * static_cast<float>(std::strlen(text)) + 4.0f) * size; }

// The game's two icon sheets (256x768, 32x32 cells, 8 to a row), decoded from the user's data at first use and kept here:
// the dungeon loads them only for a moment to fill its status bar and then deletes them, so the game's own copies are gone
// by the time the panel draws. Sheet 0 (_0) holds items, 1 (_1) weapons and attachments.
gfx::TextureHandle g_sheet[2] = {gfx::kNullTexture, gfx::kNullTexture};
gfx::TextureHandle g_blue_sheet[2] = {gfx::kNullTexture, gfx::kNullTexture}; // the same pictures in shades of blue, for Spectrumized items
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
        // A tint over the picture would leave a green bag green, so the colours go first.
        for (size_t at = 0; at + 3 < rgba.size(); at += 4) {
            const int light = (rgba[at] * 77 + rgba[at + 1] * 150 + rgba[at + 2] * 29) >> 8;
            rgba[at] = static_cast<uint8_t>(light * 45 / 100);
            rgba[at + 1] = static_cast<uint8_t>(20 + light * 70 / 100);
            rgba[at + 2] = static_cast<uint8_t>(std::min(255, 70 + light));
        }
        const gfx::TextureHandle blue = gfx::CreateTexture(desc);
        if (blue != gfx::kNullTexture && gfx::UpdateTextureNow(blue, 0, 0, 0, width, height, rgba.data())) {
            g_blue_sheet[i] = blue;
        }
    }
}

// An item's icon from those sheets, drawn into a design-unit square. False when the sheet is missing or the item has none.
// A Spectrumized item (spectrum_of: the item it was made from) is drawn as that item, faded and in blue, as retail's
// menu shows synthspheres made by Spectrumizing (DrawOneItem's MENU_ICON_MODE_SPECTRUM) rather than as its own icon.
bool Icon(int item_no, float x, float y, float size, int spectrum_of = 0) {
    if (!g_sheets_tried) {
        LoadSheets();
    }
    const bool spectrum = spectrum_of > 0;
    if (spectrum) {
        item_no = spectrum_of;
    }
    const CDataCommon *common = GetCommonItemData(item_no);
    const int          icon = GetItemIconNo(item_no);
    if (common == nullptr || icon < 0 || common->icon_texture_no > 1) {
        return false;
    }
    // icon_texture_no 0 is the weapon sheet (_1) and 1 the item sheet (_0), as the menu names them (wepicon, itemicon).
    const gfx::TextureHandle handle = (spectrum ? g_blue_sheet : g_sheet)[1 - common->icon_texture_no];
    if (handle == gfx::kNullTexture) {
        return false;
    }
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const gfx::LogicalMapping m = PanelMapping();
    const float               u = static_cast<float>(icon % 8) * 32.0f + 1.0f; // the cell's 30x30 picture, inside its border
    const float               v = static_cast<float>(icon / 8) * 32.0f + 1.0f;
    const uint8_t             alpha = spectrum ? 0x68 : 0x80;
    auto                      V = [&](float px, float py, float tu, float tv) {
        return gfx::Vertex2D{
            (px * sx - m.offset_x) / m.scale_x, (py * sy - m.offset_y) / m.scale_y, 0.0f, tu, tv, {0x80, 0x80, 0x80, alpha}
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
        Rect({-g_margin.load(), 0, PanelWidth(), kHeight}, 0x4A, 0x2E, 0x1C);
        return;
    }
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const gfx::LogicalMapping m = PanelMapping();
    auto                      V = [&](float px, float py, float tu, float tv) {
        return gfx::Vertex2D{
            (px * sx - m.offset_x) / m.scale_x, (py * sy - m.offset_y) / m.scale_y, 0.0f, tu, tv, {0x80, 0x80, 0x80, 0x80}
        };
    };
    // One picture stretched over the whole panel.
    const float                      left = -g_margin.load();
    const float                      right = kWidth + g_margin.load();
    const std::vector<gfx::Vertex2D> quad = {V(left, 0, 0, 0), V(right, 0, 512, 0), V(right, kHeight, 512, 512), V(left, kHeight, 0, 512)};
    gfx::TextureBinding              binding;
    binding.texture = g_background;
    gfx::DrawState state;
    gfx::Draw2D(gfx::Primitive::Quads, quad, binding, state);
}

// Where the view's pixel lands in design units.
void ToDesign(const TouchEvent &event, float &x, float &y) {
    const float sx = g_scale_x.load();
    const float sy = g_scale_y.load();
    const float tw = PanelWidth() * sx;
    const float th = kHeight * sy;
    const float fit = std::min(static_cast<float>(event.w) / tw, static_cast<float>(event.h) / th);
    x = (event.x - (static_cast<float>(event.w) - tw * fit) / 2.0f) / fit / sx - g_margin.load();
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

void SetPanelShape(int width, int height, float share) {
    if (width <= 0 || height <= 0) {
        return;
    }
    constexpr float kThorAspect = kWidth / kHeight;
    const float     aspect = static_cast<float>(width) / static_cast<float>(height);
    const bool      thor = std::abs(aspect - kThorAspect) < 0.01f;
    // Unknown: as if the two screens' pixels were the same size, as they nearly are on these devices.
    const float shown = thor ? kThorShare : std::clamp(share > 0.0f ? share : static_cast<float>(width) / 1920.0f, 0.4f, 1.0f);
    g_margin.store(std::max(0.0f, std::round((kHeight * aspect - kWidth) / 2.0f)));
    // No more rows than the top screen has: the raster is this much taller for them.
    g_hinge_rows.store(thor ? kThorHinge : 0); // not known for other handhelds
    g_extension_rows.store(thor ? kThorRows : static_cast<uint32_t>(std::min(1080.0f, 1920.0f * shown / aspect)));
    g_extension_width.store(shown);
}

void PanelTouch(int action, float x, float y, int view_width, int view_height) {
    CT_LOG_DEBUG_LIMIT(std::chrono::milliseconds(200), Menu, "thor: touch {} at {:.0f},{:.0f} in {}x{}", action, x, y, view_width, view_height);
    std::lock_guard guard(g_touch_lock);
    if (g_touches.size() < 256) {
        g_touches.push_back({action, x, y, view_width, view_height});
    }
}

namespace {

// What a touch decided, for ProcessTick to do at the tick's safe point.
struct Action {
    enum class Kind {
        Use,
        Move,
        Discard,
        SetActive,    // from: the bag place
        RemoveActive, // from: the slot
        BuildUp,      // weapon, count = the option
        Fuse,         // weapon, sphere_bag
        Switch,       // to the other of Max and Monica
        Spectrumize   // sphere_bag holds the bag place of the item, count how many
    };
    Kind      kind;
    Place     from;
    Place     to;
    WeaponRef weapon;
    int       bag = -1;
    int       count = 0;
    int       waited = 0; // Switch: ticks it has waited for the character to be free
};

std::vector<Action> g_actions;
bool                g_monica_shown = false; // the Party tab draws Monica's card (she has joined)

int TabAt(float x, float y) {
    for (int i = 0; i < kTabs; i++) {
        if (TabBox(i).Contains(x, y)) {
            return i;
        }
    }
    return -1;
}

// ---- The weapons page ---------------------------------------------------------------------------------------------
// Left, a spindle of the character's weapons (swipe it to turn it); right, the synthspheres to drag onto a weapon, and below
// them what the bag holds, with what Spectrumizing can turn into a synthsphere bright.
constexpr float kSpindleX = 30.0f, kSpindleW = 480.0f;
constexpr float kSpindleY[5] = {81, 183, 325, 667, 809};
constexpr float kSpindleH[5] = {90, 130, 330, 130, 90};
constexpr float kSpinStep = 110.0f; // design units of swipe that turn the spindle by one weapon
constexpr float kListX = 560.0f, kCardW = 280.0f, kCardH = 84.0f, kListGap = 8.0f;
constexpr int   kListRows = 4;
constexpr float kSphereY = 84.0f, kSpectrumY = 494.0f;
constexpr float kListSliderX = 1140.0f, kListSliderW = 64.0f;
constexpr float kListH = kListRows * (kCardH + kListGap) - kListGap;
constexpr Box   kDialog{170, 250, 900, 440};
// Tapping the weapon at the spindle's centre opens its detail over the whole spindle: every stat against what the next weapon
// asks for, the weapons it can be built up into, and the button to do it.
constexpr Box kDetail{30, 81, 480, 820};

Box DetailBack() { return {kDetail.x + kDetail.w - 140, kDetail.y + 10, 128, 56}; }

Box DetailOption(int i) { return {kDetail.x + 16, kDetail.y + 532 + 58.0f * static_cast<float>(i), kDetail.w - 32, 52}; }

Box DetailBuild() { return {kDetail.x + 16, kDetail.y + 748, kDetail.w - 32, 62}; }

bool g_w_detail = false;
int  g_w_build = 0; // the build-up option being looked at

enum class WHit {
    None,
    Spindle,
    Sphere,
    Card,
    SphereSlider,
    SpectrumSlider,
    Dialog,
    Detail
};

enum class Dialog {
    None,
    Fuse,
    Blocked,
    Spectrum,
    Discard,
    BuildUp
};

WeaponsSnapshot g_ws;        // as last drawn
int             g_w_sel = 0; // the weapon at the spindle's centre
float           g_w_spin = 0;
int             g_sphere_first = 0; // first visible row of each list
int             g_spectrum_first = 0;
WHit            g_whit = WHit::None;
bool            g_w_active = false;
bool            g_w_drag = false;
int             g_w_src = -1; // sphere index or item index under the finger
float           g_w_down_x = 0, g_w_down_y = 0;

Dialog      g_dialog = Dialog::None;
WeaponRef   g_d_weapon;
int         g_d_bag = -1;
Place       g_d_place;
int         g_d_item_no = 0;
int         g_d_spectrum_of = 0;        // the item it was Spectrumized from, when it was
int         g_d_left = 0, g_d_cost = 0; // synthesis points the weapon has and the sphere uses
int         g_d_total = 0;              // how many of the item are in the stack (throwing away)
std::string g_d_name, g_d_name2;
std::string g_d_reason;
int16_t     g_d_delta[10] = {};
int         g_d_count = 1;
int         g_d_limit = 1;

constexpr const char *kParamName[10] = {"ATK", "DUR", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8"};

Box SpindleBox(int offset) { return {kSpindleX, kSpindleY[offset + 2], kSpindleW, kSpindleH[offset + 2]}; }

Box ListCell(float y0, int index, int first) {
    const int row = index / 2 - first;
    return {kListX + (index % 2) * (kCardW + kListGap), y0 + row * (kCardH + kListGap), kCardW, kCardH};
}

int ListAt(float y0, int first, int total, float x, float y) {
    for (int i = 0; i < total; i++) {
        const int row = i / 2 - first;
        if (row >= 0 && row < kListRows && ListCell(y0, i, first).Contains(x, y)) {
            return i;
        }
    }
    return -1;
}

int ListMaxFirst(int total) { return std::max(0, (total + 1) / 2 - kListRows); }

Box ListTrack(float y0) { return {kListSliderX, y0, kListSliderW, kListH}; }

Box ListThumb(float y0, int total, int first) {
    const Box   track = ListTrack(y0);
    const int   rows = std::max(kListRows, (total + 1) / 2);
    const float length = std::max(60.0f, track.h * static_cast<float>(kListRows) / static_cast<float>(rows));
    const int   most = ListMaxFirst(total);
    const float along = most > 0 ? (track.h - length) * static_cast<float>(first) / static_cast<float>(most) : 0.0f;
    return {track.x, track.y + along, track.w, length};
}

int ListFirstFromY(float y0, int total, int first, float y) {
    const Box   track = ListTrack(y0);
    const float length = ListThumb(y0, total, first).h;
    const float span = track.h - length;
    const int   most = ListMaxFirst(total);
    if (span <= 0.0f || most <= 0) {
        return 0;
    }
    return static_cast<int>(std::lround(std::clamp((y - track.y - length / 2.0f) / span, 0.0f, 1.0f) * static_cast<float>(most)));
}

int WeaponAt(float x, float y) {
    if (g_w_detail) {
        return g_w_sel < static_cast<int>(g_ws.weapons.size()) && kDetail.Contains(x, y) ? g_w_sel : -1;
    }
    for (int offset = -2; offset <= 2; offset++) {
        const int index = g_w_sel + offset;
        if (index >= 0 && index < static_cast<int>(g_ws.weapons.size()) && SpindleBox(offset).Contains(x, y)) {
            return index;
        }
    }
    return -1;
}

Box DialogButton(int which) { return {kDialog.x + 40.0f + which * 440.0f, kDialog.y + kDialog.h - 120.0f, 380, 90}; } // 0 left, 1 right

Box CountButton(int which) {
    constexpr float y = 250.0f + 190.0f;
    const float     x[3] = {360, 700, 780};
    const float     w[3] = {110, 110, 110};
    return {x[which], y, w[which], 80};
}

void CloseDialog() { g_dialog = Dialog::None; }

// The long-press menu of an item: what retail's item menu would offer on confirm.
bool                     g_menu_open = false;
Place                    g_menu_place;
std::string              g_menu_name;
int                      g_menu_item_no = 0;
int                      g_menu_spectrum_of = 0;
int                      g_menu_count = 0;
Box                      g_menu_box{0, 0, 0, 0};
std::vector<ItemCommand> g_menu;
constexpr float          kMenuRowH = 74.0f, kMenuW = 400.0f, kMenuHead = 70.0f;

Box MenuRow(int i) { return {g_menu_box.x + 10, g_menu_box.y + kMenuHead + kMenuRowH * static_cast<float>(i), g_menu_box.w - 20, kMenuRowH - 6}; }

void CloseMenu() { g_menu_open = false; }

// Opens the menu beside a bag cell (design box `cell`).
void OpenMenu(Place place, const Snapshot::ActiveSlot &slot, const Box &cell) {
    g_menu = ItemCommands(place);
    g_menu_place = place;
    g_menu_name = slot.name;
    g_menu_item_no = slot.item_no;
    g_menu_spectrum_of = slot.spectrum_of;
    g_menu_count = slot.count;
    const float rows = static_cast<float>(std::max<size_t>(1, g_menu.size()));
    const float h = kMenuHead + kMenuRowH * rows + 8.0f;
    float       x = std::clamp(cell.x + cell.w / 2 - kMenuW / 2, 20.0f, kWidth - kMenuW - 20.0f);
    float       y = cell.y + cell.h + 6.0f;
    if (y + h > kBar.y - 6.0f) {
        y = std::max(10.0f, cell.y - h - 6.0f);
    }
    g_menu_box = {x, y, kMenuW, h};
    g_menu_open = true;
    CT_LOG_INFO(Menu, "thor: item menu for {} with {} commands", slot.name, g_menu.size());
}

// A tap on a menu row.
void MenuTap(int row) {
    if (row < 0 || row >= static_cast<int>(g_menu.size()) || !g_menu[row].enabled) {
        return;
    }
    const ItemCommand command = g_menu[row];
    CloseMenu();
    Action action;
    action.from = g_menu_place;
    switch (command.id) {
        case ItemCommand::Use:
            action.kind = Action::Kind::Use;
            g_actions.push_back(action);
            break;
        case ItemCommand::SetActive:
            action.kind = Action::Kind::SetActive;
            g_actions.push_back(action);
            break;
        case ItemCommand::RemoveActive:
            action.kind = Action::Kind::RemoveActive;
            g_actions.push_back(action);
            break;
        case ItemCommand::Spectrumize:
            g_d_bag = g_menu_place.index;
            g_d_item_no = g_menu_item_no;
            g_d_spectrum_of = g_menu_spectrum_of;
            g_d_name = g_menu_name;
            g_d_limit = command.arg;
            g_d_count = 1;
            g_dialog = Dialog::Spectrum;
            break;
        case ItemCommand::Discard:
            g_d_place = g_menu_place;
            g_d_item_no = g_menu_item_no;
            g_d_spectrum_of = g_menu_spectrum_of;
            g_d_name = g_menu_name;
            g_d_total = g_menu_count;
            g_dialog = Dialog::Discard;
            break;
    }
}

// A tap or release in a dialog.
void DialogTap(float x, float y, bool live) {
    if (g_dialog == Dialog::Blocked) {
        if (DialogButton(1).Contains(x, y) || DialogButton(0).Contains(x, y)) {
            CloseDialog();
        }
        return;
    }
    if (DialogButton(0).Contains(x, y)) {
        CloseDialog();
        return;
    }
    if (g_dialog == Dialog::Spectrum && g_d_limit > 1) {
        if (CountButton(0).Contains(x, y)) {
            g_d_count = std::max(1, g_d_count - 1);
        } else if (CountButton(1).Contains(x, y)) {
            g_d_count = std::min(g_d_limit, g_d_count + 1);
        } else if (CountButton(2).Contains(x, y)) {
            g_d_count = g_d_limit;
        }
    }
    if (DialogButton(1).Contains(x, y) && live) {
        Action action;
        if (g_dialog == Dialog::BuildUp) {
            action.kind = Action::Kind::BuildUp;
            action.weapon = g_d_weapon;
            action.count = g_d_count;
        } else if (g_dialog == Dialog::Fuse) {
            action.kind = Action::Kind::Fuse;
            action.weapon = g_d_weapon;
            action.bag = g_d_bag;
        } else if (g_dialog == Dialog::Discard) {
            action.kind = Action::Kind::Discard;
            action.from = g_d_place;
        } else {
            action.kind = Action::Kind::Spectrumize;
            action.bag = g_d_bag;
            action.count = g_d_count;
        }
        g_actions.push_back(action);
        CloseDialog();
    }
}

// A touch on the weapons page. True when the page took it (it began on one of the page's own parts, or follows one that did),
// false when it is the bar's: a tab or a slot button, which the common code handles.
bool WeaponsTouch(int action, float x, float y, bool live) {
    const int sphere_total = static_cast<int>(g_ws.spheres.size());
    const int item_total = static_cast<int>(g_ws.items.size());
    if (action == 0) {
        if (TabAt(x, y) >= 0 || y >= kBar.y) {
            return false;
        }
        g_w_active = true;
        g_whit = WHit::None;
        g_w_drag = false;
        g_w_down_x = x;
        g_w_down_y = y;
        g_w_spin = 0;
        if (g_dialog != Dialog::None) {
            g_whit = WHit::Dialog;
        } else if (ListTrack(kSphereY).Contains(x, y)) {
            g_whit = WHit::SphereSlider;
            g_sphere_first = ListFirstFromY(kSphereY, sphere_total, g_sphere_first, y);
        } else if (ListTrack(kSpectrumY).Contains(x, y)) {
            g_whit = WHit::SpectrumSlider;
            g_spectrum_first = ListFirstFromY(kSpectrumY, item_total, g_spectrum_first, y);
        } else if (const int sphere = ListAt(kSphereY, g_sphere_first, sphere_total, x, y); sphere >= 0) {
            g_whit = WHit::Sphere;
            g_w_src = sphere;
        } else if (const int card = ListAt(kSpectrumY, g_spectrum_first, item_total, x, y); card >= 0) {
            g_whit = WHit::Card;
            g_w_src = card;
        } else if (g_w_detail && kDetail.Contains(x, y)) {
            g_whit = WHit::Detail;
        } else if (WeaponAt(x, y) >= 0 || (x < kSpindleX + kSpindleW + 20 && y > 60)) {
            g_whit = WHit::Spindle;
        }
        g_x = x;
        g_y = y;
        return true;
    }
    if (!g_w_active) {
        return false;
    }
    g_x = x;
    g_y = y;
    if (action == 2) {
        switch (g_whit) {
            case WHit::Spindle: {
                g_w_spin += y - g_w_down_y;
                g_w_down_y = y;
                while (g_w_spin >= kSpinStep && g_w_sel > 0) {
                    g_w_sel--;
                    g_w_spin -= kSpinStep;
                }
                while (g_w_spin <= -kSpinStep && g_w_sel + 1 < static_cast<int>(g_ws.weapons.size())) {
                    g_w_sel++;
                    g_w_spin += kSpinStep;
                }
                break;
            }
            case WHit::SphereSlider:
                g_sphere_first = ListFirstFromY(kSphereY, sphere_total, g_sphere_first, y);
                break;
            case WHit::SpectrumSlider:
                g_spectrum_first = ListFirstFromY(kSpectrumY, item_total, g_spectrum_first, y);
                break;
            case WHit::Sphere:
                if (!g_w_drag && std::hypot(x - g_w_down_x, y - g_w_down_y) > kDragStart) {
                    g_w_drag = true;
                }
                break;
            default:
                break;
        }
        return true;
    }
    // Lifted (1) or cancelled.
    if (action == 1) {
        switch (g_whit) {
            case WHit::Dialog:
                DialogTap(x, y, live);
                break;
            case WHit::Spindle:
                if (std::hypot(x - g_w_down_x, y - g_w_down_y) < kDragStart || std::fabs(g_w_spin) < kDragStart) {
                    const int index = WeaponAt(x, y);
                    if (index >= 0 && index == g_w_sel) {
                        g_w_detail = true; // a tap on the centre weapon opens its stats and build-up
                        g_w_build = 0;
                    } else if (index >= 0) {
                        g_w_sel = index; // a tap on a neighbour turns it to the centre
                    }
                }
                break;
            case WHit::Detail: {
                if (std::hypot(x - g_w_down_x, y - g_w_down_y) >= kDragStart || g_w_sel >= static_cast<int>(g_ws.weapons.size())) {
                    break;
                }
                const WeaponCard &card = g_ws.weapons[g_w_sel];
                if (DetailBack().Contains(x, y)) {
                    g_w_detail = false;
                    break;
                }
                for (int i = 0; i < static_cast<int>(card.builds.size()); i++) {
                    if (DetailOption(i).Contains(x, y)) {
                        g_w_build = i;
                    }
                }
                if (DetailBuild().Contains(x, y) && live && g_w_build < static_cast<int>(card.builds.size()) &&
                    card.builds[g_w_build].stats_ok && card.builds[g_w_build].monsters_ok) {
                    g_d_weapon = card.ref;
                    g_d_count = g_w_build;
                    g_d_name = card.name;
                    g_d_name2 = card.builds[g_w_build].name;
                    g_d_item_no = card.builds[g_w_build].item_no;
                    g_d_spectrum_of = 0;
                    g_dialog = Dialog::BuildUp;
                }
                break;
            }
            case WHit::Sphere:
                if (g_w_drag) {
                    const int weapon = WeaponAt(x, y);
                    if (weapon >= 0 && g_w_src >= 0 && g_w_src < sphere_total) {
                        g_d_weapon = g_ws.weapons[weapon].ref;
                        g_d_bag = g_ws.spheres[g_w_src].bag;
                        g_d_item_no = g_ws.spheres[g_w_src].item_no;
                        g_d_spectrum_of = g_ws.spheres[g_w_src].spectrum_of;
                        g_d_name = g_ws.spheres[g_w_src].name;
                        g_d_name2 = g_ws.weapons[weapon].name;
                        g_d_left = g_ws.weapons[weapon].points_left;
                        g_d_cost = g_ws.spheres[g_w_src].cost;
                        g_d_reason.clear();
                        g_dialog = PreviewFuse(g_d_weapon, g_d_bag, g_d_delta, g_d_reason) ? Dialog::Fuse : Dialog::Blocked;
                    }
                }
                break;
            case WHit::Card:
                if (!g_w_drag && g_w_src >= 0 && g_w_src < item_total && std::hypot(x - g_w_down_x, y - g_w_down_y) < kDragStart) {
                    const SpectrumCard &card = g_ws.items[g_w_src];
                    if (card.allowed) {
                        g_d_bag = card.bag;
                        g_d_item_no = card.item_no;
                        g_d_spectrum_of = 0;
                        g_d_name = card.name;
                        g_d_limit = card.limit;
                        g_d_count = 1;
                        g_dialog = Dialog::Spectrum;
                    }
                }
                break;
            default:
                break;
        }
    }
    g_w_active = false;
    g_whit = WHit::None;
    g_w_drag = false;
    return true;
}

// ---- The town view --------------------------------------------------------------------------------------------------
// Outside a dungeon the map page shows the shape of the town the player is in: the game's own floor and wall triangles seen
// from above at a tilt, the doors marked and the player at the middle. Drag to turn and tilt it; the buttons zoom.
// A dungeon page gives the top of the page to the medal strip, so the view starts lower there (g_view_dy).
float g_view_dy = 0.0f;

inline Box TownView() { return {20, 96 + g_view_dy, 1200, 810 - g_view_dy}; }

inline Box ZoomInBox() { return {1030, 110 + g_view_dy, 80, 70}; }

inline Box ZoomOutBox() { return {1120, 110 + g_view_dy, 80, 70}; }

inline Box ViewResetBox() { return {1030, 190 + g_view_dy, 170, 56}; }

constexpr Box kFlatToggle{1030, 846, 170, 56};

// The roof toggle takes the flat toggle's place in a town, and sits beside it in a dungeon.
inline Box RoofToggle() { return InDungeon() ? Box{850, 846, 170, 56} : Box{1030, 846, 170, 56}; }

bool g_map_flat = false;   // the dungeon map as the flat grid
bool g_roof_cut = true;    // a baked map: whatever is over the player's head is left out
bool g_view_baked = false; // the view on show is a baked map

float g_view_yaw = 0.0f;
float g_view_pitch = 1.0f; // from the horizontal; pi/2 looks straight down
float g_view_zoom = 2.0f;
float g_view_pan_x = 0.0f; // the view moved by two fingers, in design units
float g_view_pan_y = 0.0f;
float g_pinch_span = 0.0f; // two fingers are down: their distance apart, as last seen (0: not pinching)
float g_pinch_x = 0.0f, g_pinch_y = 0.0f;
bool  g_pinch_pan = false;
bool  g_npc_list = false;  // the roster of the area's townspeople is open over the map
bool  g_view_live = false; // the town view was drawn this frame, so it takes touches
bool  g_view_active = false;
bool  g_view_drag = false;
float g_view_x = 0, g_view_y = 0, g_view_down_x = 0, g_view_down_y = 0;

bool TownTouch(int action, float x, float y) {
    if (action == 0) {
        if (!g_view_live || TabAt(x, y) >= 0 || y >= kBar.y) {
            return false;
        }
        if (Box{790, 26, 420, 44}.Contains(x, y)) {
            g_npc_list = !g_npc_list;
            return true;
        }
        g_view_active = true;
        g_view_drag = false;
        g_view_x = g_view_down_x = x;
        g_view_y = g_view_down_y = y;
        return true;
    }
    if (!g_view_active) {
        return false;
    }
    if (action == 2) {
        if (std::hypot(x - g_view_down_x, y - g_view_down_y) > kDragStart) {
            g_view_drag = true;
        }
        if (g_view_drag && !ZoomInBox().Contains(g_view_down_x, g_view_down_y) && !ZoomOutBox().Contains(g_view_down_x, g_view_down_y) &&
            !ViewResetBox().Contains(g_view_down_x, g_view_down_y)) {
            g_view_yaw -= (x - g_view_x) * 0.006f;
            g_view_pitch = std::clamp(g_view_pitch + (y - g_view_y) * 0.004f, 0.35f, 1.5f);
        }
        g_view_x = x;
        g_view_y = y;
        return true;
    }
    if (action == 1 && !g_view_drag) {
        if (kFlatToggle.Contains(x, y) && kFlatToggle.Contains(g_view_down_x, g_view_down_y) && InDungeon()) {
            g_map_flat = !g_map_flat;
        } else if (RoofToggle().Contains(x, y) && RoofToggle().Contains(g_view_down_x, g_view_down_y) && g_view_baked) {
            g_roof_cut = !g_roof_cut;
        } else if (ZoomInBox().Contains(x, y)) {
            g_view_zoom = std::min(12.0f, g_view_zoom * 1.4f);
        } else if (ZoomOutBox().Contains(x, y)) {
            g_view_zoom = std::max(0.7f, g_view_zoom / 1.4f);
        } else if (ViewResetBox().Contains(x, y)) {
            g_view_yaw = 0.0f;
            g_view_pitch = 1.0f;
            g_view_zoom = 2.0f;
            g_view_pan_x = g_view_pan_y = 0.0f;
        }
    }
    g_view_active = false;
    g_view_drag = false;
    return true;
}

// The queued touches, turned into the bar's and the pages' own state at once (they change nothing in the game), and into
// actions for the game for ProcessTick. Called from the draw, so the tabs answer in a town or a menu too. items_live: the
// character is in play, so the items can be used and moved.
bool        SettingsTouch(int action, float x, float y);
extern bool g_setting_online, g_setting_groups, g_setting_who;

// In a town, where the bar's three item buttons are no use: Chat and how many are here while others can be, and the Ridepod's
// between them once Max has one, or the monster's for Monica. Without it Chat has that place too.
bool RideButton() { return online::RidepodOffer() != online::Ride::No; }

Box ChatBox() {
    Box box = kSlot[0];
    if (!RideButton()) {
        box.w = kSlot[1].x + kSlot[1].w - box.x;
    }
    return box;
}

Box PhraseBox(int i) { return {50.0f + 390.0f * static_cast<float>(i % 3), 170.0f + 185.0f * static_cast<float>(i / 3), 360, 160}; }

// Who is near in town and not kept yet.
std::vector<online::Person> PartnersNear() {
    std::vector<online::Person> people = online::People(kNearShown + partner::kKept);
    std::erase_if(people, [](const online::Person &who) {
        return std::ranges::any_of(partner::Cards(), [&](const partner::Card &card) { return card.who.name == who.name; });
    });
    if (people.size() > kNearShown) {
        people.resize(kNearShown);
    }
    return people;
}

bool HubTouch(int action, float x, float y) {
    static bool held = false; // the finger went down on one of these
    const bool  hub = online::InHub();
    const bool  ride = RideButton() && kSlot[1].Contains(x, y);
    const bool  bar = ride || (hub && (ChatBox().Contains(x, y) || kSlot[2].Contains(x, y)));
    if (action == 0) {
        held = bar || (g_page == kPageChat && TabAt(x, y) < 0);
        return held;
    }
    if (!held) {
        return false;
    }
    if (action != 1) {
        return true;
    }
    held = false;
    if (g_finger_moved) {
        return true;
    }
    if (hub && ChatBox().Contains(x, y)) {
        g_page = g_page == kPageChat ? -1 : kPageChat;
    } else if (ride) {
        online::ToggleRidepod();
        g_page = -1;
    } else if (hub && kSlot[2].Contains(x, y)) { // how many are here: the groups
        const bool open = g_page == kPageSettings && g_setting_groups;
        g_page = open ? -1 : kPageSettings;
        g_setting_online = g_setting_groups = !open;
        g_setting_who = false;
    } else if (g_page == kPageChat) {
        for (int i = 0; i < static_cast<int>(online::kEmotes.size()); i++) {
            if (PhraseBox(i).Contains(x, y)) {
                online::Say(i);
                g_page = -1; // back to the town, to see it said
            }
        }
    }
    return true;
}

// In town the Party tab is the partners' page; in a dungeon it has a button for it.
bool PartnersOpen() { return g_page == kPagePartners || (g_page == kPageParty && !InDungeon()); }

bool PartnersTouch(int action, float x, float y) {
    static bool held = false;
    if (action == 0) {
        held = TabAt(x, y) < 0 && y < kBar.y;
        return held;
    }
    if (!held) {
        return false;
    }
    if (action != 1) {
        return true;
    }
    held = false;
    const auto &cards = partner::Cards();
    if (InDungeon() && kPartnersBack.Contains(x, y)) {
        g_page = kPageParty;
        return true;
    }
    for (int i = 0; i < static_cast<int>(cards.size()); i++) {
        if (!PartnerButton(i).Contains(x, y)) {
            continue;
        }
        if (!InDungeon()) {
            partner::Drop(static_cast<std::size_t>(i));
        } else if (partner::Called() == i) {
            partner::SendBack();
        } else if (InPlay()) {
            partner::Call(static_cast<std::size_t>(i));
        }
        return true;
    }
    if (!InDungeon()) {
        const auto people = PartnersNear();
        for (int i = 0; i < static_cast<int>(people.size()); i++) {
            if (PartnerNear(i).Contains(x, y)) {
                partner::Keep(people[static_cast<std::size_t>(i)]);
                break;
            }
        }
    }
    return true;
}

void HandleTouches(const Snapshot &now, bool items_live) {
    std::vector<TouchEvent> events;
    {
        std::lock_guard guard(g_touch_lock);
        events.swap(g_touches);
    }
    for (const TouchEvent &event : events) {
        if (event.w <= 0 || event.h <= 0) {
            continue;
        }
        float x = 0, y = 0;
        ToDesign(event, x, y);
        // Two fingers on the map (from the Java side): 10 their distance apart (x), 11 their midpoint, 12 they lifted.
        if (event.action >= 10) {
            if (event.action == 10 && g_view_live) {
                if (g_pinch_span > 1.0f && event.x > 1.0f) {
                    g_view_zoom = std::clamp(g_view_zoom * event.x / g_pinch_span, 0.7f, 12.0f);
                }
                g_pinch_span = event.x;
            } else if (event.action == 11 && g_view_live) {
                if (g_pinch_pan) {
                    g_view_pan_x = std::clamp(g_view_pan_x + x - g_pinch_x, -1200.0f, 1200.0f);
                    g_view_pan_y = std::clamp(g_view_pan_y + y - g_pinch_y, -900.0f, 900.0f);
                }
                g_pinch_x = x, g_pinch_y = y, g_pinch_pan = true;
            } else if (event.action == 12) {
                g_pinch_span = 0.0f;
                g_pinch_pan = false;
            }
            continue;
        }
        if (event.action == 0) {
            g_finger = true;
            g_finger_moved = false;
            g_finger_dx = g_finger_x = x;
            g_finger_dy = g_finger_y = y;
        } else if (event.action == 2) {
            g_finger_x = x;
            g_finger_y = y;
            g_finger_moved = g_finger_moved || std::hypot(x - g_finger_dx, y - g_finger_dy) > kDragStart;
        } else {
            g_up_was_tap = event.action == 1 && !g_finger_moved;
            g_up_x = g_finger_dx;
            g_up_y = g_finger_dy;
            g_finger_up = std::chrono::steady_clock::now();
            g_finger = false;
        }
        if (g_dialog != Dialog::None && TabAt(x, y) < 0 && y < kBar.y) {
            if (event.action == 1) {
                DialogTap(x, y, items_live); // a dialog takes the touch (the tab buttons still work)
            }
            continue;
        }
        if (g_menu_open && TabAt(x, y) < 0 && y < kBar.y) {
            if (event.action == 1) {
                int hit = -1;
                for (int i = 0; i < static_cast<int>(g_menu.size()); i++) {
                    hit = MenuRow(i).Contains(x, y) ? i : hit;
                }
                if (hit >= 0) {
                    MenuTap(hit);
                } else if (!g_menu_box.Contains(x, y)) {
                    CloseMenu();
                }
            }
            continue;
        }
        if ((online::InHub() || RideButton()) && HubTouch(event.action, x, y)) {
            continue;
        }
        if (g_page == kPageSettings && SettingsTouch(event.action, x, y)) {
            continue;
        }
        if (g_page == kPageWeapons && WeaponsTouch(event.action, x, y, items_live)) {
            continue;
        }
        if (g_page == kPageMap && TownTouch(event.action, x, y)) {
            continue;
        }
        if (PartnersOpen() && PartnersTouch(event.action, x, y)) {
            continue;
        }
        if (g_page == kPageParty) {
            for (int c = 0; c < 2; c++) {
                if (c == 1 && !g_monica_shown) {
                    continue; // her card is not drawn before she joins
                }
                if (event.action == 0 && PartySwitchBox(c).Contains(x, y)) {
                    g_party_press = c;
                }
                if (event.action == 0 && PartyFormBox(c).Contains(x, y)) {
                    g_party_press = 2 + c;
                }
            }
            // A thumb always moves a little during a tap: moves keep the press (they used to cancel it, so only a
            // perfectly still tap switched). The lift decides, anywhere on the button.
            if (g_party_press != -1 && event.action == 2) {
                continue;
            }
            if (g_party_press != -1 && event.action != 0) {
                const bool form = g_party_press >= 2;
                const Box  hit = form ? PartyFormBox(g_party_press - 2) : PartySwitchBox(g_party_press);
                // One change at a time: a second tap while one waits would switch straight back.
                const bool pending = std::any_of(g_actions.begin(), g_actions.end(), [](const Action &a) { return a.kind == Action::Kind::Switch; });
                if (event.action == 1 && hit.Contains(x, y) && !pending) {
                    Action action{Action::Kind::Switch, {}, {}};
                    action.count = form ? 1 : 0;
                    g_actions.push_back(action);
                }
                g_party_press = -1;
                continue;
            }
            if (g_party_press != -1) {
                continue;
            }
            if (kPartnersOpen.Contains(x, y)) {
                if (event.action == 1 && !g_finger_moved) {
                    g_page = kPagePartners;
                }
                continue;
            }
        }
        if (g_page == kPageInvent) {
            if (g_idea_popup != -1 && TabAt(x, y) < 0) {
                if (event.action == 1) {
                    g_idea_popup = -1; // a tap anywhere closes the hint
                }
                continue;
            }
            if (g_idea_popup == -1 && event.action == 0 && !kIdeaFilter.Contains(x, y) && !kIdeaSlider.Contains(x, y)) {
                g_idea_press = -1;
                for (const auto &row : g_idea_rows) {
                    if (row.first.Contains(x, y)) {
                        g_idea_press = row.second;
                    }
                }
                if (g_idea_press != -1) {
                    g_idea_down_x = x;
                    g_idea_down_y = y;
                    continue;
                }
            }
            if (g_idea_press != -1 && event.action != 0) {
                if (event.action == 1) {
                    for (const auto &row : g_idea_rows) {
                        if (row.second == g_idea_press && row.first.Contains(x, y) && std::hypot(x - g_idea_down_x, y - g_idea_down_y) <= kDragStart) {
                            g_idea_popup = g_idea_press;
                            CT_LOG_INFO(Menu, "thor: hint of idea {} opened", g_idea_popup);
                        }
                    }
                    g_idea_press = -1;
                }
                continue;
            }
            if (event.action == 0 && kIdeaFilter.Contains(x, y)) {
                g_idea_filter_down = true;
                continue;
            }
            if (g_idea_filter_down) {
                if (event.action == 1) {
                    g_idea_filter_down = false;
                    if (kIdeaFilter.Contains(x, y)) {
                        g_hide_found = !g_hide_found;
                        g_idea_scroll = 0;
                    }
                }
                continue;
            }
        }
        g_x = x;
        g_y = y;
        if (event.action == 0) {
            Reset();
            Place     place;
            const int tab = TabAt(x, y);
            if (tab >= 0) {
                g_hit = Hit::Tab;
                g_tab_src = tab;
            } else if (g_page == kPageItems && kSlider.Contains(x, y)) {
                g_hit = Hit::Slider;
                SetScrollFromSlider(y);
            } else if (g_page == kPageInvent && kIdeaSlider.Contains(x, y)) {
                g_hit = Hit::Slider;
                SetIdeaScroll(y);
            } else if (items_live && PlaceAt(x, y, place)) {
                g_hit = Hit::Place;
                g_src = place;
                g_down_x = x;
                g_down_y = y;
            }
        } else if (event.action == 2) {
            if (g_hit == Hit::Slider) {
                if (g_page == kPageInvent) {
                    SetIdeaScroll(y);
                } else {
                    SetScrollFromSlider(y);
                }
            }
            if (g_hit == Hit::Place && !g_dragging && Filled(now, g_src) &&
                std::hypot(x - g_down_x, y - g_down_y) > kDragStart) {
                g_dragging = true;
            }
        } else if (event.action == 1) {
            if (g_hit == Hit::Tab) {
                if (TabBox(g_tab_src).Contains(x, y) && kTabUsable[g_tab_src]) {
                    g_page = g_page == g_tab_src || (g_page == kPagePartners && g_tab_src == kPageParty) ? -1 : g_tab_src; // the open page's tab closes it
                    CT_LOG_INFO(Menu, "thor: page {}", g_page < 0 ? "closed" : kTabName[g_page]);
                    g_selected = {false, -1};
                    g_idea_popup = g_idea_press = -1;
                    CloseDialog();
                    CloseMenu();
                    g_w_active = false;
                    g_w_detail = false;
                }
            } else if (g_hit == Hit::Slider) {
                // already followed the finger
            } else if (g_hit == Hit::Place) {
                Place target;
                if (g_dragging) {
                    if (g_page == kPageItems && kTrash.Contains(x, y)) {
                        g_actions.push_back({Action::Kind::Discard, g_src, {}});
                    } else if (PlaceAt(x, y, target)) {
                        g_actions.push_back({Action::Kind::Move, g_src, target});
                    }
                } else if (g_src.active) {
                    g_actions.push_back({Action::Kind::Use, g_src, {}}); // a tap on an active slot uses it
                } else {
                    g_selected = g_src; // a tap on a bag cell shows its name, and opens its menu
                    if (g_page == kPageItems && g_dialog == Dialog::None && Filled(now, g_src)) {
                        OpenMenu(g_src, now.bag[g_src.index], CellBox(g_src.index));
                    }
                }
            }
            Reset();
        } else {
            Reset();
        }
    }

    // An item held at the top or bottom edge of the grid scrolls it, a row every so often once it has rested there a moment.
    const bool edge_up = g_dragging && g_page == kPageItems && g_x < kSlider.x && g_y < kGridY + 36.0f && g_y >= kGridY - 60.0f;
    const bool edge_down = g_dragging && g_page == kPageItems && g_x < kTrash.x && g_y > kGridY + kRows * (kCellH + kGap) - 70.0f &&
                           g_y < kHelp.y + 20.0f;
    if (edge_up || edge_down) {
        g_edge_held++;
        if (g_edge_held >= 18 && (g_edge_held - 18) % 14 == 0) {
            g_scroll = std::clamp(g_scroll + (edge_down ? 1 : -1), 0, MaxScroll());
        }
    } else {
        g_edge_held = 0;
    }
}

} // namespace

// At the tick's safe point: what the touches decided, done through the bridge (which checks the game is ready for it).
void ProcessSettings() {
    std::vector<std::function<void()>> jobs;
    jobs.swap(g_setting_jobs);
    for (const auto &job : jobs) {
        job();
    }
}

void ProcessTick() {
    std::vector<Action> actions;
    actions.swap(g_actions);
    bool switched = false;
    for (const Action &action : actions) {
        switch (action.kind) {
            case Action::Kind::Use:
                UseItemAt(action.from);
                break;
            case Action::Kind::SetActive:
                SetActiveItem(action.from);
                break;
            case Action::Kind::RemoveActive:
                RemoveActiveItem(action.from);
                break;
            case Action::Kind::Move:
                MoveItem(action.from, action.to);
                break;
            case Action::Kind::Discard:
                DiscardItem(action.from);
                break;
            case Action::Kind::BuildUp:
                BuildUpWeapon(action.weapon, action.count);
                break;
            case Action::Kind::Fuse:
                FuseSphere(action.weapon, action.bag);
                break;
            case Action::Kind::Spectrumize:
                Spectrumize(action.bag, action.count);
                break;
            case Action::Kind::Switch: {
                if (switched) {
                    break; // one change per batch
                }
                // A tap while the character is busy (mid-swing, hit, the last change's effect) waits up to about
                // three quarters of a second for them to be free instead of being lost.
                const bool started = action.count == 1 ? ChangeForm() : SwitchCharacter();
                switched = switched || started;
                if (!started) {
                    constexpr int kSwitchWait = 45;
                    if (action.waited < kSwitchWait) {
                        Action again = action;
                        again.waited++;
                        g_actions.push_back(again);
                    } else {
                        CT_LOG_INFO(Menu, "thor: {} refused after waiting", action.count == 1 ? "form change" : "switch");
                    }
                }
                break;
            }
        }
    }
}

namespace {

bool g_covered = false; // a page has hidden the lower screen's part of the picture for a while

void ApplyExtension() {
    const uint32_t hinge = g_hinge_rows.load();
    gfx::SetCanvasExtension(g_mode_current == Mode::Extended && !g_covered ? hinge + g_extension_rows.load() : 0, g_extension_width.load(),
                            g_reduced > 0 ? kReducedHeights[g_reduced - 1] : 0, hinge);
}

// Under an open page nobody sees the picture's part below the top screen, almost half its pixels: it is not drawn. It comes
// back at once when the page closes; going waits a second, as the raster is remade each time.
void CoverExtension() {
    constexpr int kCoverTicks = 60;
    static int    held = 0;
    held = g_page >= 0 ? std::min(held + 1, kCoverTicks) : 0;
    if (const bool covered = held >= kCoverTicks; covered != g_covered) {
        g_covered = covered;
        ApplyExtension();
    }
}

const char *ModeName(Mode mode) {
    switch (mode) {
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
    if (static int windows = 0; windows < 5 && ++windows == 5) {
        thor_settings::StartedWell();
    }
    if (const int loop = GetNowLoopNo(); loop == LOOP_EDIT || loop == LOOP_DUNGEON) {
        thor_settings::Season();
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
                    stall ? " STALL" : "", GetNowLoopNo(), ModeName(g_mode_current), g_mode_current == Mode::Extended && !g_covered ? (g_reduced == 0 ? "2030" : g_reduced == 1 ? "1353 (capped)"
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

namespace {

// The bar shows where the game can be played or walked about in (a dungeon, a town); not on the title screen or a menu loop.
bool BarWanted() { return GetNowLoopNo() == LOOP_DUNGEON || GetNowLoopNo() == LOOP_EDIT; }

// One item in a bar button: its picture, count and the start of its name.
std::vector<std::string> Wrap(const std::string &text, size_t columns);

void DrawSlotButton(const Box &box, const Snapshot::ActiveSlot &slot, Place place, const Snapshot &now, bool dim) {
    char       line[64];
    const bool held = g_hit == Hit::Place && g_src.active == place.active && g_src.index == place.index;
    const bool chosen = place.index == now.selected;
    Rect(box, kPlate.r, kPlate.g, kPlate.b, held && g_dragging ? 90 : 190);
    if (!dim && !g_dragging) {
        PressTint(box);
    }
    const Rgb edge = chosen ? kGoldBright : kGoldDim;
    Frame(box, chosen ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
    if (slot.filled && !(held && g_dragging)) {
        const bool has_icon = Icon(slot.item_no, box.x + 8, box.y + 8, 64, slot.spectrum_of);
        std::snprintf(line, sizeof line, "X%d", slot.count);
        Text(line, box.x + (has_icon ? 80.0f : 12.0f), box.y + 28, 3);
        // Nine letters fit across the button.
        const std::vector<std::string> name = Wrap(slot.name, 9);
        float                          y = name.size() > 1 ? box.y + 70 : box.y + 84;
        for (size_t i = 0; i < std::min<size_t>(name.size(), 2); i++, y += 26) {
            std::snprintf(line, sizeof line, "%.9s", name[i].c_str());
            Text(line, box.x + 5, y, 2);
        }
    }
    if (dim) {
        Rect(box, 0, 0, 0, 110); // the character is busy (attacking...) or not in play: taps wait
    }
}

// The tab icons: flat shapes in the panel's gold, drawn from triangles so they need no art. Coordinates are in a
// 100-unit square the icon is fitted into.
struct Pen {
    float x0, y0, s;
    Rgb   c;
    Rgb   bg; // the tab behind, for holes and cut lines

    float X(float u) const { return x0 + u * s / 100.0f; }

    float Y(float v) const { return y0 + v * s / 100.0f; }

    // Unlike Rect's quads, these triangles take full-range colours (measured on the Thor: halved, they drew at half).
    void Tris(const std::vector<std::pair<float, float>> &pts, Rgb col) const {
        const float                sx = g_scale_x.load();
        const float                sy = g_scale_y.load();
        const gfx::LogicalMapping  m = PanelMapping();
        std::vector<gfx::Vertex2D> v;
        v.reserve(pts.size());
        for (const auto &[u, w] : pts) {
            v.push_back({
                (X(u) * sx - m.offset_x) / m.scale_x,
                (Y(w) * sy - m.offset_y) / m.scale_y,
                0.0f,
                0.0f,
                0.0f,
                {col.r, col.g, col.b, 0xFF}
            });
        }
        gfx::DrawState state;
        gfx::Draw2D(gfx::Primitive::Triangles, v, {}, state);
    }

    // A convex polygon, as a fan.
    void Poly(const std::vector<std::pair<float, float>> &pts, Rgb col) const {
        std::vector<std::pair<float, float>> t;
        for (std::size_t i = 1; i + 1 < pts.size(); i++) {
            t.insert(t.end(), {pts[0], pts[i], pts[i + 1]});
        }
        Tris(t, col);
    }

    void Box(float u, float v, float w, float h, Rgb col) const { Poly({
                                                                           {u,     v    },
                                                                           {u + w, v    },
                                                                           {u + w, v + h},
                                                                           {u,     v + h}
 },
                                                                       col); }

    void Seg(float u0, float v0, float u1, float v1, float width, Rgb col) const {
        const float len = std::max(0.001f, std::hypot(u1 - u0, v1 - v0));
        const float nx = -(v1 - v0) / len * width / 2.0f, ny = (u1 - u0) / len * width / 2.0f;
        Poly({
                 {u0 + nx, v0 + ny},
                 {u1 + nx, v1 + ny},
                 {u1 - nx, v1 - ny},
                 {u0 - nx, v0 - ny}
        },
             col);
    }

    void Disc(float u, float v, float r, Rgb col, float from = 0.0f, float to = 6.2832f) const {
        std::vector<std::pair<float, float>> pts{
            {u, v}
        };
        constexpr int kSteps = 28;
        for (int i = 0; i <= kSteps; i++) {
            const float a = from + (to - from) * static_cast<float>(i) / kSteps;
            pts.emplace_back(u + r * std::cos(a), v + r * std::sin(a));
        }
        Poly(pts, col);
    }

    void Ring(float u, float v, float r, float width, Rgb col, float from = 0.0f, float to = 6.2832f) const {
        constexpr int                        kSteps = 28;
        std::vector<std::pair<float, float>> t;
        for (int i = 0; i < kSteps; i++) {
            const float                   a0 = from + (to - from) * static_cast<float>(i) / kSteps;
            const float                   a1 = from + (to - from) * static_cast<float>(i + 1) / kSteps;
            const float                   ri = r - width, ro = r;
            const std::pair<float, float> p0{u + ri * std::cos(a0), v + ri * std::sin(a0)}, p1{u + ro * std::cos(a0), v + ro * std::sin(a0)},
                p2{u + ro * std::cos(a1), v + ro * std::sin(a1)}, p3{u + ri * std::cos(a1), v + ri * std::sin(a1)};
            t.insert(t.end(), {p0, p1, p2, p0, p2, p3});
        }
        Tris(t, col);
    }
};

constexpr Rgb kIconShade{0xA8, 0x80, 0x38};

void IconBackpack(const Pen &p) {
    p.Ring(50, 22, 13, 6, p.c, 3.1416f, 6.2832f); // the carry loop
    p.Box(18, 30, 64, 62, p.c);                   // the body, its top corners rounded
    p.Disc(30, 34, 12, p.c);
    p.Disc(70, 34, 12, p.c);
    p.Box(30, 22, 40, 12, p.c);
    p.Box(18, 30, 64, 6, p.bg); // the flap's edge
    p.Box(18, 36, 64, 56, p.c);
    p.Box(30, 58, 40, 26, kIconShade); // the front pocket
    p.Box(30, 58, 40, 4, p.bg);
    p.Box(46, 52, 8, 12, p.bg); // its buckle
    p.Box(48, 54, 4, 8, p.c);
}

void IconMap(const Pen &p) {
    // A map folded in three, the middle panel in shade, and a pin on it.
    p.Poly({
               {10, 24},
               {37, 16},
               {37, 80},
               {10, 88}
    },
           p.c);
    p.Poly({
               {37, 16},
               {63, 24},
               {63, 88},
               {37, 80}
    },
           kIconShade);
    p.Poly({
               {63, 24},
               {90, 16},
               {90, 80},
               {63, 88}
    },
           p.c);
    p.Seg(18, 70, 30, 56, 4, p.bg); // a dashed route
    p.Seg(44, 52, 56, 46, 4, p.bg);
    p.Disc(72, 38, 11, p.bg);
    p.Poly({
               {63, 42},
               {81, 42},
               {72, 60}
    },
           p.bg);
    p.Disc(72, 38, 7, kIconShade);
    p.Disc(72, 38, 3, p.bg);
}

void IconWeapons(const Pen &p) {
    // A sword, point up, and a gun beside it.
    p.Poly({
               {30, 6 },
               {37, 16},
               {37, 62},
               {23, 62},
               {23, 16}
    },
           p.c);                          // the blade
    p.Seg(30, 14, 30, 58, 2, kIconShade); // its fuller
    p.Box(12, 62, 36, 8, p.c);            // the cross-guard
    p.Box(26, 70, 8, 16, kIconShade);     // the grip
    p.Disc(30, 90, 6, p.c);               // the pommel
    p.Box(48, 36, 44, 12, p.c);           // the barrel and slide
    p.Box(88, 32, 4, 5, p.c);             // the sight
    p.Box(52, 48, 28, 6, kIconShade);
    p.Poly({
               {56, 52},
               {72, 52},
               {68, 84},
               {52, 84}
    },
           p.c);                              // the grip
    p.Ring(78, 56, 8, 3, p.c, 0.0f, 3.1416f); // the trigger guard
    p.Seg(76, 52, 74, 60, 3, p.c);            // the trigger
}

void IconPartyHat(const Pen &p) {
    p.Poly({
               {50, 12},
               {80, 86},
               {20, 86}
    },
           p.c); // the cone
    // Stripes across it, cut to the cone.
    p.Poly({
               {40.3f, 36},
               {59.7f, 36},
               {63.7f, 46},
               {36.3f, 46}
    },
           kIconShade);
    p.Poly({
               {32.3f, 56},
               {67.7f, 56},
               {71.7f, 66},
               {28.3f, 66}
    },
           kIconShade);
    p.Box(14, 84, 72, 8, kIconShade); // the brim
    p.Disc(50, 11, 9, p.c);           // the pompom
    p.Disc(50, 11, 4, kIconShade);
    p.Disc(14, 30, 4, p.c); // confetti
    p.Box(82, 26, 6, 6, p.c);
    p.Disc(88, 60, 3, p.c);
    p.Box(8, 58, 5, 5, p.c);
}

void IconCog(const Pen &p) {
    constexpr int kTeeth = 8;
    for (int i = 0; i < kTeeth; i++) {
        const float a = 6.2832f * static_cast<float>(i) / kTeeth;
        const float c = std::cos(a), s = std::sin(a), w = 9.0f;
        p.Poly({
                   {50 + 30 * c - w * s,        50 + 30 * s + w * c       },
                   {50 + 46 * c - w * 0.7f * s, 50 + 46 * s + w * 0.7f * c},
                   {50 + 46 * c + w * 0.7f * s, 50 + 46 * s - w * 0.7f * c},
                   {50 + 30 * c + w * s,        50 + 30 * s - w * c       }
        },
               p.c);
    }
    p.Disc(50, 50, 34, p.c);
    p.Ring(50, 50, 24, 4, kIconShade);
    p.Disc(50, 50, 13, p.bg);
}

void IconRobot(const Pen &p) {
    p.Seg(50, 8, 50, 22, 4, p.c); // the antenna
    p.Disc(50, 8, 6, p.c);
    p.Box(20, 22, 60, 44, p.c);        // the head
    p.Box(10, 34, 10, 20, kIconShade); // its ears
    p.Box(80, 34, 10, 20, kIconShade);
    p.Disc(37, 40, 8, p.bg); // the eyes
    p.Disc(63, 40, 8, p.bg);
    p.Disc(37, 40, 4, kGoldBright);
    p.Disc(63, 40, 4, kGoldBright);
    p.Box(34, 54, 32, 5, p.bg); // the mouth grille
    p.Box(40, 54, 3, 5, p.c);
    p.Box(48, 54, 3, 5, p.c);
    p.Box(56, 54, 3, 5, p.c);
    p.Box(42, 66, 16, 6, kIconShade); // the neck
    p.Poly({
               {24, 72},
               {76, 72},
               {84, 94},
               {16, 94}
    },
           p.c); // the shoulders
    p.Disc(50, 83, 6, kIconShade);
}

void IconMonster(const Pen &p) {
    p.Poly({
               {18, 6 },
               {46, 30},
               {24, 44}
    },
           p.c); // the horns
    p.Poly({
               {82, 6 },
               {76, 44},
               {54, 30}
    },
           p.c);
    p.Disc(50, 54, 34, p.c);
    p.Poly({
               {26, 42},
               {46, 52},
               {30, 58}
    },
           p.bg); // cross eyes
    p.Poly({
               {74, 42},
               {70, 58},
               {54, 52}
    },
           p.bg);
    p.Disc(36, 52, 3, kGoldBright);
    p.Disc(64, 52, 3, kGoldBright);
    p.Poly({
               {26, 66},
               {74, 66},
               {62, 80},
               {38, 80}
    },
           p.bg); // the mouth, and its fangs
    p.Poly({
               {34, 66},
               {44, 66},
               {39, 76}
    },
           p.c);
    p.Poly({
               {56, 66},
               {66, 66},
               {61, 76}
    },
           p.c);
}

void IconLightbulb(const Pen &p) {
    p.Disc(50, 40, 26, p.c); // the glass
    p.Poly({
               {32, 56},
               {68, 56},
               {62, 72},
               {38, 72}
    },
           p.c);
    p.Seg(44, 62, 47, 46, 3, kIconShade); // the filament
    p.Seg(56, 62, 53, 46, 3, kIconShade);
    p.Ring(50, 42, 6, 3, kIconShade, 3.1416f, 6.2832f);
    p.Box(38, 74, 24, 5, p.c); // the screw base
    p.Box(38, 81, 24, 5, p.c);
    p.Poly({
               {41, 88},
               {59, 88},
               {55, 94},
               {45, 94}
    },
           p.c);
    for (const float a : {-2.6f, -2.1f, -1.5708f, -1.05f, -0.55f}) { // its glow
        p.Seg(50 + 32 * std::cos(a), 40 + 32 * std::sin(a), 50 + 42 * std::cos(a), 40 + 42 * std::sin(a), 4, p.c);
    }
}

using IconFn = void (*)(const Pen &);
constexpr IconFn kTabIcon[kTabs] = {IconBackpack, IconMap, IconWeapons, IconPartyHat, IconRobot, IconLightbulb, IconCog};

void DrawButton(const Box &box, const char *label, bool enabled);

void IconSpeech(const Pen &p) {
    p.Box(12, 18, 76, 48, p.c); // the bubble
    p.Poly({
               {26, 64},
               {50, 64},
               {24, 88}
    },
           p.c);
    for (const float x : {32.0f, 50.0f, 68.0f}) {
        p.Disc(x, 42, 6, kIconShade);
    }
}

void DrawHubButtons() {
    const online::Status status = online::GetStatus();
    const bool           hub = online::InHub();
    const bool           ride = RideButton();
    for (int i = 0; i < 3; i++) {
        if (i == 1 ? !ride : !hub) {
            continue;
        }
        const Box  box = i == 0 ? ChatBox() : kSlot[i];
        const bool on = (i == 0 && g_page == kPageChat) || (i == 1 && online::Riding());
        Rect(box, on ? 0x5A : kPlate.r, on ? 0x3A : kPlate.g, on ? 0x1C : kPlate.b, 220);
        PressTint(box);
        const Rgb edge = on ? kGoldBright : kGoldDim;
        Frame(box, on ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
        const Rgb bg{kPlate.r, kPlate.g, kPlate.b};
        if (i == 0 && !ride) {
            IconSpeech({box.x + 14.0f, box.y + (box.h - 84.0f) / 2.0f, 84.0f, kGold, bg});
            Text("CHAT", box.x + 112.0f, box.y + (box.h / 2.0f) - 20.0f, 4);
        } else if (i < 2) {
            (i == 0 ? IconSpeech : online::AsMonster() ? IconMonster
                                                       : IconRobot)({box.x + (box.w - 84.0f) / 2.0f, box.y + (box.h - 84.0f) / 2.0f, 84.0f, kGold, bg});
            if (i == 1 && online::RidepodOffer() != online::Ride::Ready) {
                Rect(box, 0, 0, 0, 150); // not indoors, nor in a scene
            }
        } else {
            char line[16];
            std::snprintf(line, sizeof line, "%d / 8", status.here);
            Text(status.connected ? "HERE" : "JOINING", box.x + (status.connected ? 34.0f : 10.0f), box.y + 22, 2);
            Text(status.connected ? line : "...", box.x + 20, box.y + 62, 3);
        }
    }
}

void DrawChatPage() {
    const online::Status status = online::GetStatus();
    Plate({40, 30, 1160, 100});
    Text("CHAT", 70, 56, 5);
    if (!status.name.empty()) {
        const std::string line = "YOU ARE " + status.name;
        Text(line.c_str(), 700, 66, 2);
    }
    for (int i = 0; i < static_cast<int>(online::kEmotes.size()); i++) {
        DrawButton(PhraseBox(i), online::kEmotes[static_cast<size_t>(i)].words, status.connected);
    }
}

void DrawBar(const Snapshot &now) {
    Rect({-g_margin.load(), kBar.y, PanelWidth(), kBar.h}, 0x1C, 0x10, 0x08);
    Rect({-g_margin.load(), kBar.y, PanelWidth(), 4}, kGold.r, kGold.g, kGold.b);
    for (int i = 0; i < kTabs; i++) {
        if (!kTabShown[i]) {
            continue;
        }
        const Box  box = TabBox(i);
        const bool open = g_page == i || (i == kPageParty && g_page == kPagePartners);
        const bool pressed = g_hit == Hit::Tab && g_tab_src == i;
        Rect(box, open ? 0x5A : kPlate.r, open ? 0x3A : kPlate.g, open ? 0x1C : kPlate.b, pressed ? 120 : 220);
        if (kTabUsable[i]) {
            PressTint(box);
        }
        const Rgb edge = open ? kGoldBright : kGoldDim;
        Frame(box, open ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
        if (open) {
            // The open tab closes its page: say so where its icon was.
            // Size 3 text with its backing is 96 wide and starts 2 left of x (measured on the Thor).
            Text("HIDE", box.x + (box.w - 96.0f) / 2.0f + 2.0f, box.y + 41, 3);
        } else {
            const Rgb   bg{kPlate.r, kPlate.g, kPlate.b};
            const float size = 80.0f;
            kTabIcon[i]({box.x + (box.w - size) / 2.0f, box.y + (box.h - size) / 2.0f, size, kGold, bg});
        }
        if (!kTabUsable[i]) {
            Rect(box, 0, 0, 0, 150);
        }
    }
    if (online::InHub() || RideButton()) {
        DrawHubButtons();
    }
    if (online::InHub()) {
        return;
    }
    if (g_page == kPageChat) {
        g_page = -1; // the connection went while it was open
    }
    for (int i = 0; i < 3; i++) {
        if (i == 1 && RideButton()) {
            continue;
        }
        DrawSlotButton(kSlot[i], now.active[i], {true, i}, now, !CanAct());
    }
}

// The items page: what the old always-on board showed, above the bar. Its three active buttons are the bar's.
// A frame of dashes, as the game marks the item the cursor is on.
void DashedFrame(const Box &box, float t, uint8_t r, uint8_t g, uint8_t b) {
    constexpr float kDash = 14.0f, kSkip = 9.0f;
    for (float x = box.x; x < box.x + box.w; x += kDash + kSkip) {
        const float w = std::min(kDash, box.x + box.w - x);
        Rect({x, box.y, w, t}, r, g, b);
        Rect({x, box.y + box.h - t, w, t}, r, g, b);
    }
    for (float y = box.y; y < box.y + box.h; y += kDash + kSkip) {
        const float h = std::min(kDash, box.y + box.h - y);
        Rect({box.x, y, t, h}, r, g, b);
        Rect({box.x + box.w - t, y, t, h}, r, g, b);
    }
}

// The item menu: the item's name over its commands.
void DrawItemMenu(bool live) {
    if (!g_menu_open) {
        return;
    }
    Rect({-g_margin.load(), 0, PanelWidth(), kBar.y}, 0, 0, 0, 110);
    Plate(g_menu_box, kGoldBright, 245);
    char line[64];
    Icon(g_menu_item_no, g_menu_box.x + 14, g_menu_box.y + 8, 54, g_menu_spectrum_of);
    std::snprintf(line, sizeof line, "%.20s", g_menu_name.c_str());
    Text(line, g_menu_box.x + 80, g_menu_box.y + 24, 3);
    if (g_menu.empty()) {
        Text("NOTHING TO DO WITH THIS HERE", g_menu_box.x + 24, g_menu_box.y + kMenuHead + 22, 2);
    }
    for (int i = 0; i < static_cast<int>(g_menu.size()); i++) {
        const Box  row = MenuRow(i);
        const bool on = g_menu[i].enabled && live;
        Rect(row, kPlate.r, kPlate.g, kPlate.b, 230);
        if (on) {
            PressTint(row);
        }
        Frame(row, 3, on ? kGoldBright.r : kGoldDim.r, on ? kGoldBright.g : kGoldDim.g, on ? kGoldBright.b : kGoldDim.b);
        Text(g_menu[i].label.c_str(), row.x + 20, row.y + row.h / 2 - 10, 3);
        if (!on) {
            Rect(row, 0, 0, 0, 130);
        }
    }
}

void DrawItemsPage(const Snapshot &now) {
    char line[96];
    if (!now.valid) {
        Text("ITEMS CAN ONLY BE USED IN DUNGEONS", 40, 40, 3);
        return;
    }
    // The status band: the top screen's health gauge and weapon gauges, as the game's own status bar shows them.
    std::snprintf(line, sizeof line, "%s", now.character == USER_CHARA_MONICA || now.character == USER_CHARA_MONSTER ? "MONICA" : "MAX");
    Text(line, 40, 12, 3);                                                                // the lines are 48 tall with their backing: they end above the gauge
    std::snprintf(line, sizeof line, "DUNGEON %d  FLOOR %d", now.dungeon + 1, now.floor); // place 0 is the way in, not a floor
    Text(line, 1200 - TextWidth(line, 3), 14, 3);

    const Box hp_box{40, 62, 1160, 44};
    Bar(hp_box, now.max_hp > 0 ? static_cast<float>(now.hp) / static_cast<float>(now.max_hp) : 0.0f, {0x3C, 0xC0, 0x4C});
    std::snprintf(line, sizeof line, "HP %d/%d", now.hp, now.max_hp);
    Text(line, hp_box.x + 14, hp_box.y - 2, 3);

    for (int i = 0; i < 2; i++) {
        const Snapshot::Weapon &weapon = now.weapon[i];
        const Box               box{40.0f + 590.0f * static_cast<float>(i), 110, 570, 102};
        if (!weapon.filled) { // a monster has none
            continue;
        }
        Plate(box);
        const bool  has_icon = Icon(weapon.item_no, box.x + 10, box.y + 19, 64);
        const float inner = box.x + (has_icon ? 88.0f : 14.0f);
        const float room = box.x + box.w - 12 - inner;
        std::snprintf(line, sizeof line, "%.*s", std::max(4, static_cast<int>(room / 12.0f)), weapon.name.c_str());
        Text(line, inner, box.y + 2, 2);
        const Box whp_bar{inner, box.y + 35, room, 30};
        Bar(whp_bar, weapon.whp_max > 0 ? static_cast<float>(weapon.whp) / static_cast<float>(weapon.whp_max) : 0.0f,
            {0xD8, 0x3A, 0x32});
        std::snprintf(line, sizeof line, "WHP %d/%d", weapon.whp, weapon.whp_max);
        Text(line, whp_bar.x + 8, whp_bar.y - 1, 2);
        const Box abs_bar{inner, box.y + 68, room, 30};
        Bar(abs_bar, weapon.abs_max > 0 ? static_cast<float>(weapon.abs) / static_cast<float>(weapon.abs_max) : 0.0f,
            {0x3E, 0x8C, 0xE6});
        if (weapon.abs_max > 0) {
            std::snprintf(line, sizeof line, "ABS %d/%d", weapon.abs, weapon.abs_max);
        } else { // the Ridepod's are points to spend, without an end
            std::snprintf(line, sizeof line, "ABS %d", weapon.abs);
        }
        Text(line, abs_bar.x + 8, abs_bar.y - 1, 2);
    }

    g_bag_size = static_cast<int>(now.bag.size());
    g_scroll = std::clamp(g_scroll, 0, MaxScroll());
    // The item board as the game draws it: a gold-framed leather panel with the icons set straight on it and a count at each
    // icon's corner; the chosen one has a dashed frame round it.
    Rect(kGridPanel, 0x14, 0x0A, 0x04, 215);
    Frame(kGridPanel, 4, kGold.r, kGold.g, kGold.b);
    Frame({kGridPanel.x + 8, kGridPanel.y + 8, kGridPanel.w - 16, kGridPanel.h - 16}, 2, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    for (int c = 0; c < 4; c++) {
        Rect({kGridPanel.x - 4 + (c % 2) * (kGridPanel.w - 14), kGridPanel.y - 4 + (c / 2) * (kGridPanel.h - 14), 18, 18}, kGoldBright.r,
             kGoldBright.g, kGoldBright.b);
    }
    for (int i = 0; i < g_bag_size; i++) {
        if (!CellVisible(i)) {
            continue;
        }
        const Box                   box = CellBox(i);
        const Snapshot::ActiveSlot &slot = now.bag[i];
        const bool                  held = g_hit == Hit::Place && !g_src.active && g_src.index == i;
        const bool                  selected = !g_selected.active && g_selected.index == i;
        if (selected) {
            DashedFrame(box, 3.0f, 0xA8, 0xE8, 0xFF);
        }
        if (slot.filled && !g_menu_open) {
            PressTint(box);
        }
        if (!slot.filled || (held && g_dragging)) {
            continue;
        }
        const float icon_size = 88.0f;
        const Box   icon{box.x + (box.w - icon_size) / 2, box.y + (box.h - icon_size) / 2, icon_size, icon_size};
        if (!Icon(slot.item_no, icon.x, icon.y, icon_size, slot.spectrum_of)) {
            std::snprintf(line, sizeof line, "%.12s", slot.name.c_str());
            Text(line, box.x + 8, box.y + box.h / 2 - 8, 2);
        }
        if (slot.count > 1) {
            std::snprintf(line, sizeof line, "%d", slot.count);
            const float width = 12.0f * static_cast<float>(std::strlen(line));
            const float tx = icon.x + icon_size - width + 6;
            const float ty = icon.y + icon_size - 22;
            Text(line, tx + 2, ty + 2, 2);
            Text(line, tx, ty, 2);
        }
    }
    Rect(kSlider, kPlate.r, kPlate.g, kPlate.b, 170);
    Frame(kSlider, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    if (MaxScroll() > 0) {
        const Box  thumb = ThumbBox();
        const bool grabbed = g_hit == Hit::Slider;
        Rect({thumb.x + 6, thumb.y + 4, thumb.w - 12, thumb.h - 8}, kGoldBright.r, kGoldBright.g, kGoldBright.b, grabbed ? 255 : 200);
    }

    // The tapped bag item's name and a line or two of its help.
    Plate(kHelp);
    if (g_selected.index >= 0 && !g_selected.active && g_selected.index < g_bag_size && now.bag[g_selected.index].filled) {
        const Snapshot::ActiveSlot &picked = now.bag[g_selected.index];
        const bool                  has_icon = Icon(picked.item_no, kHelp.x + 14, kHelp.y + 18, 64, picked.spectrum_of);
        const float                 text_x = kHelp.x + (has_icon ? 92.0f : 20.0f);
        std::snprintf(line, sizeof line, "%.28s  X%d", picked.name.c_str(), picked.count);
        Text(line, text_x, kHelp.y + 10, 3);
        const int   per_line = static_cast<int>((kHelp.x + kHelp.w - 16.0f - text_x) / 12.0f);
        float       text_y = kHelp.y + 46;
        int         lines = 0;
        std::string rest = ItemHelp(picked.item_no);
        size_t      start = 0;
        while (start < rest.size() && lines < 2) {
            size_t end = rest.find('\n', start);
            if (end == std::string::npos) {
                end = rest.size();
            }
            std::string paragraph = rest.substr(start, end - start);
            start = end + 1;
            while (!paragraph.empty() && lines < 2) {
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
    } else {
        Text("TAP AN ITEM FOR ITS MENU", kHelp.x + 20, kHelp.y + 38, 3);
    }

    // The trash: drop an item here to throw it away (only what the item menu would let you throw away).
    const bool over = g_dragging && kTrash.Contains(g_x, g_y);
    const bool allowed = g_dragging && g_hit == Hit::Place && CanDiscard(g_src);
    Rect(kTrash, over && allowed ? 0x70 : kPlate.r, kPlate.g, kPlate.b, 190);
    const Rgb edge = allowed ? Rgb{0xFF, 0x60, 0x50} : kGoldDim;
    Frame(kTrash, 3, edge.r, edge.g, edge.b);
    Text("TRASH", kTrash.x + 54, kTrash.y + 38, 3);
}

void DrawButton(const Box &box, const char *label, bool enabled);

// Draws the town model into TownView(). All in design units, then through the same mapping as the rectangles.
// The community's list of the area's townspeople, over the map: the game's own characters carry no readable names, so these
// are listed rather than pinned. An area's rows are those whose area begins with the title's first word pair.
void DrawNpcRoster() {
    const std::string title = thor::AreaTitle();
    std::string       key = title;
    for (char &c : key) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    Plate({24, 100, 1190, 800}, kGoldDim, 230);
    float y = 112;
    for (const thor::NpcRow &row : thor::NpcRows()) {
        std::string area = row.area;
        for (char &c : area) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        const size_t      split = area.find(" - ");
        const std::string base = area.substr(0, split);
        if (key.empty() || area.find(key) == std::string::npos) {
            if (base != key) {
                continue;
            }
        }
        std::string line = std::string(row.name) + ": " + row.where;
        for (char &c : line) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        if (line.size() > 84) {
            line = line.substr(0, 81) + "...";
        }
        Rect({40, y + 4, 12, 12}, row.recruitable ? 0x70 : 0x90, row.recruitable ? 0xFF : 0x90, row.recruitable ? 0xFF : 0x90);
        Text(line.c_str(), 62, y, 2);
        y += 26;
        if (y > 870) {
            break;
        }
    }
    if (y == 112) {
        Text("NO LISTED PEOPLE FOR THIS AREA", 40, 120, 2);
    }
}

// The Spheda shot seen from the side, along the bottom of the map: height over distance from the ball, the aimed arc
// (the game's guide points) and the pin.
void DrawShotProfile(const SphedaSnapshot &spheda) {
    const Box strip{TownView().x + 12, TownView().y + TownView().h - 150, 820, 110};
    Rect(strip, kPlate.r, kPlate.g, kPlate.b, 215);
    Frame(strip, 2, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    Text("SHOT FROM THE SIDE", strip.x + 10, strip.y + 6, 2);
    // Points as (distance along the ground from the ball, height above it).
    std::vector<std::pair<float, float>> arc = {
        {0.0f, 0.0f}
    };
    float run = 0.0f;
    float last[3] = {spheda.ball[0], spheda.ball[1], spheda.ball[2]};
    for (int i = 0; i < spheda.aim_points; i++) {
        run += std::hypot(spheda.aim[i][0] - last[0], spheda.aim[i][2] - last[2]);
        arc.emplace_back(run, spheda.aim[i][1] - spheda.ball[1]);
        last[0] = spheda.aim[i][0], last[1] = spheda.aim[i][1], last[2] = spheda.aim[i][2];
    }
    const float pin_run = std::hypot(spheda.pin[0] - spheda.ball[0], spheda.pin[2] - spheda.ball[2]);
    const float pin_rise = spheda.pin[1] - spheda.ball[1];
    float       far = std::max(pin_run, run), low = std::min(0.0f, pin_rise), high = std::max(40.0f, pin_rise);
    for (const auto &p : arc) {
        low = std::min(low, p.second);
        high = std::max(high, p.second);
    }
    far = std::max(far, 1.0f);
    const float x0 = strip.x + 20, x1 = strip.x + strip.w - 30, y0 = strip.y + strip.h - 14, y1 = strip.y + 34;
    auto        X = [&](float d) { return x0 + (x1 - x0) * d / far; };
    auto        Y = [&](float h) { return y0 + (y1 - y0) * (h - low) / std::max(1.0f, high - low); };
    Rect({x0, Y(0.0f) - 1, x1 - x0, 2}, 0x80, 0x70, 0x50); // the ball's height
    for (size_t i = 0; i + 1 < arc.size(); i++) {
        const float ax = X(arc[i].first), ay = Y(arc[i].second), bx = X(arc[i + 1].first), by = Y(arc[i + 1].second);
        const int   steps = std::max(1, static_cast<int>(std::hypot(bx - ax, by - ay) / 6.0f));
        for (int s = 0; s <= steps; s++) {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            Rect({ax + (bx - ax) * t - 3, ay + (by - ay) * t - 3, 6, 6}, 0xFF, 0xE0, 0x30);
        }
    }
    Rect({X(0.0f) - 6, Y(0.0f) - 6, 12, 12}, 0xFF, 0xFF, 0xFF);        // the ball
    Rect({X(pin_run) - 2, Y(pin_rise) - 30, 4, 30}, 0xFF, 0x30, 0x30); // the pin
    Rect({X(pin_run) - 2, Y(pin_rise) - 30, 16, 10}, 0xFF, 0x30, 0x30);
    if (spheda.aim_points == 0) {
        Text("AIM A SHOT TO SEE ITS ARC", strip.x + 300, strip.y + 6, 2);
    }
}

void DrawTownView(const TownModel &town) {
    const float               sx = g_scale_x.load();
    const float               sy = g_scale_y.load();
    const gfx::LogicalMapping m = PanelMapping();
    auto                      Logical = [&](float x, float y, uint8_t r, uint8_t g, uint8_t b, float u = 0.0f, float v = 0.0f) {
        return gfx::Vertex2D{
            (x * sx - m.offset_x) / m.scale_x,
            (y * sy - m.offset_y) / m.scale_y,
            0.0f,
            u,
            v,
            {static_cast<uint8_t>(r / 2), static_cast<uint8_t>(g / 2), static_cast<uint8_t>(b / 2), 0x80}
        };
    };

    // A baked model draws from its pictures, each made into a texture (with its mip levels) the first time and when the
    // model changes.
    static std::vector<gfx::TextureHandle> pictures;
    static std::vector<bool>               translucent; // a black shadow picture: not drawn
    static const thor::mapbake::Baked     *pictures_for = nullptr;
    if (town.baked.get() != pictures_for) {
        for (gfx::TextureHandle old : pictures) {
            if (old != gfx::kNullTexture) {
                gfx::DestroyTexture(old);
            }
        }
        pictures.clear();
        translucent.clear();
        pictures_for = town.baked.get();
        if (town.baked) {
            for (const thor::mapbake::Texture &picture : town.baked->textures) {
                gfx::TextureHandle handle = gfx::kNullTexture;
                if (picture.width != 0) {
                    uint32_t levels = 1;
                    for (uint32_t size = std::max(picture.width, picture.height); size > 1 && levels < 8; size /= 2) {
                        levels++;
                    }
                    gfx::TextureDesc desc;
                    desc.width = desc.logical_width = picture.width;
                    desc.height = desc.logical_height = picture.height;
                    desc.mip_levels = levels;
                    handle = gfx::CreateTexture(desc);
                    if (handle != gfx::kNullTexture) {
                        std::vector<uint8_t> level = picture.rgba;
                        uint32_t             w = picture.width, h = picture.height;
                        for (uint32_t mip = 0; mip < levels; mip++) {
                            gfx::UpdateTextureNow(handle, mip, 0, 0, w, h, level.data());
                            const uint32_t       nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
                            std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4);
                            for (uint32_t y = 0; y < nh; y++) {
                                for (uint32_t x = 0; x < nw; x++) {
                                    const uint32_t x1 = std::min(w - 1, x * 2 + 1), y1 = std::min(h - 1, y * 2 + 1);
                                    for (int c = 0; c < 4; c++) {
                                        const uint32_t sum = level[(static_cast<size_t>(y * 2) * w + x * 2) * 4 + c] + level[(static_cast<size_t>(y * 2) * w + x1) * 4 + c] +
                                                             level[(static_cast<size_t>(y1) * w + x * 2) * 4 + c] + level[(static_cast<size_t>(y1) * w + x1) * 4 + c];
                                        next[(static_cast<size_t>(y) * nw + x) * 4 + c] = static_cast<uint8_t>(sum / 4);
                                    }
                                }
                            }
                            level.swap(next);
                            w = nw;
                            h = nh;
                        }
                    }
                }
                pictures.push_back(handle);
                // Pure black shadow pictures (soft blobs under things) would only darken a map; they are left out.
                uint64_t colour_sum = 0;
                for (size_t k = 0; k + 3 < picture.rgba.size(); k += 4) {
                    colour_sum += picture.rgba[k] + picture.rgba[k + 1] + picture.rgba[k + 2];
                }
                const bool partial = colour_sum / std::max<uint64_t>(1, picture.rgba.size() / 4) < 24;
                translucent.push_back(partial);
            }
        }
    }
    const bool textured = town.baked && !pictures.empty();

    Rect(TownView(), 0x10, 0x14, 0x18);

    // The camera: yaw about the vertical, a pitch from the horizontal, centred on the player.
    const float yaw = g_view_yaw;
    const float pitch = g_view_pitch;
    const float cy = std::cos(yaw), sny = std::sin(yaw);
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const float extent = std::max(1.0f, std::max(town.max[0] - town.min[0], town.max[2] - town.min[2]));
    const float scale = std::min(TownView().w, TownView().h) / extent * g_view_zoom;
    const float ox = TownView().x + TownView().w / 2 + g_view_pan_x;
    const float oy = TownView().y + TownView().h / 2 + g_view_pan_y;

    struct P {
        float x, y, depth;
        float u = 0, v = 0;
    };

    auto Project = [&](float wx, float wy, float wz) {
        const float dx = wx - town.player[0];
        const float dz = wz - town.player[2];
        const float rx = dx * cy - dz * sny;
        const float rz = dx * sny + dz * cy;
        const float dy = wy - town.player[1];
        return P{ox + scale * rx, oy + scale * (rz * sp - dy * cp), rz * cp + dy * sp};
    };

    // Depth range, to give each triangle a depth the renderer's depth buffer can compare (1 near, 0 far).
    float dmin = 1e30f, dmax = -1e30f;
    for (int c = 0; c < 8; c++) {
        const P p = Project((c & 1) ? town.max[0] : town.min[0], (c & 2) ? town.max[1] : town.min[1], (c & 4) ? town.max[2] : town.min[2]);
        dmin = std::min(dmin, p.depth);
        dmax = std::max(dmax, p.depth);
    }

    // Standing under a roof or a ceiling, the map leaves out everything from that height up, so the inside shows.
    float cut_y = 1e30f;
    g_view_baked = textured;
    if (textured && g_roof_cut && !town.building) {
        const float px = town.player[0], py = town.player[1], pz = town.player[2];
        for (const TownModel::Tri &t : town.tris) {
            const float cy3 = (t.v[1] + t.v[4] + t.v[7]) / 3.0f;
            if (cy3 < py + 60.0f / town.unit || cy3 >= cut_y) {
                continue;
            }
            // Is the player's spot, seen from above, inside this triangle?
            auto        Side = [&](int a, int b) { return (t.v[b * 3] - t.v[a * 3]) * (pz - t.v[a * 3 + 2]) - (t.v[b * 3 + 2] - t.v[a * 3 + 2]) * (px - t.v[a * 3]); };
            const float s0 = Side(0, 1), s1 = Side(1, 2), s2 = Side(2, 0);
            if ((s0 >= 0 && s1 >= 0 && s2 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0)) {
                cut_y = cy3;
            }
        }
    }

    // The model is drawn with the renderer's depth buffer: every triangle goes in as it comes, one draw for each picture, and
    // the nearest surface wins whatever the order (so nothing flickers as the view turns). The picture repeats where the
    // model's coordinates run past 1, and cut-out texels (leaves, railings) are dropped by the alpha test.
    const auto             ToLogicalX = [&](float x) { return (x * sx - m.offset_x) / m.scale_x; };
    const auto             ToLogicalY = [&](float y) { return (y * sy - m.offset_y) / m.scale_y; };
    const gfx::LogicalRect view{ToLogicalX(TownView().x), ToLogicalY(TownView().y), (TownView().w * sx) / m.scale_x, (TownView().h * sy) / m.scale_y};
    const uint8_t          no_colour[4] = {0, 0, 0, 0};
    gfx::Clear(false, no_colour, true, 0.0f, &view);

    const size_t                                   batches = pictures.size() + 1; // the last: faces with no picture
    static std::vector<std::vector<gfx::Vertex2D>> batch;
    batch.resize(batches);
    for (auto &entry : batch) {
        entry.clear();
    }
    float low = 1e30f, high = -1e30f;
    for (const TownModel::Tri &t : town.tris) {
        low = std::min(low, std::min(t.v[1], std::min(t.v[4], t.v[7])));
        high = std::max(high, std::max(t.v[1], std::max(t.v[4], t.v[7])));
    }
    const float x0 = TownView().x, x1 = TownView().x + TownView().w, y0 = TownView().y, y1 = TownView().y + TownView().h;
    const float span = std::max(1.0f, dmax - dmin);
    for (const TownModel::Tri &t : town.tris) {
        const P corner[3] = {Project(t.v[0], t.v[1], t.v[2]), Project(t.v[3], t.v[4], t.v[5]), Project(t.v[6], t.v[7], t.v[8])};
        if ((corner[0].x < x0 && corner[1].x < x0 && corner[2].x < x0) || (corner[0].x > x1 && corner[1].x > x1 && corner[2].x > x1) ||
            (corner[0].y < y0 && corner[1].y < y0 && corner[2].y < y0) || (corner[0].y > y1 && corner[1].y > y1 && corner[2].y > y1)) {
            continue;
        }
        if (cut_y < 1.0e29f && (t.v[1] + t.v[4] + t.v[7]) / 3.0f > town.player[1] + 60.0f / town.unit) {
            // Under a roof: the roof and ceiling faces over the player's head are left out; the walls stay.
            const float ax = t.v[3] - t.v[0], ay = t.v[4] - t.v[1], az = t.v[5] - t.v[2];
            const float bx = t.v[6] - t.v[0], by = t.v[7] - t.v[1], bz = t.v[8] - t.v[2];
            const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
            const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (length > 1.0e-6f && std::fabs(ny) / length > 0.25f) {
                continue;
            }
        }
        const bool  has_picture = textured && t.texture >= 0 && static_cast<size_t>(t.texture) < pictures.size() && pictures[static_cast<size_t>(t.texture)] != gfx::kNullTexture;
        const float height = high > low ? (std::min(t.v[1], std::min(t.v[4], t.v[7])) - low) / (high - low) : 0.0f;
        const float k = t.shade / 255.0f;
        const float lift = 0.75f + 0.5f * height; // higher ground a little lighter
        uint8_t     r, g, b;
        if (has_picture && !t.tinted) {
            r = g = b = t.shade;
        } else if (t.tinted) {
            r = static_cast<uint8_t>(t.rgb[0] * k);
            g = static_cast<uint8_t>(t.rgb[1] * k);
            b = static_cast<uint8_t>(t.rgb[2] * k);
        } else if (t.wall) {
            r = static_cast<uint8_t>(std::min(255.0f, 150.0f * k * lift));
            g = static_cast<uint8_t>(std::min(255.0f, 120.0f * k * lift));
            b = static_cast<uint8_t>(std::min(255.0f, 92.0f * k * lift));
        } else {
            r = static_cast<uint8_t>(std::min(255.0f, 74.0f * k * lift));
            g = static_cast<uint8_t>(std::min(255.0f, 142.0f * k * lift));
            b = static_cast<uint8_t>(std::min(255.0f, 116.0f * k * lift));
        }
        float texel_w = 1.0f, texel_h = 1.0f;
        if (has_picture) {
            const thor::mapbake::Texture &picture = town.baked->textures[static_cast<size_t>(t.texture)];
            texel_w = static_cast<float>(picture.width);
            texel_h = static_cast<float>(picture.height);
        }
        auto &out = batch[has_picture ? static_cast<size_t>(t.texture) : pictures.size()];
        for (int c = 0; c < 3; c++) {
            gfx::Vertex2D vertex = Logical(corner[c].x, corner[c].y, r, g, b, t.uv[c * 2] * texel_w, t.uv[c * 2 + 1] * texel_h);
            vertex.z = 0.02f + 0.96f * std::clamp((corner[c].depth - dmin) / span, 0.0f, 1.0f);
            if (!has_picture && !t.water) {
                vertex.z = std::max(0.001f, vertex.z - 0.006f); // plain faces sit just behind a picture at the same place
            }
            out.push_back(vertex);
        }
    }
    for (size_t index = 0; index < batches; index++) {
        if (batch[index].empty() || (index < pictures.size() && translucent[index])) {
            continue;
        }
        gfx::DrawState      state;
        gfx::TextureBinding binding;
        state.depth_test = gfx::DepthTest::GEqual;
        state.depth_write = true;
        state.scissor = true;
        state.scissor_rect = view;
        if (index < pictures.size()) {
            binding.texture = pictures[index];
            binding.wrap_u = binding.wrap_v = gfx::Wrap::Repeat;
            state.alpha_test = true;
            state.alpha_func = gfx::AlphaFunc::GEqual;
            state.alpha_ref = 0x20;
        }
        gfx::Draw2D(gfx::Primitive::Triangles, batch[index], binding, state);
    }

    // The names are placed once every marker is known: beside their own, clear of the other markers, of the player's arrow and of one
    // another. A name with no such place is left out; zooming in brings it back.
    struct Label {
        std::string name;
        Box         dot;
    };

    std::vector<Label> labels;
    std::vector<Box>   taken = {
        {ox - 20, oy - 20, 40, 40}
    };

    // The townspeople, where they are now: a cyan marker on a short pole.
    for (const TownModel::Mark &citizen : town.citizens) {
        const P foot = Project(citizen.x, citizen.y, citizen.z);
        P       top = Project(citizen.x, citizen.y + town.pole * 0.6f, citizen.z);
        top.y = std::clamp(top.y, TownView().y + 14, TownView().y + TownView().h - 14); // a tall pole stays inside the map
        if (!TownView().Contains(foot.x, foot.y)) {
            continue;
        }
        Rect({foot.x - 2, std::min(foot.y, top.y), 4, std::fabs(top.y - foot.y)}, 0x70, 0xFF, 0xFF);
        const Box dot{top.x - 11, top.y - 11, 22, 22};
        Rect(dot, 0x70, 0xFF, 0xFF);
        Frame(dot, 3, 0, 0, 0);
        taken.push_back(dot);
        if (!citizen.target.empty()) {
            std::string label = citizen.target;
            for (char &c : label) {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            labels.push_back({std::move(label), dot});
        }
    }

    // The doors and ladders, with a pole so they stand out over the roofs.
    static int blink = 0;
    blink = (blink + 1) % 50;
    for (const TownModel::Mark &mark : town.marks) {
        if (mark.kind == TownModel::Mark::Event) {
            continue;
        }
        const P foot = Project(mark.x, mark.y, mark.z);
        P       top = Project(mark.x, mark.y + town.pole, mark.z);
        top.y = std::clamp(top.y, TownView().y + 14, TownView().y + TownView().h - 14); // a tall pole stays inside the map
        const float size = mark.kind == TownModel::Mark::Door || mark.kind == TownModel::Mark::Ladder ? 22.0f : 18.0f;
        if (!TownView().Contains(foot.x, foot.y)) {
            continue;
        }
        Rgb colour = mark.kind == TownModel::Mark::Door ? Rgb{0xFF, 0x9A, 0x20} : Rgb{0x58, 0xA8, 0xFF};
        switch (mark.kind) {
            case TownModel::Mark::Monster:
                colour = {0xFF, 0x30, 0x30};
                break;
            case TownModel::Mark::Treasure:
                colour = {0xFF, 0xC0, 0x20};
                break;
            case TownModel::Mark::Circle:
                colour = {0xFF, 0xFF, 0x30};
                break;
            case TownModel::Mark::Geostone:
                colour = {0xFF, 0x40, 0xD8};
                break;
            case TownModel::Mark::Ball:
                colour = {0xFF, 0xFF, 0xFF};
                break;
            case TownModel::Mark::Pin:
                colour = {0xFF, 0x30, 0x30};
                break;
            default:
                break;
        }
        Rect({foot.x - 2, std::min(foot.y, top.y), 4, std::fabs(top.y - foot.y)}, colour.r, colour.g, colour.b);
        const Box diamond{top.x - size / 2, top.y - size / 2, size, size};
        Rect(diamond, colour.r, colour.g, colour.b, blink < 35 ? 255 : 170);
        Frame(diamond, 3, 0, 0, 0);
        taken.push_back(diamond);
        if (mark.kind == TownModel::Mark::Door || mark.kind == TownModel::Mark::Ball || mark.kind == TownModel::Mark::Pin) {
            const char *label = mark.kind == TownModel::Mark::Door ? "DOOR" : mark.kind == TownModel::Mark::Ball ? "BALL"
                                                                                                                 : "PIN";
            labels.push_back({label, diamond});
        }
    }
    for (const Label &label : labels) {
        const float w = TextWidth(label.name.c_str(), 2);
        const float h = kTextRows * 2;
        const float middle = label.dot.x + (label.dot.w - w) / 2;
        const Box   places[] = {
            {label.dot.x + label.dot.w + 6, label.dot.y - 2,               w, h},
            {label.dot.x - w - 6,           label.dot.y - 2,               w, h},
            {middle,                        label.dot.y - h - 4,           w, h},
            {middle,                        label.dot.y + label.dot.h + 4, w, h},
        };
        for (const Box &place : places) {
            const bool free = place.x > TownView().x && place.x + w < TownView().x + TownView().w &&
                              std::ranges::none_of(taken, [&place](const Box &other) { return place.x < other.x + other.w && other.x < place.x + place.w && place.y < other.y + other.h &&
                                                                                              other.y < place.y + place.h; });
            if (free) {
                Text(label.name.c_str(), place.x, place.y, 2);
                taken.push_back(place);
                break;
            }
        }
    }

    // A traced line (the Spheda shot's arc): dots along each stretch.
    for (size_t i = 0; i + 1 < town.path.size(); i++) {
        const auto &a = town.path[i];
        const auto &b = town.path[i + 1];
        const P     pa = Project(a[0], a[1], a[2]);
        const P     pb = Project(b[0], b[1], b[2]);
        const int   steps = std::max(1, static_cast<int>(std::hypot(pb.x - pa.x, pb.y - pa.y) / 9.0f));
        for (int s = 0; s <= steps; s++) {
            const float t = static_cast<float>(s) / static_cast<float>(steps);
            const float x = pa.x + (pb.x - pa.x) * t, y = pa.y + (pb.y - pa.y) * t;
            if (TownView().Contains(x, y)) {
                Rect({x - 4, y - 4, 8, 8}, 0xFF, 0xE0, 0x30);
            }
        }
    }

    // The player: an arrow along the way they face.
    const float fx = std::sin(town.heading), fz = std::cos(town.heading);
    const P     tip = Project(town.player[0] + fx * town.arrow, town.player[1], town.player[2] + fz * town.arrow);
    float       dx = tip.x - ox, dy = tip.y - oy;
    const float len = std::max(0.001f, std::hypot(dx, dy));
    dx /= len;
    dy /= len;
    const float                size = 30.0f;
    std::vector<gfx::Vertex2D> arrow = {Logical(ox + dx * size, oy + dy * size, 255, 255, 255),
                                        Logical(ox - dx * size * 0.6f - dy * size * 0.6f, oy - dy * size * 0.6f + dx * size * 0.6f, 255, 255, 255),
                                        Logical(ox - dx * size * 0.6f + dy * size * 0.6f, oy - dy * size * 0.6f - dx * size * 0.6f, 255, 255, 255)};
    gfx::DrawState             arrow_state;
    gfx::Draw2D(gfx::Primitive::Triangles, arrow, {}, arrow_state);

    Frame(TownView(), 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    // Controls.
    for (const auto &entry : {
             std::pair<Box, const char *>{ZoomInBox(),    "+"    },
             {ZoomOutBox(),   "-"    },
             {ViewResetBox(), "RESET"}
    }) {
        DrawButton(entry.first, entry.second, true);
    }
    Text("DRAG TO TURN", TownView().x + 14, TownView().y + TownView().h - 34, 2);
    if (textured) {
        DrawButton(RoofToggle(), g_roof_cut ? "ROOF CUT" : "ROOF ON", true);
    }
}

// The floor map, drawn from the automap grid: the cells the game's mini map has revealed, with their walls, the healing
// point, the ways in and out, and the player. Outside a dungeon, the area's name.
std::string Clock(float seconds) {
    const int whole = std::max(0, static_cast<int>(seconds));
    char      text[16];
    std::snprintf(text, sizeof text, "%d:%02d", whole / 60, whole % 60);
    return text;
}

// The floor's medal challenges, beside the floor's title: clear it in time, its one condition (green while it holds, red
// once broken) and how many enemies are left.
void DrawMedalStrip() {
    const MedalSnapshot medals = ReadMedals();
    if (!medals.valid) {
        return;
    }
    // A row of its own under the title, three cells across, with big text.
    constexpr float kCellW = 390.0f, kGap = 10.0f;
    float           x = 30.0f - (kCellW + kGap);
    auto            Cell = [&](const char *top, const char *bottom, Rgb colour, bool have) {
        x += kCellW + kGap;
        const Box box{x, 82, kCellW, 84};
        Plate(box);
        Text(top, box.x + 12, box.y + 6, 2);
        Text(bottom, box.x + 12, box.y + 30, 4);
        Rect({box.x + 4, box.y + box.h - 8, box.w - 8, 5}, colour.r, colour.g, colour.b);
        if (have) {
            Frame(box, 3, kGoldBright.r, kGoldBright.g, kGoldBright.b); // a medal already earned
        }
    };
    char text[48];
    if (medals.has_fast) {
        const bool        missed = medals.fast_left < 0.0f;
        const Rgb         colour = missed ? Rgb{0xE0, 0x3A, 0x32} : (medals.fast_left < 30.0f ? Rgb{0xE8, 0x9A, 0x30} : Rgb{0x4C, 0xB0, 0x50});
        const std::string bottom = missed ? "MISSED" : Clock(medals.fast_left);
        std::snprintf(text, sizeof text, "CLEAR IN %s", Clock(medals.fast_target).c_str());
        Cell(text, bottom.c_str(), colour, medals.fast_have);
    }
    if (medals.has_condition) {
        const Rgb         colour = medals.broken ? Rgb{0xE0, 0x3A, 0x32} : Rgb{0x4C, 0xB0, 0x50};
        const std::string bottom = medals.timed && !medals.broken ? Clock(medals.timed_left) : (medals.broken ? "BROKEN" : "ON TRACK");
        Cell(medals.condition.c_str(), bottom.c_str(), colour, medals.condition_have);
    }
    std::snprintf(text, sizeof text, "%d", medals.enemies);
    Cell("ENEMIES LEFT", medals.enemies > 0 ? text : "CLEARED", {0xE8, 0xE0, 0xC8}, false);
}

void DrawMapPage(const Snapshot &now) {
    char line[96];
    g_view_live = false;
    g_view_dy = now.valid ? 80.0f : 0.0f;
    if (now.valid) {
        std::snprintf(line, sizeof line, "DUNGEON %d  FLOOR %d", now.dungeon + 1, now.floor); // place 0 is the way in, not a floor
        Text(line, 40, 24, 4);
        DrawMedalStrip();
    }
    const MapSnapshot map = ReadMap();
    if (!map.valid) {
        if (now.valid) {
            Text("NO FLOOR MAP HERE", 40, 180, 3);
        } else {
            const TownModel &town = ReadTown();
            std::string      title = AreaTitle();
            if (title.empty()) {
                title = town.name.empty() ? "UNKNOWN" : town.name; // no game title for it: the map's file name
            }
            std::snprintf(line, sizeof line, "%.34s", title.c_str());
            Text("AREA", 40, 24, 4);
            Text(line, 260, title.size() > 18 ? 30 : 24, title.size() > 18 ? 3 : 4); // a long name must clear the citizens' count
            g_view_live = town.valid;
            if (town.valid) {
                DrawTownView(town);
            }
            if (town.valid) {
                char count[48];
                std::snprintf(count, sizeof count, "CITIZENS %d", static_cast<int>(town.citizens.size()));
                Rect({800, 36, 22, 22}, 0x70, 0xFF, 0xFF);
                Text(count, 830, 38, 2);
                Text(g_npc_list ? "TAP TO CLOSE" : "WHO IS HERE", 990, 38, 2);
                if (g_npc_list) {
                    DrawNpcRoster();
                }
            }
        }
        return;
    }
    {
        int seen = 0;
        int drawn = 0;
        for (const MapSnapshot::Cell &c : map.cells) {
            seen += c.seen ? 1 : 0;
            drawn += c.kind != MapSnapshot::Empty ? 1 : 0;
        }
        CT_LOG_DEBUG_LIMIT(std::chrono::seconds(2), Menu, "thor: map {}x{} cells, {} with parts, {} seen, {} symbols, player at {:.1f},{:.1f}", map.width, map.height, drawn, seen, map.symbols.size(), map.player_x, map.player_z);
    }
    const Box   area{30, 176, 1180, 734};
    const float cell = std::floor(std::min(area.w / static_cast<float>(map.width), area.h / static_cast<float>(map.height)));
    const float left = area.x + (area.w - cell * static_cast<float>(map.width)) / 2.0f;
    const float top = area.y + (area.h - cell * static_cast<float>(map.height)) / 2.0f;
    auto        Colour = [](MapSnapshot::Kind kind) {
        switch (kind) {
            case MapSnapshot::Corridor:
                return Rgb{0x9A, 0x82, 0x5A};
            case MapSnapshot::Door:
                return Rgb{0xC8, 0x48, 0x38};
            case MapSnapshot::Healing:
                return Rgb{0x44, 0xC8, 0x68};
            case MapSnapshot::Way:
                return Rgb{0x58, 0x98, 0xE8};
            default:
                return Rgb{0x7E, 0x5E, 0x36};
        }
    };
    g_view_live = true;
    const SphedaSnapshot spheda = ReadSpheda();
    if (spheda.active) {
        // A Spheda hole: the whole course in 3D, with the ball and the pin on poles, whatever has been explored.
        MapSnapshot course = map;
        course.dimmed_unseen = true;
        TownModel       model = ModelFromFloor(course);
        TownModel::Mark ball;
        ball.kind = TownModel::Mark::Ball;
        // The floor model is in cells (ModelFromFloor): world / cell size, plus half a cell across.
        const float cw = std::max(1.0f, map.cell_w), cd = std::max(1.0f, map.cell_d);
        ball.x = spheda.ball[0] / cw + 0.5f, ball.y = spheda.ball[1] / cw, ball.z = spheda.ball[2] / cd + 0.5f;
        TownModel::Mark pin = ball;
        pin.kind = TownModel::Mark::Pin;
        pin.x = spheda.pin[0] / cw + 0.5f, pin.y = spheda.pin[1] / cw, pin.z = spheda.pin[2] / cd + 0.5f;
        model.marks.push_back(pin);
        model.marks.push_back(ball);
        // The shot being aimed: from the ball along the game's guide points.
        if (spheda.aim_points > 0) {
            model.path.push_back({ball.x, ball.y, ball.z});
            for (int i = 0; i < spheda.aim_points; i++) {
                model.path.push_back({spheda.aim[i][0] / cw + 0.5f, spheda.aim[i][1] / cw, spheda.aim[i][2] / cd + 0.5f});
            }
        }
        DrawTownView(model);
        DrawShotProfile(spheda);
        char        line[96];
        const float dx = spheda.pin[0] - spheda.ball[0], dz = spheda.pin[2] - spheda.ball[2];
        std::snprintf(line, sizeof line, "SPHEDA  PAR %d  BALL TO PIN %d", spheda.par, static_cast<int>(std::hypot(dx, dz) / 10.0f));
        Rect({TownView().x + 12, TownView().y + 12, 560, 40}, kPlate.r, kPlate.g, kPlate.b, 220);
        Text(line, TownView().x + 22, TownView().y + 18, 3);
    } else if (!g_map_flat) {
        DrawTownView(ModelFromFloor(map));
    } else {
        for (int z = 0; z < map.height; z++) {
            for (int x = 0; x < map.width; x++) {
                const MapSnapshot::Cell &c = map.cells[static_cast<size_t>(z) * map.width + x];
                if (c.kind == MapSnapshot::Empty || c.hidden || (!c.seen && !map.dimmed_unseen)) {
                    continue;
                }
                const Box     box{left + cell * static_cast<float>(x), top + cell * static_cast<float>(z), cell, cell};
                const Rgb     colour = Colour(c.kind);
                const uint8_t alpha = c.seen ? 235 : 90;
                Rect(box, colour.r, colour.g, colour.b, alpha);
                const float t = std::max(2.0f, cell / 12.0f);
                const Rgb   wall = kGoldBright;
                if (c.walls & 1) {
                    Rect({box.x, box.y, t, box.h}, wall.r, wall.g, wall.b, alpha);
                }
                if (c.walls & 2) {
                    Rect({box.x, box.y, box.w, t}, wall.r, wall.g, wall.b, alpha);
                }
                if (c.walls & 4) {
                    Rect({box.x + box.w - t, box.y, t, box.h}, wall.r, wall.g, wall.b, alpha);
                }
                if (c.walls & 8) {
                    Rect({box.x, box.y + box.h - t, box.w, t}, wall.r, wall.g, wall.b, alpha);
                }
            }
        }
        // What the game's mini map would show: monsters, treasure boxes, the geostone, circles (all of them with the crystal).
        static int blink = 0;
        blink = (blink + 1) % 40;
        for (const MapSnapshot::Symbol &symbol : map.symbols) {
            if (symbol.kind == MapSnapshot::Symbol::MonsterBlink && blink >= 20) {
                continue;
            }
            const float size = std::max(12.0f, cell * 0.3f);
            const float sx = left + cell * (symbol.x + 0.5f);
            const float sz = top + cell * (symbol.z + 0.5f);
            const Box   dot{sx - size / 2, sz - size / 2, size, size};
            Rgb         colour{0xFF, 0x30, 0x30};
            switch (symbol.kind) {
                case MapSnapshot::Symbol::Treasure:
                    colour = {0xFF, 0xB0, 0x20};
                    break;
                case MapSnapshot::Symbol::Circle:
                    colour = {0xFF, 0xFF, 0x30};
                    break;
                case MapSnapshot::Symbol::Geostone:
                    colour = {0xFF, 0x40, 0xD8};
                    break;
                default:
                    break;
            }
            Rect(dot, colour.r, colour.g, colour.b, 255);
            Frame(dot, 2, 0, 0, 0);
        }
        // The player, a square that blinks, over the cell they stand in (a cell's centre is its whole number).
        const float px = left + cell * (map.player_x + 0.5f);
        const float pz = top + cell * (map.player_z + 0.5f);
        const float size = std::max(14.0f, cell * 0.6f);
        const Box   marker{px - size / 2, pz - size / 2, size, size};
        Rect(marker, 0xFF, 0xFF, 0xFF, blink < 28 ? 255 : 120);
        Frame(marker, 3, 0, 0, 0);
    }
    DrawButton(kFlatToggle, g_map_flat ? "3D" : "FLAT", true);

    // The key.
    const struct {
        MapSnapshot::Kind kind;
        const char       *name;
    } key[] = {
        {MapSnapshot::Corridor, "PATH"  },
        {MapSnapshot::Room,     "ROOM"  },
        {MapSnapshot::Door,     "DOOR"  },
        {MapSnapshot::Healing,  "HEAL"  },
        {MapSnapshot::Way,      "STAIRS"}
    };

    float key_x = 700;
    for (const auto &entry : key) {
        const Rgb colour = Colour(entry.kind);
        Rect({key_x, 36, 22, 22}, colour.r, colour.g, colour.b, 255);
        Text(entry.name, key_x + 30, 38, 2);
        key_x += 30 + 12.0f * static_cast<float>(std::strlen(entry.name)) + 22;
    }
}

// One weapon's card on the spindle. offset: how far from the centre (the centre shows everything, the rest a line).
void DrawWeaponCard(const WeaponCard &weapon, const Box &box, int offset, bool target) {
    const uint8_t fade = offset == 0 ? 220 : (std::abs(offset) == 1 ? 170 : 110);
    Rect(box, kPlate.r, kPlate.g, kPlate.b, fade);
    PressTint(box);
    const Rgb edge = target ? Rgb{0xFF, 0xFF, 0xFF} : (offset == 0 ? kGoldBright : kGoldDim);
    Frame(box, offset == 0 || target ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
    char        line[96];
    const float icon_size = offset == 0 ? 96.0f : (std::abs(offset) == 1 ? 76.0f : 56.0f);
    const bool  has_icon = Icon(weapon.item_no, box.x + 14, box.y + (offset == 0 ? 16 : (box.h - icon_size) / 2), icon_size);
    const float text_x = box.x + (has_icon ? icon_size + 30.0f : 16.0f);
    const int   per_line = std::max(6, static_cast<int>((box.x + box.w - 12 - text_x) / (offset == 0 ? 18.0f : 12.0f)));
    std::snprintf(line, sizeof line, "%.*s", per_line, weapon.name.c_str());
    Text(line, text_x, box.y + (offset == 0 ? 18 : box.h / 2 - 22), offset == 0 ? 3 : 2);
    std::snprintf(line, sizeof line, "LV %d%s", weapon.level, weapon.ref.equipped ? "  EQUIPPED" : "");
    Text(line, text_x, box.y + (offset == 0 ? 62 : box.h / 2 + 4), 2);
    if (offset != 0) {
        return;
    }
    const Box whp_bar{box.x + 16, box.y + 130, box.w - 32, 26};
    Bar(whp_bar, weapon.whp_max > 0 ? static_cast<float>(weapon.whp) / static_cast<float>(weapon.whp_max) : 0.0f, {0xD8, 0x3A, 0x32});
    std::snprintf(line, sizeof line, "WHP %d/%d", weapon.whp, weapon.whp_max);
    Text(line, whp_bar.x + 8, whp_bar.y + 6, 2);
    const Box abs_bar{box.x + 16, box.y + 164, box.w - 32, 24};
    Bar(abs_bar, weapon.abs_max > 0 ? static_cast<float>(weapon.abs) / static_cast<float>(weapon.abs_max) : 0.0f, {0x3E, 0x8C, 0xE6});
    std::snprintf(line, sizeof line, "ABS %d/%d", weapon.abs, weapon.abs_max);
    Text(line, abs_bar.x + 8, abs_bar.y + 5, 2);
    std::snprintf(line, sizeof line, "ATK %d   DUR %d", weapon.param[0], weapon.param[1]);
    Text(line, box.x + 16, box.y + 204, 3);
    std::snprintf(line, sizeof line, "SYNTH POINTS LEFT %d", weapon.points_left);
    Text(line, box.x + 16, box.y + 244, 3);
    float px = box.x + 16;
    float py = box.y + 286;
    for (int i = 2; i < 10; i++) {
        if (weapon.param[i] == 0) {
            continue;
        }
        std::snprintf(line, sizeof line, "%s %d", kParamName[i], weapon.param[i]);
        Text(line, px, py, 2);
        px += 96;
        if (px > box.x + box.w - 90) {
            px = box.x + 16;
            py += 22;
        }
    }
}

// How much each synthsphere, in the sorted list, closes the gap to the chosen build-up (negative: no build-up is being looked at).
std::vector<int>          g_gain;
std::vector<const char *> g_gain_stat;

// The build-up being worked towards: the open detail's chosen option, or null.
const BuildOption *Goal() {
    if (!g_w_detail || g_w_sel >= static_cast<int>(g_ws.weapons.size())) {
        return nullptr;
    }
    const WeaponCard &card = g_ws.weapons[g_w_sel];
    return g_w_build >= 0 && g_w_build < static_cast<int>(card.builds.size()) ? &card.builds[g_w_build] : nullptr;
}

// Puts the synthspheres that bring the weapon nearest the goal first. The tags show what each one gives.
void ArrangeSpheres() {
    g_gain.assign(g_ws.spheres.size(), -1);
    g_gain_stat.assign(g_ws.spheres.size(), "");
    const BuildOption *goal = Goal();
    if (goal == nullptr) {
        return;
    }
    const WeaponCard &card = g_ws.weapons[g_w_sel];

    struct Scored {
        SphereCard  sphere;
        int         gain;
        const char *stat;
    };

    std::vector<Scored> scored;
    for (const SphereCard &sphere : g_ws.spheres) {
        int         gain = 0, best = 0;
        const char *stat = "";
        for (int k = 0; k < 9; k++) {
            const int   index = k == 0 ? 0 : k + 1;
            const float short_by = std::ceil(goal->need[k] - card.have[k]);
            const int   give = short_by > 0.0f ? std::min(static_cast<int>(short_by), std::max(0, static_cast<int>(sphere.param[index]))) : 0;
            gain += give;
            if (give > best) {
                best = give;
                stat = kParamName[index];
            }
        }
        scored.push_back({sphere, gain, stat});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored &a, const Scored &b) { return a.gain > b.gain; });
    for (size_t i = 0; i < scored.size(); i++) {
        g_ws.spheres[i] = scored[i].sphere;
        g_gain[i] = scored[i].gain;
        g_gain_stat[i] = scored[i].stat;
    }
}

// The open weapon: its gauges, every stat against what the chosen build-up asks for, and the build-ups on offer.
void DrawWeaponDetail(const WeaponCard &weapon, bool live) {
    const Box &box = kDetail;
    Plate(box, kGoldBright, 235);
    char line[96];
    Icon(weapon.item_no, box.x + 14, box.y + 8, 76);
    std::snprintf(line, sizeof line, "%.14s", weapon.name.c_str());
    Text(line, box.x + 100, box.y + 14, 3);
    std::snprintf(line, sizeof line, "LV %d%s", weapon.level, weapon.ref.equipped ? "  EQUIPPED" : "");
    Text(line, box.x + 100, box.y + 52, 2);
    DrawButton(DetailBack(), "BACK", true);
    const Box whp{box.x + 16, box.y + 100, box.w - 32, 24};
    Bar(whp, weapon.whp_max > 0 ? static_cast<float>(weapon.whp) / static_cast<float>(weapon.whp_max) : 0.0f, {0xD8, 0x3A, 0x32});
    std::snprintf(line, sizeof line, "WHP %d/%d", weapon.whp, weapon.whp_max);
    Text(line, whp.x + 8, whp.y + 4, 2);
    const Box abs_bar{box.x + 16, box.y + 130, box.w - 32, 24};
    Bar(abs_bar, weapon.abs_max > 0 ? static_cast<float>(weapon.abs) / static_cast<float>(weapon.abs_max) : 0.0f, {0x3E, 0x8C, 0xE6});
    std::snprintf(line, sizeof line, "ABS %d/%d", weapon.abs, weapon.abs_max);
    Text(line, abs_bar.x + 8, abs_bar.y + 4, 2);
    std::snprintf(line, sizeof line, "SYNTH POINTS LEFT %d", weapon.points_left);
    Text(line, box.x + 16, box.y + 168, 3);

    const BuildOption *goal = Goal();
    Text(goal != nullptr ? "STAT   HAVE / NEEDED" : "STAT   HAVE", box.x + 16, box.y + 208, 2);
    float row_y = box.y + 232;
    for (int k = 0; k < 9; k++) {
        const float have = weapon.have[k];
        const float need = goal != nullptr ? goal->need[k] : 0.0f;
        if (have < 0.5f && need < 0.5f) {
            continue;
        }
        const bool met = have >= need;
        const Box  bar{box.x + 16, row_y, box.w - 32, 24};
        Bar(bar, need > 0.0f ? have / need : 1.0f, met ? Rgb{0x4C, 0xB0, 0x50} : Rgb{0xE0, 0x8A, 0x2A});
        const char *name = kParamName[k == 0 ? 0 : k + 1];
        if (goal != nullptr && need > 0.0f) {
            std::snprintf(line, sizeof line, "%s  %d / %d%s", name, static_cast<int>(have), static_cast<int>(std::ceil(need)), met ? "" : "  LOW");
        } else {
            std::snprintf(line, sizeof line, "%s  %d", name, static_cast<int>(have));
        }
        Text(line, bar.x + 8, bar.y + 4, 2);
        row_y += 28;
    }
    if (weapon.builds.empty()) {
        Text("THIS WEAPON HAS NO BUILD UP", box.x + 16, box.y + 540, 2);
        return;
    }
    Text("BUILD UP INTO", box.x + 16, box.y + 506, 2);
    for (int i = 0; i < static_cast<int>(weapon.builds.size()); i++) {
        const BuildOption &option = weapon.builds[i];
        const Box          row = DetailOption(i);
        Rect(row, kPlate.r, kPlate.g, kPlate.b, 230);
        PressTint(row);
        const Rgb edge = i == g_w_build ? kGoldBright : kGoldDim;
        Frame(row, i == g_w_build ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
        std::snprintf(line, sizeof line, "%.17s", option.name.c_str());
        Text(line, row.x + 12, row.y + 16, 3);
        const bool  ready = option.stats_ok && option.monsters_ok;
        const char *state = ready ? "READY" : (!option.stats_ok ? "STATS" : "ENEMIES");
        Text(state, row.x + row.w - 12.0f * static_cast<float>(std::strlen(state)) - 12, row.y + 18, 2);
    }
    const BuildOption &chosen = weapon.builds[std::clamp(g_w_build, 0, static_cast<int>(weapon.builds.size()) - 1)];
    // Where that weapon leads in turn, so a dead end is seen before it is taken.
    if (chosen.leads.empty()) {
        Text("NOTHING BEYOND THIS ONE", box.x + 16, box.y + 704, 2);
    } else {
        Text("THEN", box.x + 16, box.y + 700, 2);
        for (int i = 0; i < static_cast<int>(chosen.leads.size()) && i < 3; i++) {
            std::snprintf(line, sizeof line, "%.34s", chosen.leads[static_cast<size_t>(i)].c_str());
            Text(line, box.x + 84, box.y + 686 + 20.0f * static_cast<float>(i), 2);
        }
    }
    DrawButton(DetailBuild(), chosen.stats_ok && chosen.monsters_ok ? "BUILD UP" : (chosen.stats_ok ? "DEFEAT ITS ENEMIES FIRST" : "STATS TOO LOW"),
               live && chosen.stats_ok && chosen.monsters_ok);
}

constexpr float kCharW = 14.0f; // one character of size 2 text on the cards

// short_of_points: the sphere costs more synthesis points than the weapon has left, so its cost is struck out.
void DrawSphereCard(const SphereCard &sphere, const Box &box, bool lifted, bool short_of_points, int gain = -1, const char *stat = "") {
    Rect(box, kPlate.r, kPlate.g, kPlate.b, lifted ? 90 : 170);
    if (!lifted) {
        PressTint(box);
    }
    const Rgb edge = sphere.newest ? kGoldBright : kGoldDim;
    Frame(box, sphere.newest ? 4.0f : 3.0f, edge.r, edge.g, edge.b);
    if (lifted) {
        return;
    }
    char        line[64];
    const bool  has_icon = Icon(sphere.item_no, box.x + 8, box.y + 10, 64, sphere.spectrum_of);
    const float text_x = box.x + (has_icon ? 82.0f : 12.0f);
    const int   per_line = std::max(4, static_cast<int>((box.x + box.w - 8 - text_x) / kCharW));
    std::snprintf(line, sizeof line, "%.*s", per_line, sphere.name.c_str());
    Text(line, text_x, box.y + 12, 2);
    const int cost_chars = std::snprintf(line, sizeof line, "PTS %d", sphere.cost);
    std::snprintf(line + cost_chars, sizeof line - static_cast<size_t>(cost_chars), "  ATK %d", sphere.param[0]);
    Text(line, text_x, box.y + 38, 2);
    if (short_of_points) {
        Rect({text_x + 2, box.y + 50, kCharW * static_cast<float>(cost_chars) + 4, 5}, 0xFF, 0x30, 0x20);
    }
    if (gain > 0) {
        std::snprintf(line, sizeof line, "HELPS +%d %s", gain, stat);
        Text(line, text_x, box.y + 60, 2);
    } else if (sphere.newest) {
        Text("NEW", text_x, box.y + 60, 2);
    }
    if (gain == 0) {
        Rect(box, 0, 0, 0, 110); // it does nothing towards the chosen build-up
    }
}

void DrawSpectrumCard(const SpectrumCard &card, const Box &box) {
    Rect(box, kPlate.r, kPlate.g, kPlate.b, 170);
    if (card.allowed) {
        PressTint(box);
    }
    Frame(box, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    char                           line[64];
    const bool                     has_icon = Icon(card.item_no, box.x + 8, box.y + 10, 64);
    const float                    text_x = box.x + (has_icon ? 82.0f : 12.0f);
    const int                      per_line = std::max(4, static_cast<int>((box.x + box.w - 8 - text_x) / kCharW));
    const std::vector<std::string> name = Wrap(card.name, static_cast<size_t>(per_line));
    for (size_t i = 0; i < std::min<size_t>(name.size(), 2); i++) {
        std::snprintf(line, sizeof line, "%.*s", per_line, name[i].c_str());
        Text(line, text_x, box.y + 6 + 26.0f * static_cast<float>(i), 2);
    }
    std::snprintf(line, sizeof line, "X%d", card.count);
    Text(line, text_x, box.y + 60, 2);
    if (!card.allowed) {
        Rect(box, 0, 0, 0, 150); // it cannot be turned into a synthsphere
    }
}

void DrawListSlider(float y0, int total, int first) {
    const Box track = ListTrack(y0);
    Rect(track, kPlate.r, kPlate.g, kPlate.b, 170);
    Frame(track, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    if (ListMaxFirst(total) > 0) {
        const Box thumb = ListThumb(y0, total, first);
        Rect({thumb.x + 6, thumb.y + 4, thumb.w - 12, thumb.h - 8}, kGoldBright.r, kGoldBright.g, kGoldBright.b, 200);
    }
}

void DrawButton(const Box &box, const char *label, bool enabled) {
    Rect(box, kPlate.r, kPlate.g, kPlate.b, 230);
    if (enabled) {
        PressTint(box);
    }
    const Rgb edge = enabled ? kGoldBright : kGoldDim;
    Frame(box, 3, edge.r, edge.g, edge.b);
    Text(label, box.x + (box.w - TextWidth(label, 3)) / 2, box.y + (box.h - kTextRows * 3) / 2, 3);
    if (!enabled) {
        Rect(box, 0, 0, 0, 120);
    }
}

void DrawWeaponsPage(const Snapshot &now, bool live) {
    g_ws = ReadWeapons();
    if (!g_ws.valid) {
        Text("WEAPONS CAN ONLY BE CHANGED IN DUNGEONS", 40, 40, 3);
        return;
    }
    const int weapons = static_cast<int>(g_ws.weapons.size());
    g_w_sel = std::clamp(g_w_sel, 0, std::max(0, weapons - 1));
    g_sphere_first = std::clamp(g_sphere_first, 0, ListMaxFirst(static_cast<int>(g_ws.spheres.size())));
    g_spectrum_first = std::clamp(g_spectrum_first, 0, ListMaxFirst(static_cast<int>(g_ws.items.size())));

    if (g_w_detail && g_w_sel >= weapons) {
        g_w_detail = false;
    }
    ArrangeSpheres();
    char line[64];
    std::snprintf(line, sizeof line, "%s'S WEAPONS", g_ws.character == USER_CHARA_MONICA || g_ws.character == USER_CHARA_MONSTER ? "MONICA" : "MAX");
    Text(line, 40, 28, 4);
    if (weapons == 0) {
        Text(g_ws.character == USER_CHARA_MONSTER ? "A MONSTER HAS NO WEAPONS" : now.character == USER_CHARA_ROBO ? "NONE IN THE RIDEPOD"
                                                                                                                  : "NO WEAPONS",
             60, 120, 2);
    }
    const bool dragging_sphere = g_w_drag && g_whit == WHit::Sphere;
    const int  over = dragging_sphere ? WeaponAt(g_x, g_y) : -1;
    if (g_w_detail) {
        DrawWeaponDetail(g_ws.weapons[g_w_sel], live);
    }
    for (int offset = -2; offset <= 2 && !g_w_detail; offset++) {
        const int index = g_w_sel + offset;
        if (index >= 0 && index < weapons) {
            DrawWeaponCard(g_ws.weapons[index], SpindleBox(offset), offset, index == over);
        }
    }

    if (const BuildOption *goal = Goal()) {
        std::snprintf(line, sizeof line, "BEST FOR %.16s FIRST", goal->name.c_str());
        Text(line, kListX, 44, 3);
    } else {
        Text("SYNTHSPHERES", kListX, 44, 3);
    }
    const int spheres = static_cast<int>(g_ws.spheres.size());
    // Against the weapon in the middle, or the one a sphere is being dragged over.
    const int  points_of = over >= 0 && over < weapons ? over : g_w_sel;
    const auto short_of_points = [&](const SphereCard &sphere) {
        return points_of < weapons && sphere.cost > g_ws.weapons[points_of].points_left;
    };
    if (spheres == 0) {
        Text("NONE YET - SPECTRUMIZE AN ITEM BELOW", kListX, kSphereY + 20, 2);
    }
    for (int i = 0; i < spheres; i++) {
        const int row = i / 2 - g_sphere_first;
        if (row < 0 || row >= kListRows) {
            continue;
        }
        DrawSphereCard(g_ws.spheres[i], ListCell(kSphereY, i, g_sphere_first), dragging_sphere && g_w_src == i, short_of_points(g_ws.spheres[i]), g_gain[i], g_gain_stat[i]);
    }
    DrawListSlider(kSphereY, spheres, g_sphere_first);

    Text("SPECTRUMIZE: TAP A BRIGHT ITEM", kListX, kSpectrumY - 38, 3);
    const int items = static_cast<int>(g_ws.items.size());
    for (int i = 0; i < items; i++) {
        const int row = i / 2 - g_spectrum_first;
        if (row < 0 || row >= kListRows) {
            continue;
        }
        DrawSpectrumCard(g_ws.items[i], ListCell(kSpectrumY, i, g_spectrum_first));
    }
    DrawListSlider(kSpectrumY, items, g_spectrum_first);

    if (dragging_sphere && g_w_src >= 0 && g_w_src < spheres) {
        DrawSphereCard(g_ws.spheres[g_w_src], {g_x - kCardW / 2, g_y - kCardH / 2, kCardW, kCardH}, false, short_of_points(g_ws.spheres[g_w_src]));
    }
}

// The dialog over a page (synthesis, Spectrumize, throwing away), drawn after the page.
void DrawDialog(bool live) {
    if (g_dialog == Dialog::None) {
        return;
    }
    char line[96];
    Rect({-g_margin.load(), 0, PanelWidth(), kBar.y}, 0, 0, 0, 170);
    Plate(kDialog, kGoldBright, 245);
    const float tx = kDialog.x + 40;
    if (g_dialog == Dialog::Blocked) {
        Text("CANNOT SYNTHESIZE", tx, kDialog.y + 40, 4);
        Text(g_d_reason.c_str(), tx, kDialog.y + 110, 3);
        std::snprintf(line, sizeof line, "NEEDS %d, WEAPON HAS %d", g_d_cost, g_d_left);
        Text(line, tx, kDialog.y + 160, 3);
        DrawButton(DialogButton(1), "OK", true);
    } else if (g_dialog == Dialog::Fuse) {
        Text("SYNTHESIZE?", tx, kDialog.y + 36, 4);
        Icon(g_d_item_no, tx, kDialog.y + 96, 72, g_d_spectrum_of);
        std::snprintf(line, sizeof line, "%.40s", g_d_name.c_str());
        Text(line, tx + 90, kDialog.y + 100, 3);
        std::snprintf(line, sizeof line, "INTO %.34s", g_d_name2.c_str());
        Text(line, tx + 90, kDialog.y + 136, 3);
        std::snprintf(line, sizeof line, "POINTS LEFT %d -> %d", g_d_left, g_d_left - g_d_cost);
        Text(line, tx, kDialog.y + 192, 3);
        float px = tx;
        float py = kDialog.y + 240;
        for (int i = 0; i < 10; i++) {
            if (g_d_delta[i] == 0) {
                continue;
            }
            std::snprintf(line, sizeof line, "%s %+d", kParamName[i], g_d_delta[i]);
            Text(line, px, py, 3);
            px += 160;
            if (px > kDialog.x + kDialog.w - 150) {
                px = tx;
                py += 34;
            }
        }
        DrawButton(DialogButton(0), "CANCEL", true);
        DrawButton(DialogButton(1), "SYNTHESIZE", live);
    } else if (g_dialog == Dialog::BuildUp) {
        Text("BUILD UP?", tx, kDialog.y + 36, 4);
        Icon(g_d_item_no, tx, kDialog.y + 96, 72, g_d_spectrum_of);
        std::snprintf(line, sizeof line, "%.40s", g_d_name.c_str());
        Text(line, tx + 90, kDialog.y + 100, 3);
        std::snprintf(line, sizeof line, "BECOMES %.30s", g_d_name2.c_str());
        Text(line, tx + 90, kDialog.y + 136, 3);
        Text("ITS LEVEL STARTS OVER. THE MODEL CHANGES WHEN IT IS NEXT EQUIPPED.", tx, kDialog.y + 210, 2);
        DrawButton(DialogButton(0), "CANCEL", true);
        DrawButton(DialogButton(1), "BUILD UP", live);
    } else if (g_dialog == Dialog::Discard) {
        Text("THROW AWAY?", tx, kDialog.y + 36, 4);
        Icon(g_d_item_no, tx, kDialog.y + 110, 72, g_d_spectrum_of);
        std::snprintf(line, sizeof line, "%.40s", g_d_name.c_str());
        Text(line, tx + 90, kDialog.y + 116, 3);
        std::snprintf(line, sizeof line, "ALL %d WILL BE LOST", g_d_total);
        Text(line, tx + 90, kDialog.y + 156, 3);
        DrawButton(DialogButton(0), "CANCEL", true);
        DrawButton(DialogButton(1), "THROW AWAY", live);
    } else {
        Text("SPECTRUMIZE?", tx, kDialog.y + 36, 4);
        Icon(g_d_item_no, tx, kDialog.y + 96, 72, g_d_spectrum_of);
        std::snprintf(line, sizeof line, "%.40s", g_d_name.c_str());
        Text(line, tx + 90, kDialog.y + 100, 3);
        Text("BECOMES A SYNTHSPHERE AT THE TOP OF THE LIST", tx + 90, kDialog.y + 140, 2);
        if (g_d_limit > 1) {
            DrawButton(CountButton(0), "-", true);
            std::snprintf(line, sizeof line, "%d / %d", g_d_count, g_d_limit);
            Text(line, 480, CountButton(0).y + 28, 3);
            DrawButton(CountButton(1), "+", true);
            DrawButton(CountButton(2), "MAX", true);
        }
        DrawButton(DialogButton(0), "CANCEL", true);
        DrawButton(DialogButton(1), "SPECTRUMIZE", live);
    }
}

// A page that is not built yet: its name and what it will hold.
// The written hints (the community list of where each idea is), found by the idea's name.
std::string HintKey(const char *text) {
    std::string key;
    for (const char *c = text; *c != 0; c++) {
        if (std::isalnum(static_cast<unsigned char>(*c))) {
            key += static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
        }
    }
    return key;
}

const std::vector<const IdeaHintRow *> &WrittenHints(const std::string &name) {
    static std::map<std::string, std::vector<const IdeaHintRow *>> table;
    static bool                                                    built = false;
    static const std::vector<const IdeaHintRow *>                  none;
    if (!built) {
        built = true;
        for (const IdeaHintRow &row : IdeaHintRows()) {
            table[HintKey(row.name)].push_back(&row);
        }
    }
    const auto found = table.find(HintKey(name.c_str()));
    return found != table.end() ? found->second : none;
}

std::string Upper(std::string text) {
    for (char &c : text) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return text;
}

std::vector<std::string> Wrap(const std::string &text, size_t columns) {
    std::vector<std::string> lines;
    std::string              current;
    size_t                   start = 0;
    while (start < text.size()) {
        size_t end = text.find(' ', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string word = text.substr(start, end - start);
        if (!current.empty() && current.size() + 1 + word.size() > columns) {
            lines.push_back(current);
            current.clear();
        }
        current += (current.empty() ? "" : " ") + word;
        start = end + 1;
    }
    if (!current.empty()) {
        lines.push_back(current);
    }
    return lines;
}

std::string IdeaHint(const Idea &idea, const IdeaList &list);

// The open hint: the idea's name, where the list says to find it and where it lies from the player.
void DrawIdeaPopup(const IdeaList &list) {
    const Idea *idea = nullptr;
    for (const Idea &candidate : list.ideas) {
        if (candidate.id == g_idea_popup) {
            idea = &candidate;
        }
    }
    if (idea == nullptr) {
        g_idea_popup = -1;
        return;
    }
    Rect({-g_margin.load(), 0, PanelWidth(), kBar.y}, 0, 0, 0, 170);
    const Box box{70, 130, 1100, 700};
    Rect(box, 0x1C, 0x10, 0x08);
    Plate(box);
    Frame(box, 4, kGoldBright.r, kGoldBright.g, kGoldBright.b);
    Text(Upper(idea->name).c_str(), box.x + 30, box.y + 24, 5);
    float       y = box.y + 92;
    const auto &hints = WrittenHints(idea->name);
    if (hints.empty()) {
        Text("NO WRITTEN HINT FOR THIS ONE.", box.x + 30, y, 3);
        y += 50;
    }
    for (size_t i = 0; i < hints.size() && i < 3; i++) {
        const IdeaHintRow &row = *hints[i];
        Text(Upper(row.area).c_str(), box.x + 30, y, 3);
        if (row.missable) {
            Text("CAN BE LOST FOR GOOD", box.x + 640, y + 4, 2);
        }
        y += 44;
        for (const std::string &line : Wrap(Upper(row.text), 50)) {
            Text(line.c_str(), box.x + 30, y, 3);
            y += 38;
        }
        y += 16;
    }
    const std::string where = IdeaHint(*idea, list);
    if (!where.empty()) {
        Text("FROM WHERE YOU STAND", box.x + 30, box.y + box.h - 100, 2);
        Text(where.c_str(), box.x + 30, box.y + box.h - 66, 3);
    }
    Text("TAP TO CLOSE", box.x + box.w - 200, box.y + box.h - 40, 2);
}

// Where an idea's photo point lies from the player, in the map page's own terms (its top is north), and how far.
std::string IdeaHint(const Idea &idea, const IdeaList &list) {
    if (!list.have_player) {
        return {};
    }
    const float dx = idea.pos[0] - list.player[0];
    const float dy = idea.pos[1] - list.player[1];
    const float dz = idea.pos[2] - list.player[2];
    const float flat = std::hypot(dx, dz);
    if (flat < 600.0f && std::fabs(dy) < 300.0f) {
        return "RIGHT AROUND YOU";
    }
    static const char *const kCompass[8] = {"NORTH", "NORTH-EAST", "EAST", "SOUTH-EAST", "SOUTH", "SOUTH-WEST", "WEST", "NORTH-WEST"};
    const float              angle = std::atan2(dx, -dz); // north is -z on the map page; east is +x
    const int                sector = (static_cast<int>(std::lround(angle / (3.14159265f / 4.0f))) + 8) % 8;
    const char              *height = dy > 300.0f ? ", UP HIGH" : (dy < -300.0f ? ", DOWN LOW" : "");
    const char              *how_far = flat < 1500.0f ? "NEARBY" : (flat < 4000.0f ? "A WALK AWAY" : "FAR");
    char                     text[64];
    std::snprintf(text, sizeof text, "%s %s%s", how_far, kCompass[sector], height);
    return text;
}

// Photos worth a warning where the player stands and not taken yet: every scoop of the dungeon or area, and the ideas that can be
// lost for good.
// The dungeons in the order the game numbers them; towns are matched by their map file's name, where it is known.
const char *AlertArea(const Snapshot &now) {
    static const char *const kDungeon[7] = {"Underground Channel", "Rainbow Butterfly Wood", "Starlight Canyon", "Ocean's Roar Cave",
                                            "Mount Gundor", "Moon Flower Palace", "Zelmite Mines"};
    if (now.valid) {
        return now.dungeon >= 0 && now.dungeon < 7 ? kDungeon[now.dungeon] : "";
    }
    const std::string map = AreaName();
    if (map.rfind("m01", 0) == 0) {
        return "Palm Brinks";
    }
    return "";
}

std::vector<const AlertRow *> AlertsHere(const Snapshot &now) {
    std::vector<const AlertRow *> found;
    const std::string             area = AlertArea(now);
    if (area.empty()) {
        return found;
    }
    for (const AlertRow &row : AlertRows()) {
        if (std::string(row.area).rfind(area, 0) == 0 && !HasPhoto(row.photo_no)) {
            found.push_back(&row);
        }
    }
    // The ones that can be lost first, scoops ahead of ideas.
    std::stable_sort(found.begin(), found.end(), [](const AlertRow *a, const AlertRow *b) {
        return std::make_pair(!a->missable, !a->scoop) < std::make_pair(!b->missable, !b->scoop);
    });
    return found;
}

// The sun and moon photos of Starlight Canyon need the right time of day: say what it is now.
const char *TimeOfDay() {
    const float hour = MapHour();
    if (hour < 0.0f) {
        return "";
    }
    if (hour >= 5.0f && hour < 9.0f) {
        return "MORNING";
    }
    if (hour >= 9.0f && hour < 17.0f) {
        return "DAYTIME";
    }
    if (hour >= 17.0f && hour < 20.0f) {
        return "EVENING";
    }
    return "NIGHT";
}

constexpr Box kAlertBanner{40, 832, 1110, 86};

void DrawAlertBanner(const Snapshot &now) {
    const auto alerts = AlertsHere(now);
    if (alerts.empty()) {
        return;
    }
    int missable = 0;
    for (const AlertRow *row : alerts) {
        missable += row->missable ? 1 : 0;
    }
    Plate(kAlertBanner, kGoldBright, 235);
    PressTint(kAlertBanner);
    char line[96];
    std::snprintf(line, sizeof line, "%d MISSABLE PHOTO%s HERE", missable, missable == 1 ? "" : "S");
    Text(missable > 0 ? line : "PHOTOS TO LOOK OUT FOR HERE", kAlertBanner.x + 18, kAlertBanner.y + 8, 3);
    std::string second = "TAP FOR WHAT AND WHERE";
    if (now.valid && now.dungeon == 2) {
        second += std::string("   IT IS ") + TimeOfDay();
    }
    Text(second.c_str(), kAlertBanner.x + 18, kAlertBanner.y + 46, 2);
    g_idea_rows.emplace_back(kAlertBanner, kAlertId);
}

void DrawAlertPopup() {
    const Snapshot now = ReadSnapshot();
    const auto     alerts = AlertsHere(now);
    if (alerts.empty()) {
        g_idea_popup = -1; // the last one was taken, or the player went elsewhere
        return;
    }
    Rect({-g_margin.load(), 0, PanelWidth(), kBar.y}, 0, 0, 0, 170);
    const Box box{70, 90, 1100, 780};
    Rect(box, 0x1C, 0x10, 0x08);
    Plate(box);
    Frame(box, 4, kGoldBright.r, kGoldBright.g, kGoldBright.b);
    Text("MISSABLE PHOTOS HERE", box.x + 30, box.y + 20, 4);
    float y = box.y + 76;
    int   shown = 0;
    for (const AlertRow *row : alerts) {
        const auto  lines = Wrap(Upper(row->text), 62);
        const float need = 34.0f + 22.0f * static_cast<float>(lines.size()) + 12.0f;
        if (y + need > box.y + box.h - 50) {
            break;
        }
        Text(Upper(row->name).c_str(), box.x + 30, y, 3);
        Text(row->missable ? (row->scoop ? "SCOOP, CAN BE LOST" : "IDEA, CAN BE LOST") : (row->scoop ? "SCOOP" : "IDEA"), box.x + 700, y + 6, 2);
        y += 34;
        for (const std::string &line : lines) {
            Text(line.c_str(), box.x + 30, y, 2);
            y += 22;
        }
        y += 12;
        shown++;
    }
    if (shown < static_cast<int>(alerts.size())) {
        char more[32];
        std::snprintf(more, sizeof more, "+%d MORE", static_cast<int>(alerts.size()) - shown);
        Text(more, box.x + 30, box.y + box.h - 40, 2);
    }
    Text("TAP TO CLOSE", box.x + box.w - 200, box.y + box.h - 40, 2);
}

// The inventions page: the ideas a photograph of something in this room can give, each ticked once the idea book holds it.
void DrawInventPage(const Snapshot &now) {
    const IdeaList            list = ReadIdeas();
    char                      line[96];
    int                       learned = 0;
    std::vector<const Idea *> shown;
    for (const Idea &idea : list.ideas) {
        const bool found = idea.state == Idea::State::Learned;
        learned += found ? 1 : 0;
        if (!(g_hide_found && found)) {
            shown.push_back(&idea);
        }
    }
    Plate({40, 30, 1160, 96});
    Text("IDEAS IN THIS ROOM", 64, 34, 3);
    std::snprintf(line, sizeof line, "%d OF %d IN YOUR IDEA BOOK", learned, static_cast<int>(list.ideas.size()));
    Text(line, 64, 88, 2);
    Rect({560, 90, 20, 20}, 0xE8, 0x9A, 0x30);
    Text("PHOTO TAKEN", 590, 90, 2);
    Text("TAP FOR A HINT", 590, 44, 2);
    DrawButton(kIdeaFilter, g_hide_found ? "SHOW FOUND" : "HIDE FOUND", true);
    g_idea_rows.clear();
    DrawAlertBanner(now);
    if (shown.empty()) {
        Text(list.ideas.empty() ? "NO IDEAS IN THIS ROOM." : "EVERY IDEA HERE IS IN YOUR IDEA BOOK.", 64, 160, 3);
        g_idea_total = 0;
        if (g_idea_popup == kAlertId) {
            DrawAlertPopup();
        }
        return;
    }
    g_idea_total = (static_cast<int>(shown.size()) + 1) / 2;
    g_idea_scroll = std::clamp(g_idea_scroll, 0, IdeaMaxScroll());
    for (int i = 0; i < static_cast<int>(shown.size()); i++) {
        const int row_no = i / 2 - g_idea_scroll;
        if (row_no < 0 || row_no >= kIdeaRows) {
            continue;
        }
        const Idea &idea = *shown[static_cast<size_t>(i)];
        const Box   row{40.0f + 560.0f * static_cast<float>(i % 2), 140.0f + kIdeaRowH * static_cast<float>(row_no), 550, kIdeaRowH - 8};
        Plate(row);
        PressTint(row);
        g_idea_rows.emplace_back(row, idea.id);
        const bool learned_now = idea.state == Idea::State::Learned;
        // The tick box.
        const Box check{row.x + 14, row.y + 16, 36, 36};
        Rect(check, 0x10, 0x0A, 0x04);
        Frame(check, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
        if (learned_now) {
            const float path[3][2] = {
                {0.16f, 0.52f},
                {0.40f, 0.78f},
                {0.86f, 0.20f}
            };
            for (int leg = 0; leg < 2; leg++) {
                for (int step = 0; step <= 8; step++) {
                    const float t = static_cast<float>(step) / 8.0f;
                    const float px = check.x + check.w * (path[leg][0] + (path[leg + 1][0] - path[leg][0]) * t);
                    const float py = check.y + check.h * (path[leg][1] + (path[leg + 1][1] - path[leg][1]) * t);
                    Rect({px - 3.5f, py - 3.5f, 7, 7}, 0x6C, 0xE0, 0x6C);
                }
            }
        }
        // A photo that the idea book does not hold yet: the name shortens to leave room for the note.
        const bool photo = idea.state == Idea::State::Photo;
        std::snprintf(line, sizeof line, "%.30s", idea.name.empty() ? "?" : idea.name.c_str());
        Text(line, row.x + 66, row.y + 4, 3);
        Text(IdeaHint(idea, list).c_str(), row.x + 66, row.y + 42, 2);
        if (photo) {
            Rect({check.x + 9, check.y + 9, check.w - 18, check.h - 18}, 0xE8, 0x9A, 0x30); // a photo of it is carried
        }
    }
    Rect(kIdeaSlider, kPlate.r, kPlate.g, kPlate.b, 170);
    Frame(kIdeaSlider, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
    if (IdeaMaxScroll() > 0) {
        const float length = IdeaThumbLength();
        const float along = (kIdeaSlider.h - length) * static_cast<float>(g_idea_scroll) / static_cast<float>(IdeaMaxScroll());
        Rect({kIdeaSlider.x + 6, kIdeaSlider.y + along + 4, kIdeaSlider.w - 12, length - 8}, kGoldBright.r, kGoldBright.g, kGoldBright.b,
             g_hit == Hit::Slider ? 255 : 200);
    }
    if (g_idea_popup == kAlertId) {
        DrawAlertPopup();
    } else if (g_idea_popup != -1) {
        DrawIdeaPopup(list);
    }
}

// ---- The Party tab: Max and Monica, and one tap to switch ----------------------------------------------------------------

void DrawPartnersPage(bool live) {
    const bool dungeon = InDungeon();
    Plate({40, 30, 1160, 100});
    Text("PARTNERS", 70, 56, 5);
    if (dungeon) {
        DrawButton(kPartnersBack, "BACK", true);
    } else {
        Text("CALL THEM IN DUNGEONS", 700, 66, 2);
    }
    const auto &cards = partner::Cards();
    for (int i = 0; i < static_cast<int>(partner::kKept); i++) {
        const Box row = PartnerRow(i);
        if (i >= static_cast<int>(cards.size())) {
            Rect(row, 0x08, 0x05, 0x03, 150);
            Frame(row, 2, kGoldDim.r, kGoldDim.g, kGoldDim.b);
            Text(dungeon ? "EMPTY: ADD SOMEONE YOU MEET IN TOWN" : "EMPTY: ADD SOMEONE BELOW", row.x + 30, row.y + 60, 2);
            continue;
        }
        const partner::Card &card = cards[static_cast<std::size_t>(i)];
        const bool           here = dungeon && partner::Called() == i;
        Plate(row, here ? kGoldBright : kGoldDim, 200);
        Text(card.who.name.c_str(), row.x + 24, row.y + 20, 3);
        Text(card.who.chara == online::kFlotsam ? "FLOTSAM" : card.who.chara == USER_CHARA_MONICA ? "MONICA"
                                                                                                  : "MAX",
             row.x + 620, row.y + 30, 2);
        char line[32];
        std::snprintf(line, sizeof line, "ENERGY %d", static_cast<int>(std::ceil(card.energy)));
        const Box bar{row.x + 24, row.y + 90, 800, 36};
        Bar(bar, card.energy / partner::kFull, {0x38, 0x88, 0xE0});
        Text(line, bar.x + 12, bar.y + 8, 2);
        const bool rests = dungeon && card.energy <= 0.0f;
        DrawButton(PartnerButton(i), !dungeon ? "REMOVE" : here ? "SEND BACK"
                                                       : rests  ? "RESTING"
                                                                : "CALL",
                   !dungeon || here || (live && !rests));
    }
    if (dungeon) {
        Text("THEY FIGHT WHAT YOU LOCK ON TO, AND REST ON THE NEXT FLOOR", 60, 690, 2);
        return;
    }
    Text(online::InHub() ? "NEAR YOU: TAP TO ADD" : "GO TO A TOWN WITH OTHER PLAYERS TO MEET SOMEONE", 50, 662, 2);
    const auto people = PartnersNear();
    const bool room = cards.size() < partner::kKept;
    for (int i = 0; i < static_cast<int>(people.size()); i++) {
        const online::Person &who = people[static_cast<std::size_t>(i)];
        const Box             box = PartnerNear(i);
        Plate(box, room ? kGold : kGoldDim, 200);
        PressTint(box);
        Text(who.name.c_str(), box.x + 20, box.y + 16, 2);
        Text(who.ghost ? "GHOST" : "HERE NOW", box.x + 20, box.y + 54, 2);
        Text(room ? "ADD" : "FULL", box.x + 460, box.y + 34, 3);
    }
}

void DrawPartyPage(bool live) {
    if (!InDungeon()) {
        DrawPartnersPage(live);
        return;
    }
    const PartySnapshot party = ReadParty();
    if (!party.valid) {
        Text("THE PARTY CAN BE SWITCHED IN DUNGEONS", 40, 40, 3);
        return;
    }
    static const char *const kName[2] = {"MAX", "MONICA"};
    static const char *const kHand[2][2] = {
        {"WRENCH", "GUN"   },
        {"SWORD",  "ARMLET"}
    };
    g_monica_shown = party.member[1].joined;
    for (int c = 0; c < 2; c++) {
        const PartyMember &member = party.member[c];
        if (!member.joined) {
            continue; // Monica stays off the page until she joins the party
        }
        const Box card = PartyCard(c);
        Plate(card, member.active ? kGoldBright : kGoldDim, 200);
        Text(kName[c], card.x + 24, card.y + 20, 5);
        if (c == 0) {
            DrawButton(kPartnersOpen, partner::Called() >= 0 ? "WITH YOU" : "PARTNERS", true);
        }
        const Box button = PartySwitchBox(c);
        // The second form: Max's ridepod, Monica's monster.
        {
            const Box   form = PartyFormBox(c);
            const char *label = member.in_form ? (c == 0 ? "LEAVE RIDEPOD" : "LEAVE MONSTER") : (c == 0 ? "RIDEPOD" : "MONSTER");
            if (member.can_form && live) {
                DrawButton(form, label, true);
            } else {
                const char *why = member.can_form ? "WAIT" : member.why_form.c_str();
                Rect(form, 0x10, 0x0A, 0x06, 230);
                Frame(form, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
                Text(label, form.x + (form.w - 13.0f * static_cast<float>(std::strlen(label))) / 2, form.y + 18, 2);
                Text(why, form.x + (form.w - 13.0f * static_cast<float>(std::strlen(why))) / 2, form.y + 58, 2);
            }
        }
        if (member.active) {
            Rect(button, 0x1C, 0x2C, 0x18, 230);
            Frame(button, 3, 0x4C, 0xB0, 0x50);
            const char *playing = member.in_form ? (c == 0 ? "IN RIDEPOD" : "MONSTER") : "PLAYING";
            Text(playing, button.x + (button.w - 21.0f * static_cast<float>(std::strlen(playing))) / 2, button.y + 36, 3);
        } else {
            const bool enabled = member.can_switch && live;
            if (enabled) {
                DrawButton(button, "SWITCH", true);
            } else {
                // Why not, in the button's place.
                const char *why = member.can_switch ? "WAIT" : member.why_not.c_str();
                Rect(button, 0x10, 0x0A, 0x06, 230);
                Frame(button, 3, kGoldDim.r, kGoldDim.g, kGoldDim.b);
                Text(why, button.x + (button.w - 13.0f * static_cast<float>(std::strlen(why))) / 2, button.y + 40, 2);
            }
        }
        // Health.
        char line[64];
        std::snprintf(line, sizeof line, "HP %d/%d", member.hp, member.max_hp);
        const Box hp_bar{card.x + 24, card.y + 130, card.w - 48, 40};
        Bar(hp_bar, member.max_hp > 0 ? static_cast<float>(member.hp) / static_cast<float>(member.max_hp) : 0.0f, {0x3C, 0xB0, 0x48});
        Text(line, hp_bar.x + 12, hp_bar.y + 8, 3);
        // The two weapons.
        for (int w = 0; w < 2; w++) {
            const PartyMember::Weapon &weapon = member.weapon[w];
            const Box                  row{card.x + 24 + 570.0f * static_cast<float>(w), card.y + 190, 550, 210};
            Rect(row, 0x08, 0x05, 0x03, 150);
            Frame(row, 2, kGoldDim.r, kGoldDim.g, kGoldDim.b);
            Text(kHand[c][w], row.x + 14, row.y + 10, 2);
            if (!weapon.filled) {
                Text("NONE", row.x + 14, row.y + 70, 3);
                continue;
            }
            Icon(weapon.item_no, row.x + 14, row.y + 44, 84);
            std::snprintf(line, sizeof line, "%.18s", weapon.name.c_str());
            Text(line, row.x + 114, row.y + 50, 3);
            std::snprintf(line, sizeof line, "WHP %d/%d", weapon.whp, weapon.whp_max);
            const Box whp_bar{row.x + 14, row.y + 120, row.w - 28, 30};
            Bar(whp_bar, weapon.whp_max > 0 ? static_cast<float>(weapon.whp) / static_cast<float>(weapon.whp_max) : 0.0f, {0xD8, 0x3A, 0x32});
            Text(line, whp_bar.x + 10, whp_bar.y + 4, 2);
            std::snprintf(line, sizeof line, "ABS %d/%d", weapon.abs, weapon.abs_max);
            const Box abs_bar{row.x + 14, row.y + 162, row.w - 28, 30};
            Bar(abs_bar, weapon.abs_max > 0 ? static_cast<float>(weapon.abs) / static_cast<float>(weapon.abs_max) : 0.0f, {0x38, 0x88, 0xE0});
            Text(line, abs_bar.x + 10, abs_bar.y + 4, 2);
        }
    }
}

// The Settings tab: the Thor's own choices, one row each. A tap on the row's value, or its arrows, changes it; the
// change runs at the next ProcessTick, outside the draw, as the game's options do.
enum class SettingRow {
    FaceButtons,
    Overlay,
    Power,
    Driver,
    Lights,
    Autosave,
    SkipIntro,
    AutoUpdate,
    SaveSync,
    Online, // from here on the second page
    Flair,
    Group,
    Report,
    Count
};
constexpr int kSettingRows = static_cast<int>(SettingRow::Count);
constexpr int kOnlineRow = static_cast<int>(SettingRow::Online);
constexpr Box kSettingOther{790, 36, 400, 68};
bool          g_setting_online = false; // the second page is open
bool          g_setting_groups = false; // and over it the town's groups
bool          g_setting_who = false;    // and over those, who is in the player's own

constexpr int kGroupsShown = 14; // and the button for a new one

Box GroupBox(int i) { return {40.0f + 393.0f * static_cast<float>(i % 3), 190.0f + 144.0f * static_cast<float>(i / 3), 374, 128}; }

// One wide button in place of a value and its arrows.
bool Wide(SettingRow row) { return row == SettingRow::SaveSync || row == SettingRow::Group || row == SettingRow::Report; }

Box SettingBox(int row) { return {40, 124.0f + 89.0f * static_cast<float>(row < kOnlineRow ? row : row - kOnlineRow), 1160, 83}; }

Box SettingPrev(int row) { return {SettingBox(row).x + 640, SettingBox(row).y + 6, 72, 71}; }

Box SettingValue(int row) { return {SettingBox(row).x + 720, SettingBox(row).y + 6, 340, 71}; }

Box SettingNext(int row) { return {SettingBox(row).x + 1068, SettingBox(row).y + 6, 72, 71}; }

int g_setting_press = -1; // row * 3 + (0 prev, 1 value, 2 next)

// The save sync status asks Java, so it is read once a second.
std::string SaveSyncStatus() {
    static std::chrono::steady_clock::time_point read;
    static std::string                           status;
    const auto                                   now = std::chrono::steady_clock::now();
    if (status.empty() || now - read > std::chrono::seconds(1)) {
        status = save_sync::Status();
        read = now;
    }
    return status;
}

// A driver's name as its button shows it.
std::string DriverName(const std::string &driver) {
    std::string name = driver.empty() ? "SYSTEM" : driver.substr(0, 15);
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    std::ranges::replace(name, '_', ' ');
    return name;
}

std::string SettingValueText(SettingRow row) {
    const Config &config = ConfigGet();
    switch (row) {
        case SettingRow::FaceButtons: {
            const std::string choice = face_buttons::Current();
            return choice == "white" ? "WHITE" : choice == "black" ? "BLACK"
                                             : choice == "rainbow" ? "COLOUR"
                                                                   : "ORIGINAL";
        }
        case SettingRow::Overlay:
            switch (thor_settings::GetOverlay()) {
                case thor_settings::Overlay::Off:
                    return "OFF";
                case thor_settings::Overlay::Fps:
                    return "FPS";
                case thor_settings::Overlay::Details:
                    return "DETAILS";
            }
            return "";
        case SettingRow::Power:
            switch (thor_settings::GetPower()) {
                case thor_settings::Power::High:
                    return "HIGH";
                case thor_settings::Power::Standard:
                    return "STANDARD";
                case thor_settings::Power::Saver:
                    return "SAVER";
                case thor_settings::Power::Custom:
                    return "CUSTOM";
            }
            return "";
        case SettingRow::Driver:
            return DriverName(config.gpu_driver);
        case SettingRow::Lights: {
            constexpr const char *kModes[] = {"OFF", "WARNINGS", "FULL"};
            return thor_lights::Available() ? kModes[static_cast<int>(thor_lights::GetMode())] : "NOT HERE";
        }
        case SettingRow::Autosave:
            return config.autosave ? "ON" : "OFF";
        case SettingRow::SkipIntro:
            return config.skip_intro ? "ON" : "OFF";
        case SettingRow::AutoUpdate:
            return thor_settings::AutoUpdate() ? "ON" : "OFF";
        case SettingRow::SaveSync:
            return SaveSyncStatus() == "Off" ? "CHOOSE FOLDER" : "SYNC NOW";
        case SettingRow::Online:
            return online::Enabled() ? "ON" : "OFF";
        case SettingRow::Flair:
            return online::kFlairNames[static_cast<std::size_t>(thor_settings::OnlineFlair())];
        case SettingRow::Group: {
            const online::Status status = online::GetStatus();
            return status.connected ? "GROUP " + std::to_string(status.group) + " - CHANGE" : "GO TO A TOWN FIRST";
        }
        case SettingRow::Report:
            return "OPEN THE FORM";
        case SettingRow::Count:
            break;
    }
    return "";
}

// Steps a row's value one way (-1 or 1). Runs in ProcessTick.
void StepSetting(SettingRow row, int direction) {
    auto cycle = [direction](int value, int count) { return (value + direction + count) % count; };
    switch (row) {
        case SettingRow::FaceButtons:
            face_buttons::Step(direction);
            break;
        case SettingRow::Overlay:
            thor_settings::SetOverlay(static_cast<thor_settings::Overlay>(cycle(static_cast<int>(thor_settings::GetOverlay()), 3)));
            break;
        case SettingRow::Power: {
            const auto power = thor_settings::GetPower();
            const int  from = power == thor_settings::Power::Custom ? (direction > 0 ? 2 : 0) : static_cast<int>(power);
            thor_settings::SetPower(static_cast<thor_settings::Power>(cycle(from, 3)));
            break;
        }
        case SettingRow::Driver: {
            std::vector<std::string> names = gpu_driver::List();
            names.insert(names.begin(), ""); // the device's own
            Config     config = ConfigGet();
            const auto at = std::ranges::find(names, config.gpu_driver);
            config.gpu_driver = names[static_cast<std::size_t>(cycle(at == names.end() ? 0 : static_cast<int>(at - names.begin()), static_cast<int>(names.size())))];
            ConfigChange(config);
            break;
        }
        case SettingRow::Lights:
            thor_lights::SetMode(static_cast<thor_lights::Mode>(cycle(static_cast<int>(thor_lights::GetMode()), 3)));
            break;
        case SettingRow::Autosave: {
            Config config = ConfigGet();
            config.autosave = !config.autosave;
            ConfigChange(config);
            break;
        }
        case SettingRow::SkipIntro: {
            Config config = ConfigGet();
            config.skip_intro = !config.skip_intro;
            ConfigChange(config);
            break;
        }
        case SettingRow::AutoUpdate:
            thor_settings::SetAutoUpdate(!thor_settings::AutoUpdate());
            break;
        case SettingRow::SaveSync:
            if (SaveSyncStatus() == "Off") {
                save_sync::Pick();
            } else {
                save_sync::Now();
            }
            break;
        case SettingRow::Online:
            online::SetEnabled(!online::Enabled());
            break;
        case SettingRow::Flair:
            thor_settings::StepFlair(direction);
            break;
        case SettingRow::Group:
            g_setting_groups = online::InHub();
            break;
        case SettingRow::Report:
            SDL_OpenURL("https://github.com/SirTobyGirl/Chronicle2-Dual-Screen/issues/new/choose");
            break;
        case SettingRow::Count:
            break;
    }
}

const char *SettingLabel(SettingRow row) {
    constexpr const char *kLabels[] = {"BUTTON COLOURS", "TOP SCREEN INFO", "POWER", "GRAPHICS DRIVER", "STICK LIGHTS", "AUTOSAVE", "SKIP INTRO", "AUTO UPDATES", "SAVE SYNC", "ONLINE FEATURES", "FLAIR", "CHANGE GROUP", "FEEDBACK"};
    return kLabels[static_cast<int>(row)];
}

const char *SettingHelp(SettingRow row) {
    switch (row) {
        case SettingRow::FaceButtons:
            return "Prompts to match your own buttons";
        case SettingRow::Overlay:
            return thor_settings::GetOverlay() == thor_settings::Overlay::Details ? "Frame rate, battery and the time" : "Frame rate counter, top left";
        case SettingRow::Power:
            switch (thor_settings::GetPower()) {
                case thor_settings::Power::High:
                    return "Up to 120 FPS: warmer, more battery";
                case thor_settings::Power::Standard:
                    return "Cool and quiet: 60 FPS, full resolution";
                case thor_settings::Power::Saver:
                    return "Longest battery: 30 FPS, PS2 lines";
                case thor_settings::Power::Custom:
                    return "Set in config.json; tap to pick a mode";
            }
            return "";
        case SettingRow::Driver:
            return ConfigGet().gpu_driver != thor_settings::StartedDriver() ? "From the next time the game starts" : "Turnip keeps a steadier frame rate";
        case SettingRow::Lights:
            switch (thor_lights::GetMode()) {
                case thor_lights::Mode::Off:
                    return "Your own colours, always";
                case thor_lights::Mode::Warnings:
                    return "Health or a weapon is low";
                case thor_lights::Mode::Full:
                    return "Who you play, and low health or weapon";
            }
            return "";
        case SettingRow::Autosave:
            return "Saves on reaching a town or a floor";
        case SettingRow::SkipIntro:
            return "Starts at the title screen, past the logos";
        case SettingRow::AutoUpdate:
            return "Installs new builds from GitHub at start";
        case SettingRow::SaveSync: {
            const std::string  status = SaveSyncStatus();
            static std::string line;
            line = status == "Off" ? std::string("The folder your cloud saves are kept in") : status.substr(0, 40);
            return line.c_str();
        }
        case SettingRow::Online:
            return "See other players in town, and be seen";
        case SettingRow::Flair:
            switch (thor_settings::OnlineFlair()) {
                case online::kDiamond:
                    return "Limited: first players, to 1 Jan 2027";
                case online::kHandyStick:
                    return "For trying ICO Dual Screen";
                case online::kDarkCloud:
                    return "For trying Dark Cloud Dual Screen";
                default:
                    break;
            }
            for (int flair = 1; flair < online::kFlairs; flair++) {
                if (thor_settings::HasFlair(flair)) {
                    return "The mark beside your name online";
                }
            }
            return "For a crash report, or our other games";
        case SettingRow::Group:
            return "Meet a friend: pick the same group";
        case SettingRow::Report:
            return "Problems and ideas, on GitHub";
        case SettingRow::Count:
            break;
    }
    return "";
}

// A button with an arrow: the panel's font has no < or >.
void ArrowButton(const Box &box, int direction) {
    DrawButton(box, "", true);
    const Pen pen{
        box.x, box.y, box.w, kGoldBright, {kPlate.r, kPlate.g, kPlate.b}
    };
    const float tip = direction < 0 ? 30.0f : 70.0f, back = direction < 0 ? 64.0f : 36.0f;
    pen.Poly({
                 {back, 26},
                 {tip,  50},
                 {back, 74}
    },
             kGoldBright);
}

// The groups of the town, eight players each: two friends pick the same one.
void DrawGroupsPage() {
    const online::Status              status = online::GetStatus();
    const std::vector<online::Group> &groups = online::Groups();
    const int                         shown = std::min(static_cast<int>(groups.size()), kGroupsShown);
    Text("Tell a friend your group's number, and meet there", 60, 142, 3);
    for (int i = 0; i <= shown; i++) {
        const Box box = GroupBox(i);
        if (i == shown) {
            DrawButton(box, "NEW GROUP", status.here > 1);
            break;
        }
        const online::Group &group = groups[static_cast<std::size_t>(i)];
        const bool           here = group.number == status.group;
        const bool           full = group.players >= online::kGroupSize;
        const std::string    title = "GROUP " + std::to_string(group.number);
        DrawButton(box, "", here || !full);
        Text(title.c_str(), box.x + 24, box.y + 24, 4);
        char line[40];
        std::snprintf(line, sizeof line, "%d / %d  %s", group.players, online::kGroupSize, here ? "HERE: SEE WHO" : full ? "FULL"
                                                                                                                         : "TAP TO JOIN");
        Text(line, box.x + 24, box.y + 84, 2);
    }
}

// Who is in the player's own group, and where: so that friends in one town find each other.
void DrawMembersPage() {
    const std::vector<online::Member> members = online::Members();
    for (std::size_t i = 0; i < members.size(); i++) {
        const online::Member &member = members[i];
        const Box             box{40, 134.0f + (90.0f * static_cast<float>(i)), 1160, 80};
        Plate(box, member.you ? kGoldBright : kGoldDim, 200);
        Text((member.name + (member.you ? " (YOU)" : "")).c_str(), box.x + 24, box.y + 26, 3);
        Text(member.place.empty() ? "SOMEWHERE IN TOWN" : member.place.c_str(), box.x + 600, box.y + 26, 3);
    }
}

// The player's own name and flair, which their own game shows nowhere else: as the others see them over their head.
void DrawOwnName() {
    const Box box{40, 500, 1160, 230};
    Plate(box, kGoldDim, 200);
    Text("HOW OTHERS SEE YOU", box.x + 24, box.y + 16, 3);
    const online::Status status = online::GetStatus();
    const bool           here = online::InHub() && !status.name.empty();
    const char          *help = here                ? "The name changes each time you go online"
                                : online::Enabled() ? "You get a name on reaching a town"
                                                    : "Turn Online Features on to be seen";
    if (here && status.known) {
        help = "A name of your own";
    }
    Text(help, box.x + 24, box.y + 196, 2);
    const std::string name = here ? status.name : "YOUR NAME";
    const int         flair = thor_settings::OnlineFlair();
    const float       sx = g_scale_x.load();
    const float       sy = g_scale_y.load();
    const int         wide = std::max(online::NameWidth(name, flair), 1);
    const int         pixel = std::max(1, static_cast<int>(std::min(std::min(sx, sy) * 7.0f, (box.w - 48) * sx / static_cast<float>(wide))));
    const int         x = static_cast<int>((box.x + box.w / 2) * sx) - (wide * pixel / 2);
    const int         y = static_cast<int>((box.y + 122) * sy) - (7 * pixel); // a line is 14 font pixels tall
    online::DrawName(name, flair, here && status.known, !here, PanelMapping(), pixel, x, y);
}

void DrawSettingsPage() {
    g_setting_groups = g_setting_groups && g_setting_online && online::InHub();
    g_setting_who = g_setting_who && g_setting_groups;
    Plate({40, 30, 1160, 80});
    const std::string title = g_setting_who      ? "GROUP " + std::to_string(online::GetStatus().group)
                              : g_setting_groups ? "CHANGE GROUP"
                              : g_setting_online ? "ONLINE SETTINGS"
                                                 : "SETTINGS";
    Text(title.c_str(), 70, 48, 5);
    if (online::Available()) {
        DrawButton(kSettingOther, g_setting_online ? "BACK" : "ONLINE SETTINGS", true);
    }
    if (g_setting_who) {
        DrawMembersPage();
        return;
    }
    if (g_setting_groups) {
        DrawGroupsPage();
        return;
    }
    for (int i = g_setting_online ? kOnlineRow : 0; i < (g_setting_online ? kSettingRows : kOnlineRow); i++) {
        const auto row = static_cast<SettingRow>(i);
        const Box  box = SettingBox(i);
        Plate(box, kGoldDim, 200);
        Text(SettingLabel(row), box.x + 24, box.y + 10, 3);
        Text(SettingHelp(row), box.x + 24, box.y + 51, 2);
        const std::string value = SettingValueText(row);
        if (Wide(row)) {
            const Box button{SettingPrev(i).x, SettingValue(i).y, SettingNext(i).x + SettingNext(i).w - SettingPrev(i).x, SettingValue(i).h};
            DrawButton(button, value.c_str(), true);
            continue;
        }
        ArrowButton(SettingPrev(i), -1);
        DrawButton(SettingValue(i), value.c_str(), true);
        ArrowButton(SettingNext(i), 1);
    }
    if (g_setting_online) {
        DrawOwnName();
    }
}

// Touches on the Settings page: a press on an arrow or the value, then a lift on the same box, queues the change.
bool SettingsTouch(int action, float x, float y) {
    if (y >= kBar.y) {
        return false;
    }
    auto hit = [&]() {
        if (online::Available() && kSettingOther.Contains(x, y)) {
            return kSettingRows * 3;
        }
        if (g_setting_who) {
            return -1;
        }
        if (g_setting_groups) {
            const int shown = std::min(static_cast<int>(online::Groups().size()), kGroupsShown);
            for (int i = 0; i <= shown; i++) {
                if (GroupBox(i).Contains(x, y)) {
                    return (kSettingRows * 3) + 1 + i;
                }
            }
            return -1;
        }
        for (int i = g_setting_online ? kOnlineRow : 0; i < (g_setting_online ? kSettingRows : kOnlineRow); i++) {
            if (Wide(static_cast<SettingRow>(i))) {
                if (Box{SettingPrev(i).x, SettingValue(i).y, SettingNext(i).x + SettingNext(i).w - SettingPrev(i).x, SettingValue(i).h}.Contains(x, y)) {
                    return i * 3 + 1;
                }
                continue;
            }
            if (SettingPrev(i).Contains(x, y)) {
                return i * 3;
            }
            if (SettingValue(i).Contains(x, y)) {
                return i * 3 + 1;
            }
            if (SettingNext(i).Contains(x, y)) {
                return i * 3 + 2;
            }
        }
        return -1;
    };
    if (action == 0) {
        g_setting_press = hit();
    } else if (action == 1) {
        if (g_setting_press == kSettingRows * 3 && hit() == g_setting_press) {
            if (!std::exchange(g_setting_who, false) && !std::exchange(g_setting_groups, false)) {
                g_setting_online = !g_setting_online;
            }
        } else if (g_setting_press > kSettingRows * 3 && hit() == g_setting_press) {
            const std::vector<online::Group> &groups = online::Groups();
            const auto                        i = static_cast<std::size_t>(g_setting_press - (kSettingRows * 3) - 1);
            const bool                        fresh = i >= std::min(groups.size(), static_cast<std::size_t>(kGroupsShown));
            if (!fresh && groups[i].number == online::GetStatus().group) {
                g_setting_who = true;
            } else if (!fresh || online::GetStatus().here > 1) {
                online::ChangeGroup(fresh ? 0 : groups[i].number);
            }
        } else if (g_setting_press >= 0 && hit() == g_setting_press) {
            const auto row = static_cast<SettingRow>(g_setting_press / 3);
            const int  direction = g_setting_press % 3 == 0 ? -1 : 1;
            g_setting_jobs.push_back([row, direction] { StepSetting(row, direction); });
            CT_LOG_INFO(Menu, "thor: setting {} {}", SettingLabel(row), direction);
        }
        g_setting_press = -1;
    }
    return true;
}

void DrawComingPage(const char *title, const char *line_one, const char *line_two) {
    Plate({40, 40, 1160, 140});
    Text(title, 70, 70, 5);
    Text(line_one, 70, 130, 2);
    Text(line_two, 70, 156, 2);
}

} // namespace

void DrawPanel() {
    static bool was_active = false;
    if (!g_active.load()) {
        if (was_active) {
            g_reduced = 0;
            gfx::SetCanvasExtension(0, 1.0f); // the second display went away: the extension has nowhere to show
            g_mode_current = g_mode_pending = Mode::Movie;
            g_page = -1;
            was_active = false;
        }
        if (g_panel != gfx::kNullTexture) {
            gfx::SetSecondarySource(gfx::kNullTexture);
        }
        return;
    }
    was_active = true;
    LogPerformance();
    static float panel_width = 0.0f;
    if (g_panel != gfx::kNullTexture && panel_width != PanelWidth()) {
        gfx::SetSecondarySource(gfx::kNullTexture); // another screen took the first one's place
        gfx::DestroyTexture(g_panel);
        g_panel = gfx::kNullTexture;
    }
    if (g_panel == gfx::kNullTexture) {
        panel_width = PanelWidth();
        g_panel = gfx::CreateRenderTarget(static_cast<uint32_t>(panel_width), static_cast<uint32_t>(kHeight), false);
        if (g_panel == gfx::kNullTexture) {
            return;
        }
    }
    // What the lower screen shows, and why. A movie: nothing (the picture is the top screen's alone). Anything else: the
    // top screen's picture carried on below it, which the renderer draws into a raster that goes on past the top screen's
    // part, with the bar over its foot (and a page over all of it) where there is play. What lies behind the hinge is left out
    // (kThorHinge).
    // A change waits until it has held for a moment, as the raster is remade for it.
    const Mode wanted = MoviePortOpen() ? Mode::Movie : Mode::Extended;
    if (wanted != g_mode_pending) {
        g_mode_pending = wanted;
        g_mode_held = 0;
    } else if (g_mode_pending != g_mode_current && ++g_mode_held >= (g_mode_pending == Mode::Movie ? 2 : 20)) {
        g_mode_current = g_mode_pending;
        g_reduced = 0;
        ApplyExtension();
    }
    if (g_mode_current != Mode::Extended || !BarWanted()) {
        Reset();
        g_page = -1;
        g_actions.clear();
        {
            std::lock_guard guard(g_touch_lock);
            g_touches.clear();
        }
        gfx::SetSecondarySource(gfx::kNullTexture); // the extension alone, or black for a movie
        CoverExtension();
        return;
    }

    const Snapshot now = ReadSnapshot();
    const bool     in_play = InPlay();
    HandleTouches(now, in_play);
    if (!in_play) {
        g_actions.clear(); // paused, in a cutscene or loading: what was decided waits for no one
    }

    CoverExtension();
    // Every tick: the second display goes away with the app in the background and comes back with a new surface.
    gfx::SetSecondarySource(g_panel, g_page >= 0 ? 1.0f : kBarShare);

    const gfx::TextureHandle before = gfx::CurrentRenderTarget();
    gfx::SetRenderTarget(g_panel);
    const uint8_t black[4] = {0, 0, 0, 255};
    gfx::Clear(true, black, true, 0.0f);

    const gfx::LogicalMapping mapping = gfx::GetLogicalMapping(g_panel);
    g_scale_x.store(static_cast<float>(mapping.pixel_width) / PanelWidth());
    g_scale_y.store(static_cast<float>(mapping.pixel_height) / kHeight);

    if (g_page >= 0) {
        DrawBackground();
        switch (g_page) {
            case kPageItems:
                DrawItemsPage(now);
                break;
            case kPageMap:
                DrawMapPage(now);
                break;
            case kPageWeapons:
                DrawWeaponsPage(now, in_play);
                break;
            case kPageParty:
                DrawPartyPage(in_play);
                break;
            case kPageInvent:
                DrawInventPage(now);
                break;
            case kPageSettings:
                DrawSettingsPage();
                break;
            case kPageChat:
                DrawChatPage();
                break;
            case kPagePartners:
                DrawPartnersPage(in_play);
                break;
            default:
                break;
        }
        if (g_page == kPageItems && !in_play) {
            Rect({-g_margin.load(), 0, PanelWidth(), kBar.y}, 0, 0, 0, 150); // the page waits, dimmed, while the game is not in play
        }
    }
    if (g_page == kPageItems) {
        DrawItemMenu(in_play);
    }
    if (g_page == kPageItems || g_page == kPageWeapons) {
        DrawDialog(in_play);
    }
    DrawBar(now);
    if (!in_play) {
        Rect({kSlot[0].x - 8, kBar.y + 4, kWidth - kSlot[0].x + 8, kBar.h - 4}, 0, 0, 0, 60);
    }

    // The item being dragged follows the finger.
    if (g_dragging && g_hit == Hit::Place) {
        const Snapshot::ActiveSlot &slot = g_src.active ? now.active[g_src.index] : now.bag[g_src.index];
        const Box                   box{g_x - 52, g_y - 52, 104, 104};
        char                        line[32];
        if (!Icon(slot.item_no, box.x + 4, box.y + 4, 96.0f, slot.spectrum_of)) {
            Rect(box, kPlate.r, kPlate.g, kPlate.b, 230);
            std::snprintf(line, sizeof line, "%.15s", slot.name.c_str());
            Text(line, box.x + 8, box.y + 40, 2);
        }
    }
    gfx::SetRenderTarget(before);
}

gfx::TextureHandle PanelTexture() { return g_active.load() ? g_panel : gfx::kNullTexture; }

float PanelShare() {
    if (g_mode_current != Mode::Extended || !BarWanted()) {
        return 0.0f;
    }
    return g_page >= 0 ? 1.0f : kBarShare;
}

float PanelViewWidth() { return g_extension_width.load(); }

float PanelViewHidden() {
    const float hinge = static_cast<float>(g_hinge_rows.load());
    return hinge / (hinge + static_cast<float>(g_extension_rows.load()));
}

} // namespace thor
