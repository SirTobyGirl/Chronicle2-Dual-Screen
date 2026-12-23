#include "platform/thor_settings.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <utility>

#include "log/log.hpp"
#include "online_words.hpp"
#include "platform/config.hpp"
#include "platform/paths.hpp"
#include "sce/threads.hpp"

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
    {60.0, true,  0.0f}, // Standard: 60, full resolution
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

    // Java is asked for the battery, and a loading screen draws this text from a PS2 thread's stack.
    struct {
        int            percent = -1;
        SDL_PowerState state = SDL_POWERSTATE_UNKNOWN;
    } power;

    KzRunOnMainStack(
        [](void *out) {
            auto &into = *static_cast<decltype(power) *>(out);
            into.state = SDL_GetPowerInfo(nullptr, &into.percent);
        },
        &power);
    const auto [percent, state] = power;
    char piece[64];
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

namespace {

std::string g_started_driver;

} // namespace

void Prepare() {
    std::error_code error;
    std::string     driver;
    if (std::ifstream(RunDir() / "driver-choice.txt") >> driver) {
        Config config = ConfigGet();
        config.gpu_driver = driver == "system" ? "" : driver;
        ConfigChange(config);
        std::filesystem::remove(RunDir() / "driver-choice.txt", error);
        CT_LOG_INFO(Gfx, "gpu driver: {} chosen before the start", driver);
    }
    if (Read()["power"].empty()) {
        if (GetPower() == Power::High) {
            // How the game came, not a choice.
            SetPower(Power::Standard);
        } else if (GetPower() == Power::Custom) {
            // Set in the game's options, where these are locked now (options/rows.cpp): the mode nearest to it.
            const double fps = ConfigGet().max_fps;
            SetPower(fps <= 0 || fps > 60 ? Power::High : fps <= 30 ? Power::Saver
                                                                    : Power::Standard);
        }
        Config config = ConfigGet();
        config.present_mode = ConfigPresentMode::Fifo;
        ConfigChange(config);
        Write("power", "asked"); // from now on High is a choice, and a config.json edited by hand is left alone
    }
    g_started_driver = ConfigGet().gpu_driver;
}

const std::string &StartedDriver() { return g_started_driver; }

void StartedWell() {
    std::error_code error;
    std::filesystem::remove(RunDir() / "driver-start.txt", error);
}

namespace {

int g_lights = -1; // read once: asked for several times a second

} // namespace

int Lights() {
    if (g_lights < 0) {
        const std::string text = Read()["lights"];
        g_lights = text == "off" ? 0 : text == "warnings" ? 1
                                                          : 2;
    }
    return g_lights;
}

void SetLights(int mode) {
    g_lights = mode;
    Write("lights", mode == 0 ? "off" : mode == 1 ? "warnings"
                                                  : "full");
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

namespace {

std::filesystem::path FlairMark(int flair) { return RunDir() / ("flair-" + std::to_string(flair)); }

bool Marked(int flair) {
    std::error_code failed;
    if (std::filesystem::exists(FlairMark(flair), failed)) {
        return true;
    }
    if (flair == online::kBugHunter) { // reports sent before there were marks left a copy
        for (const auto &file : std::filesystem::directory_iterator(RunDir() / "sent_reports", failed)) {
            if (file.path().extension() == ".zip") {
                return true;
            }
        }
    }
    return false;
}

struct Flairs {
    std::array<bool, online::kFlairs> has{};
    int                               shown = 0;
    Uint64                            read = 0;
};

Flairs g_flairs;

const Flairs &GetFlairs() {
    if (g_flairs.read == 0 || SDL_GetTicks() - g_flairs.read > 1000) { // drawn every frame
        std::string picked = Read()["flair"];
        if (picked.empty()) {
            std::ifstream(RunDir() / "flair-newest") >> picked;
        }
        g_flairs.shown = 0;
        for (int flair = 1; flair < online::kFlairs; flair++) {
            const bool has = Marked(flair);
            g_flairs.has[static_cast<std::size_t>(flair)] = has;
            if (has && (picked == std::to_string(flair) || (picked.empty() && flair == online::kBugHunter))) {
                g_flairs.shown = flair;
            }
        }
        g_flairs.read = std::max<Uint64>(SDL_GetTicks(), 1);
    }
    return g_flairs;
}

} // namespace

int OnlineFlair() { return GetFlairs().shown; }

bool HasFlair(int flair) { return flair > 0 && flair < online::kFlairs && GetFlairs().has[static_cast<std::size_t>(flair)]; }

void StepFlair(int direction) {
    int flair = OnlineFlair();
    do {
        flair = (flair + direction + online::kFlairs) % online::kFlairs;
    } while (flair != 0 && !HasFlair(flair));
    Write("flair", std::to_string(flair));
    g_flairs.read = 0;
}

void SetOnline(bool on) {
    Write("online", on ? "on" : "off");
}

void Season() {
    static bool done = false;
    if (std::exchange(done, true)) {
        return;
    }
    std::tm end{};
    end.tm_year = 2027 - 1900;
    end.tm_mday = 2; // the first moment of 2 January 2027, by the device's clock
    end.tm_isdst = -1;
    if (std::time(nullptr) >= std::mktime(&end) || HasFlair(online::kDiamond)) {
        return;
    }
    std::ofstream(FlairMark(online::kDiamond)).flush();
    // Shown until the player picks another.
    std::ofstream(RunDir() / "flair-newest", std::ios::trunc) << online::kDiamond;
    g_flairs.read = 0;
    CT_LOG_INFO(Menu, "flair: the season's diamond");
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

void Prepare() {}

void StartedWell() {}

const std::string &StartedDriver() {
    static const std::string none;
    return none;
}

int Lights() {
    return 0;
}

void SetLights(int) {}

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

int OnlineFlair() {
    return 0;
}

bool HasFlair(int) {
    return false;
}

void StepFlair(int) {}

void Season() {}

} // namespace thor_settings

#endif
