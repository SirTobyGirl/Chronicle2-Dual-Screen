#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The AYN Thor's own settings, shown on the lower screen's Settings tab (thor_panel.cpp). Those that are the game's
// (frame cap, interpolation, 3D resolution, the FPS counter, autosave, skip intro) stay in config.json, so the PC port
// reads the same file; the rest are Thor-only and live beside it, never in a save: thor-settings.txt (key=value lines),
// face-buttons.txt (face_buttons.hpp) and the updater's no-auto-update marker. docs/ANDROID_THOR.md.
namespace thor_settings {

// The top screen's counter: Off, FPS alone, or Details (FPS, battery and the time).
enum class Overlay {
    Off,
    Fps,
    Details
};
Overlay GetOverlay();
void    SetOverlay(Overlay overlay);
// What PresentFpsText adds after the frame rate: the battery and the time in Details, else nothing.
std::string OverlaySuffix();

// At start, once config.json is read: takes up what the app chose before the game ran (ChronicleTwoDriver.java's graphics driver) and,
// the first time, moves a player still on the old default from High to Standard, and one with values of their own to the nearest mode.
void Prepare();
// Once the game has played for a few seconds: the graphics driver works (ChronicleTwoDriver.java counts the starts it did not).
void StartedWell();
// The graphics driver this session was started with; a change of video.gpu_driver waits for the next one.
const std::string &StartedDriver();

// How hard the Thor works: High (the display's rate, interpolated, full resolution), Standard (60 FPS, each image drawn once:
// present.cpp) or Saver (30 FPS, the PS2's 480 lines). Custom when config.json was edited to something else (the game's own options are locked).
enum class Power {
    High,
    Standard,
    Saver,
    Custom
};
Power GetPower();
void  SetPower(Power power);

// The stick lights (thor_lights.hpp): 0 off, 1 warnings only, 2 full, as it comes.
int  Lights();
void SetLights(int mode);

// Whether the app looks for a new build on GitHub at start (ChronicleTwoUpdater.java).
bool AutoUpdate();
void SetAutoUpdate(bool on);

// Whether the player meets others in town (docs/ONLINE.md): the title menu's Online Features. On until turned off.
bool Online();
void SetOnline(bool on);
// Whether others see the player as Flotsam: online_model=flotsam in thor-settings.txt, which no menu offers.
bool OnlineFlotsam();
// online_key: 32 hexadecimal digits, by which the hub knows someone with a name of their own. Empty for everyone else. A secret:
// never logged, sent only to the hub.
std::vector<uint8_t> OnlineKey();
// The mark beside the player's name (online::Flair). ChronicleTwoFlair.java gives them: for a crash report sent from this device,
// and for answering "Enjoying the app?". The first shows by itself; a thumb only once the player picks it.
int  OnlineFlair();
bool HasFlair(int flair);
void StepFlair(int direction);
// The player is in a town or a dungeon: until the season ends that earns the diamond, which is theirs to keep.
void Season();

} // namespace thor_settings
