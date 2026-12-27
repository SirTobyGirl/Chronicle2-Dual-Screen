// A lower screen without a second display. The environment says what to do:
//   DC2_SECOND_SCREEN=1280x960[:0.75]   its size, and how much of the top screen's width it spans
//   DC2_SECOND_TOUCH="600:410,1005 660:500,300"   taps, as frame:x,y in its pixels
//   DC2_SECOND_SHOT=path.png            the last frame's lower screen (with --frames)
//   DC2_SECOND_RECORD=path[:first]      every frame from the first on, raw RGBA: the lower to the right of the top
//   DC2_SECOND_REALTIME=30              with it: no faster than this many ticks a second, for what goes by the clock (online play)
//   DC2_SECOND_BETWEEN=2                with it: this many pictures of each tick, as frame interpolation shows them
#include "second_screen_preview.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "gfx/gfx.hpp"
#include "log/log.hpp"
#include "platform/paths.hpp"
#include "present.hpp"
#include "thor_panel.hpp"

namespace second_screen_preview {
namespace {

struct Picture {
    std::vector<uint8_t> rgba;
    uint32_t             width = 0;
    uint32_t             height = 0;
};

struct Tap {
    int   frame;
    float x, y;
};

struct Settings {
    int              width = 0;
    int              height = 0;
    std::vector<Tap> taps;
    std::string      shot;
    std::FILE       *record = nullptr;
    int              record_from = 0;
    int              between = 1;
    double           rate = 0.0;
};

std::string Env(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr ? value : "";
}

Settings Read() {
    Settings s;
    float    share = 0.0f;
    if (std::sscanf(Env("DC2_SECOND_SCREEN").c_str(), "%dx%d:%f", &s.width, &s.height, &share) < 2 || s.width <= 0 || s.height <= 0) {
        s.width = 0;
        return s;
    }
    const std::string touches = Env("DC2_SECOND_TOUCH");
    for (size_t at = 0; at < touches.size();) {
        Tap tap{};
        if (std::sscanf(touches.c_str() + at, "%d:%f,%f", &tap.frame, &tap.x, &tap.y) == 3) {
            s.taps.push_back(tap);
        }
        at = touches.find(' ', at);
        at = at == std::string::npos ? touches.size() : at + 1;
    }
    s.shot = Env("DC2_SECOND_SHOT");
    if (std::string path = Env("DC2_SECOND_RECORD"); !path.empty()) {
        if (const size_t colon = path.rfind(':'); colon != std::string::npos) {
            s.record_from = std::atoi(path.c_str() + colon + 1);
            path.resize(colon);
        }
        s.record = std::fopen(path.c_str(), "wb");
        s.rate = std::atof(Env("DC2_SECOND_REALTIME").c_str());
        s.between = std::clamp(std::atoi(Env("DC2_SECOND_BETWEEN").c_str()), 1, 8);
    }
    thor::SetPanelShape(s.width, s.height, share);
    thor::SetPanelActive(true);
    return s;
}

// The part of a picture from (left, top), width x height, scaled into rows [y0, y1) of the lower screen. Each pixel is the
// mean of a few taken across the area it covers.
void Scale(const Picture &from, float left, float top, float width, float height, Picture &to, uint32_t y0, uint32_t y1) {
    constexpr int kTaps = 3;
    const float   step_x = width / static_cast<float>(to.width);
    const float   step_y = height / static_cast<float>(y1 - y0);
    for (uint32_t y = y0; y < y1; y++) {
        for (uint32_t x = 0; x < to.width; x++) {
            uint32_t sum[3] = {};
            for (int j = 0; j < kTaps; j++) {
                const float    fy = top + (static_cast<float>(y - y0) + (static_cast<float>(j) + 0.5f) / kTaps) * step_y;
                const uint32_t sy = std::min(static_cast<uint32_t>(std::max(0.0f, fy)), from.height - 1);
                for (int i = 0; i < kTaps; i++) {
                    const float    fx = left + (static_cast<float>(x) + (static_cast<float>(i) + 0.5f) / kTaps) * step_x;
                    const uint32_t sx = std::min(static_cast<uint32_t>(std::max(0.0f, fx)), from.width - 1);
                    const uint8_t *p = &from.rgba[(static_cast<size_t>(sy) * from.width + sx) * 4];
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            uint8_t *out = &to.rgba[(static_cast<size_t>(y) * to.width + x) * 4];
            for (int c = 0; c < 3; c++) {
                out[c] = static_cast<uint8_t>(sum[c] / (kTaps * kTaps));
            }
            out[3] = 255;
        }
    }
}

// As secondary_screen.cpp puts it together: the picture's part below the top screen, and the panel's foot, or all of it.
void Compose(const Picture &main, uint32_t top_rows, Picture &lower) {
    lower.rgba.assign(static_cast<size_t>(lower.width) * lower.height * 4, 0);
    const float share = thor::PanelShare();
    const float below = static_cast<float>(main.height - top_rows);
    const float hidden = std::round(below * thor::PanelViewHidden());
    const float extra = below - hidden;
    if (extra > 0.0f && share < 0.999f) {
        const float aspect = static_cast<float>(lower.width) / static_cast<float>(lower.height);
        float       width = static_cast<float>(main.width) * thor::PanelViewWidth();
        float       height = width / aspect;
        if (height > extra) {
            height = extra;
            width = height * aspect;
        }
        Scale(main, (static_cast<float>(main.width) - width) / 2.0f, static_cast<float>(top_rows) + hidden, width, height, lower, 0, lower.height);
    }
    Picture panel;
    if (share > 0.0f && gfx::ReadbackTexture(thor::PanelTexture(), panel.rgba, panel.width, panel.height)) {
        const float    rows = static_cast<float>(panel.height) * share;
        const uint32_t from = lower.height - static_cast<uint32_t>(static_cast<float>(lower.height) * share);
        Scale(panel, 0.0f, static_cast<float>(panel.height) - rows, static_cast<float>(panel.width), rows, lower, from, lower.height);
    }
}

} // namespace

void Tick(int frame, bool last) {
    static Settings s = Read();
    if (s.width == 0) {
        return;
    }
    constexpr int kHeld = 4; // frames a tap lasts
    for (const Tap &tap : s.taps) {
        if (frame == tap.frame || frame == tap.frame + kHeld) {
            thor::PanelTouch(frame == tap.frame ? 0 : 1, tap.x, tap.y, s.width, s.height);
        }
    }
    const bool record = s.record != nullptr && frame >= s.record_from;
    const bool shot = last && !s.shot.empty();
    if (!record && !shot) {
        return;
    }
    if (record && s.rate > 0.0) {
        static const auto start = std::chrono::steady_clock::now();
        static const int  first = frame;
        const auto        due = start + std::chrono::duration<double>((frame - first) / s.rate);
        if (std::chrono::steady_clock::now() > due + std::chrono::milliseconds(200)) {
            CT_LOG_WARN(Gfx, "second screen preview: frame {} is late", frame);
        }
        std::this_thread::sleep_until(due);
    }
    Picture lower;
    lower.width = static_cast<uint32_t>(s.width);
    lower.height = static_cast<uint32_t>(s.height);
    for (int k = 1; k <= s.between; k++) {
        Picture    main;
        const bool read = s.between > 1 && PresentScreenshotDisplay(static_cast<float>(k) / static_cast<float>(s.between), main.rgba, main.width, main.height);
        if (!read && !gfx::ReadbackTexture(gfx::kPreviousFrame, main.rgba, main.width, main.height) &&
            !gfx::ReadbackFrame(main.rgba, main.width, main.height)) {
            CT_LOG_WARN(Gfx, "second screen preview: frame {} cannot be read", frame);
            return;
        }
        const uint32_t top_rows = std::min(main.height, main.width * 9 / 16); // the top screen is 16:9
        Compose(main, top_rows, lower);
        if (record) {
            const std::vector<uint8_t> black(static_cast<size_t>(std::max(main.width, lower.width)) * 4, 0);
            for (uint32_t y = 0; y < std::max(top_rows, lower.height); y++) {
                const auto row = [&](const Picture &from, uint32_t rows) {
                    std::fwrite(y < rows ? &from.rgba[static_cast<size_t>(y) * from.width * 4] : black.data(), 4, from.width, s.record);
                };
                row(main, top_rows);
                row(lower, lower.height);
            }
            std::fflush(s.record);
        }
    }
    if (shot && !gfx::WritePng(PathsFromUtf8(s.shot), lower.rgba.data(), lower.width, lower.height)) {
        CT_LOG_WARN(Gfx, "second screen preview: cannot write {}", s.shot);
    }
}

} // namespace second_screen_preview
