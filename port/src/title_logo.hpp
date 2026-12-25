// "Dual Screen" under the game's logo on the title screen (docs/ANDROID_THOR.md).
#pragma once

namespace title_logo {

// Draws the line in the colours of the disc's logo, Dark Chronicle or Dark Cloud 2; alpha as the logo's, 0 to 0x80.
// Nothing without a lower screen, as on a PC.
void Draw(int alpha);

} // namespace title_logo
