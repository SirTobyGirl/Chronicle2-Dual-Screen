#pragma once

// The light rings round the Thor's two sticks (docs/ANDROID_THOR.md). They show who is being played and warn: both when health is
// low, one when the weapon in that hand is about to break. The player's own colours and brightness come from Android's settings
// (ChronicleTwoLights.java) and are put back whenever the game is left. Rings the player has switched off stay off.
namespace thor_lights {

enum class Mode {
    Off,      // the player's own colours, always
    Warnings, // those, until something is low
    Full      // the character's colour, and the warnings
};
Mode GetMode();
void SetMode(Mode mode);

// Whether the device has the rings and the app may set them.
bool Available();

// Reads the game and tells the rings, a few times a second. Game thread, any loop.
void Tick();

} // namespace thor_lights
