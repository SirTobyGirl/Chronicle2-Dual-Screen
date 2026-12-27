// The lower screen on a PC, for looking at it without the handheld and for recording footage (docs/ANDROID_THOR.md). Off
// unless DC2_SECOND_SCREEN is set; the Android build has the real one.
#pragma once

namespace second_screen_preview {

// After each game frame, outside any recording.
void Tick(int frame, bool last);

} // namespace second_screen_preview
