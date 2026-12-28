#pragma once

#include <cstdint>
#include <vector>

/**
 * Repairs an RGBA picture the disc conversion left in the PS2's shuffled 8-bit order. The converter unshuffles only pictures whose
 * height is a multiple of 16; four of the game's sheets of faces, for Monica (events 255 and 304) and Mint (240 and 732), are 876,
 * 680 or 748 lines high and stayed as they were. Repairing them here spares every player a new conversion.
 *
 * Whether a picture is shuffled shows in its pixels: put in order, a picture is far smoother. Pictures of any other
 * size, and those already in order, are left alone. Returns whether the picture was repaired.
 */
bool RepairScrambledTexture(uint32_t width, uint32_t height, std::vector<uint8_t> &rgba);
