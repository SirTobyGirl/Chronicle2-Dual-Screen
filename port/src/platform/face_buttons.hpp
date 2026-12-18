#pragma once

#include <string>

// Android: the colours the A/B/X/Y prompts are drawn in, matching the Thor's face-button caps. The Thor draws the
// Xbox glyph style, and glyphs/xbox.png is replaced by glyphs/thor_<choice>.png. The choice lives in face-buttons.txt
// beside config.json (asked on first start by ChronicleTwoSetupActivity), never in a save. docs/ANDROID_THOR.md.
// Off Android there is nothing to do.
namespace face_buttons {

// "white", "black" or "rainbow"; empty when not chosen.
std::string Current();
// Switches to the next (direction 1) or previous choice and redraws the prompts.
void Step(int direction);
// Changes whenever the prompts' art changes, so textures holding glyphs are rebuilt.
std::string Tag();

} // namespace face_buttons
