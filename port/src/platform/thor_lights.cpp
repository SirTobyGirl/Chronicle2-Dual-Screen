#include "platform/thor_lights.hpp"

#include "platform/thor_settings.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>
#include <fcntl.h>
#include <jni.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <numbers>
#include <thread>

#include "log/log.hpp"
#include "thor_bridge.hpp"

namespace thor_lights {
namespace {

using Clock = std::chrono::steady_clock;

struct Colour {
    float r = 0, g = 0, b = 0; // 0 to 1, before the player's brightness
    bool  operator==(const Colour &) const = default;
};

// What a ring is to show.
struct Ring {
    Colour colour;
    bool   pulse = false; // breathes slowly, to be noticed; never quicker than this, for those whom flashing harms
    bool   operator==(const Ring &) const = default;
};

using Rings = std::array<Ring, 2>; // left, right

constexpr const char *kFiles[] = {"/sys/class/sn3112l/led/brightness", "/sys/class/sn3112r/led/brightness"};

constexpr Colour kMax{0.0f, 0.35f, 1.0f};
constexpr Colour kMonica{1.0f, 0.0f, 0.55f}; // rose: red is for danger
constexpr Colour kRidepod{0.0f, 0.9f, 0.6f};
constexpr Colour kMonster{0.55f, 0.0f, 1.0f};
constexpr Colour kLow{1.0f, 0.4f, 0.0f};
constexpr Colour kDanger{1.0f, 0.0f, 0.0f};

constexpr float kFadeSeconds = 0.5f;
constexpr float kPulseSeconds = 1.8f;
constexpr float kPulseLeast = 0.25f;

// Shared with the worker.
std::mutex              g_lock;
std::condition_variable g_changed;
std::thread             g_worker;
bool                    g_run = false;
Rings                   g_own;               // the player's
std::array<bool, 2>     g_on{};              // the rings switched on
float                   g_brightness = 0.0f; // the player's, 0 to 1
Rings                   g_wanted;

void WriteRing(int ring, const std::array<int, 3> &rgb) {
    char      text[32];
    const int length = std::snprintf(text, sizeof text, "1-%d:%d:%d", rgb[0], rgb[1], rgb[2]);
    const int file = open(kFiles[ring], O_WRONLY | O_CLOEXEC);
    if (file < 0) {
        return;
    }
    if (write(file, text, static_cast<size_t>(length)) != length) {
        CT_LOG_DEBUG(Menu, "lights: ring {} did not take {}", ring, text);
    }
    close(file);
}

std::array<int, 3> Levels(const Colour &colour, float brightness) {
    const auto level = [brightness](float part) {
        // The least brightness is a few steps of 255: a part that is there at all stays.
        return part <= 0.0f ? 0 : std::clamp(static_cast<int>(std::lround(part * brightness * 255.0f)), 1, 255);
    };
    return {level(colour.r), level(colour.g), level(colour.b)};
}

// Fades the rings to what is wanted, and writes them only when a level changes. Its own thread, as the light chip is slow to answer.
void Work() {
    std::unique_lock                  guard(g_lock);
    Rings                             shown = g_own, from = g_own, to = g_own;
    Clock::time_point                 began = Clock::now();
    std::array<std::array<int, 3>, 2> written{
        {{-1, -1, -1}, {-1, -1, -1}}
    };
    while (g_run) {
        const auto now = Clock::now();
        if (to != g_wanted) {
            from = shown;
            to = g_wanted;
            began = now;
        }
        const float                       seconds = std::chrono::duration<float>(now - began).count();
        const float                       part = std::min(seconds / kFadeSeconds, 1.0f);
        bool                              moving = part < 1.0f;
        std::array<std::array<int, 3>, 2> levels{};
        for (int i = 0; i < 2; i++) {
            const Colour &a = from[i].colour, &b = to[i].colour;
            shown[i].colour = {std::lerp(a.r, b.r, part), std::lerp(a.g, b.g, part), std::lerp(a.b, b.b, part)};
            float strength = g_brightness;
            if (to[i].pulse) {
                const float wave = 0.5f + (0.5f * std::cos(seconds / kPulseSeconds * 2.0f * std::numbers::pi_v<float>));
                strength *= kPulseLeast + ((1.0f - kPulseLeast) * wave);
                moving = true;
            }
            levels[i] = Levels(shown[i].colour, strength);
        }
        const std::array<bool, 2> on = g_on;
        guard.unlock();
        for (int i = 0; i < 2; i++) {
            if (on[i] && levels[i] != written[i]) {
                WriteRing(i, levels[i]);
                written[i] = levels[i];
            }
        }
        guard.lock();
        if (moving) {
            g_changed.wait_for(guard, std::chrono::milliseconds(50), [] { return !g_run; });
        } else {
            g_changed.wait(guard, [&to] { return !g_run || to != g_wanted; });
        }
    }
    for (int i = 0; i < 2; i++) {
        if (g_on[i]) {
            WriteRing(i, Levels(g_own[i].colour, g_brightness));
        }
    }
}

void Want(const Rings &rings) {
    const std::lock_guard guard(g_lock);
    if (g_wanted != rings) {
        g_wanted = rings;
        g_changed.notify_all();
    }
}

void Stop() {
    {
        const std::lock_guard guard(g_lock);
        if (!g_run) {
            return;
        }
        g_run = false;
        g_changed.notify_all();
    }
    g_worker.join();
}

Ring Of(jint colour) {
    return {
        .colour = {static_cast<float>(colour >> 16 & 255) / 255.0f, static_cast<float>(colour >> 8 & 255) / 255.0f, static_cast<float>(colour & 255) / 255.0f}
    };
}

bool Below(int now, int most, float share) { return most > 0 && static_cast<float>(now) <= static_cast<float>(most) * share; }

} // namespace

bool Available() {
    static const bool available = access(kFiles[0], W_OK) == 0 && access(kFiles[1], W_OK) == 0;
    return available;
}

void Tick() {
    static Uint64 checked = 0;
    const Uint64  now = SDL_GetTicks();
    if (!Available() || (checked != 0 && now - checked < 200)) {
        return;
    }
    checked = now;
    Rings own;
    {
        const std::lock_guard guard(g_lock);
        if (!g_run) {
            return;
        }
        own = g_own;
    }
    const Mode         mode = GetMode();
    const thor::Vitals vitals = mode == Mode::Off ? thor::Vitals{} : thor::ReadVitals();
    Rings              rings = own;
    if (mode == Mode::Full && vitals.form >= 0) {
        constexpr Colour kForms[] = {kMax, kMonica, kRidepod, kMonster};
        rings[0] = rings[1] = {.colour = kForms[std::min(vitals.form, 3)]};
    }
    if (vitals.fighting) {
        if (Below(vitals.hp, vitals.max_hp, 0.2f)) {
            rings[0] = rings[1] = {.colour = kDanger, .pulse = true};
        } else {
            if (Below(vitals.hp, vitals.max_hp, 0.4f)) {
                rings[0] = rings[1] = {.colour = kLow};
            }
            // Slot 0 is the right hand's weapon, and the right ring is 1.
            for (int slot = 0; slot < 2; slot++) {
                if (Below(vitals.whp[slot], vitals.max_whp[slot], 0.1f)) {
                    rings[1 - slot] = {.colour = kDanger, .pulse = true};
                } else if (Below(vitals.whp[slot], vitals.max_whp[slot], 0.25f)) {
                    rings[1 - slot] = {.colour = kLow, .pulse = true};
                }
            }
        }
    }
    static Rings last;
    if (rings != last) {
        last = rings;
        CT_LOG_INFO(Menu, "lights: form {} hp {}/{} whp {}/{} {}/{} -> left {:.2f} {:.2f} {:.2f}{} right {:.2f} {:.2f} {:.2f}{}", vitals.form, vitals.hp,
                    vitals.max_hp, vitals.whp[0], vitals.max_whp[0], vitals.whp[1], vitals.max_whp[1], rings[0].colour.r, rings[0].colour.g, rings[0].colour.b,
                    rings[0].pulse ? " pulse" : "", rings[1].colour.r, rings[1].colour.g, rings[1].colour.b, rings[1].pulse ? " pulse" : "");
    }
    Want(rings);
}

} // namespace thor_lights

// The activity is in front: these are the player's colours (0xRRGGBB), the rings switched on and the brightness.
extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoLights_nativeStart(
    JNIEnv *, jclass, jint left, jint right, jboolean left_on, jboolean right_on, jfloat brightness) {
    using namespace thor_lights;
    Stop();
    const std::lock_guard guard(g_lock);
    g_own = g_wanted = {Of(left), Of(right)};
    g_on = {left_on == JNI_TRUE, right_on == JNI_TRUE};
    g_brightness = std::clamp(brightness, 0.0f, 1.0f);
    if (!Available() || !(g_on[0] || g_on[1])) {
        return;
    }
    g_run = true;
    g_worker = std::thread(Work);
    static const bool at_exit = std::atexit(Stop) == 0;
    static_cast<void>(at_exit);
}

// It is not any more: returns once the player's colours are back.
extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoLights_nativeStop(JNIEnv *, jclass) { thor_lights::Stop(); }

#else

namespace thor_lights {

bool Available() { return false; }

void Tick() {}

} // namespace thor_lights

#endif

namespace thor_lights {

Mode GetMode() { return static_cast<Mode>(thor_settings::Lights()); }

void SetMode(Mode mode) { thor_settings::SetLights(static_cast<int>(mode)); }

} // namespace thor_lights
