#include "platform/thor_settings.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>

#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>

#include "platform/config.hpp"
#include "platform/paths.hpp"

namespace thor_settings {

namespace {

std::filesystem::path RunDir() {
    return (PathsSaveRoot() / "..").lexically_normal();
}

std::map<std::string, std::string> Read() {
    std::map<std::string, std::string> values;
    std::ifstream                      in(RunDir() / "thor-settings.txt");
    for (std::string line; std::getline(in, line);) {
        if (const auto eq = line.find('='); eq != std::string::npos) {
            values[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
    return values;
}

void Write(const std::string &key, const std::string &value) {
    auto values = Read();
    values[key] = value;
    std::ofstream out(RunDir() / "thor-settings.txt", std::ios::trunc);
    for (const auto &[k, v] : values) {
        out << k << "=" << v << "\n";
    }
}

// The three power modes as the game's own options.
struct PowerValues {
    double max_fps;
    bool   interpolation;
    float  render_scale;
};

constexpr PowerValues kPower[] = {
    {0.0,  true,  0.0f}, // High: the display's rate, interpolated; 3D at the display's lines
    {60.0, true,  0.0f}, // Normal: one frame a game tick
    {30.0, false, 1.0f}, // Saver: every other tick, at the PS2's 480 lines
};

} // namespace

Overlay GetOverlay() {
    if (!ConfigGet().show_fps) {
        return Overlay::Off;
    }
    return Read()["overlay"] == "details" ? Overlay::Details : Overlay::Fps;
}

void SetOverlay(Overlay overlay) {
    Write("overlay", overlay == Overlay::Details ? "details" : "fps");
    Config config = ConfigGet();
    config.show_fps = overlay != Overlay::Off;
    config.fps_detail = ConfigFpsDetail::Fps;
    ConfigChange(config);
}

std::string OverlaySuffix() {
    // Read once a second at most: PresentFpsText runs every frame.
    static Uint64      checked = 0;
    static std::string suffix;
    const Uint64       now = SDL_GetTicks();
    if (checked != 0 && now - checked < 1000) {
        return suffix;
    }
    checked = now;
    suffix.clear();
    if (GetOverlay() != Overlay::Details) {
        return suffix;
    }
    int                  percent = -1;
    const SDL_PowerState state = SDL_GetPowerInfo(nullptr, &percent);
    char                 piece[64];
    if (percent >= 0) {
        const bool charging = state == SDL_POWERSTATE_CHARGING || state == SDL_POWERSTATE_CHARGED;
        std::snprintf(piece, sizeof piece, "  BAT %d%s", percent, charging ? "+" : "");
        suffix += piece;
    }
    const std::time_t t = std::time(nullptr);
    std::tm           local{};
    localtime_r(&t, &local);
    std::snprintf(piece, sizeof piece, "  %02d:%02d", local.tm_hour, local.tm_min);
    suffix += piece;
    return suffix;
}

Power GetPower() {
    const Config &config = ConfigGet();
    for (int i = 0; i < 3; i++) {
        if (config.max_fps == kPower[i].max_fps && config.interpolation == kPower[i].interpolation &&
            config.render_scale == kPower[i].render_scale) {
            return static_cast<Power>(i);
        }
    }
    return Power::Custom;
}

void SetPower(Power power) {
    if (power == Power::Custom) {
        return;
    }
    const PowerValues &values = kPower[static_cast<int>(power)];
    Config             config = ConfigGet();
    config.max_fps = values.max_fps;
    config.interpolation = values.interpolation;
    config.render_scale = values.render_scale;
    ConfigChange(config);
}

bool AutoUpdate() {
    std::error_code error;
    return !std::filesystem::exists(RunDir() / "no-auto-update", error);
}

void SetAutoUpdate(bool on) {
    std::error_code error;
    if (on) {
        std::filesystem::remove(RunDir() / "no-auto-update", error);
    } else {
        std::ofstream(RunDir() / "no-auto-update") << "set on the Thor's Settings tab\n";
    }
}

bool Online() {
    return Read()["online"] != "off";
}

bool OnlineFlotsam() {
    static const bool flotsam = Read()["online_model"] == "flotsam"; // asked for every second
    return flotsam;
}

std::vector<uint8_t> OnlineKey() {
    const std::string    text = Read()["online_key"];
    std::vector<uint8_t> key;
    if (text.size() == 32 && text.find_first_not_of("0123456789abcdef") == std::string::npos) {
        for (std::size_t i = 0; i < text.size(); i += 2) {
            key.push_back(static_cast<uint8_t>(std::stoi(text.substr(i, 2), nullptr, 16)));
        }
    }
    return key;
}

void SetOnline(bool on) {
    Write("online", on ? "on" : "off");
}

} // namespace thor_settings

#else

namespace thor_settings {

Overlay GetOverlay() {
    return Overlay::Off;
}

void SetOverlay(Overlay) {}

std::string OverlaySuffix() {
    return {};
}

Power GetPower() {
    return Power::Custom;
}

void SetPower(Power) {}

bool AutoUpdate() {
    return true;
}

void SetAutoUpdate(bool) {}

bool Online() {
    return false;
}

void SetOnline(bool) {}

bool OnlineFlotsam() {
    return false;
}

std::vector<uint8_t> OnlineKey() {
    return {};
}

} // namespace thor_settings

#endif
