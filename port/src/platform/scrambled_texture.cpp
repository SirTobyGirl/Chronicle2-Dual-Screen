#include "platform/scrambled_texture.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {

// Where the PS2 keeps a texel of an 8-bit picture uploaded as 32-bit pixels at half the size (kazarov's textures.rs, swizzled_index).
std::size_t ShuffledIndex(std::size_t x, std::size_t y, std::size_t width) {
    const std::size_t block = (y & ~std::size_t{15}) * width + (x & ~std::size_t{15}) * 2;
    const std::size_t swap = (((y + 2) >> 2) & 1) * 4;
    const std::size_t line = (((y & ~std::size_t{3}) >> 1) + (y & 1)) & 7;
    return block + line * width * 2 + ((x + swap) & 7) * 4 + ((y >> 1) & 1) + ((x >> 2) & 2);
}

// The sum of the steps between neighbouring texels.
uint64_t Roughness(uint32_t width, uint32_t height, const std::vector<uint8_t> &rgba) {
    uint64_t          sum = 0;
    const std::size_t row = std::size_t{width} * 4;
    for (std::size_t at = row; at < row * height; at++) {
        sum += static_cast<uint64_t>(std::abs(rgba[at] - rgba[at - row]));
        if (at % row >= 4) {
            sum += static_cast<uint64_t>(std::abs(rgba[at] - rgba[at - 4]));
        }
    }
    return sum;
}

} // namespace

bool RepairScrambledTexture(uint32_t width, uint32_t height, std::vector<uint8_t> &rgba) {
    // Whole blocks were unshuffled by the converter; the layout itself needs whole columns, four lines high.
    if (width == 0 || width % 16 != 0 || height < 16 || height % 16 == 0 || height % 4 != 0 ||
        rgba.size() != std::size_t{width} * height * 4) {
        return false;
    }
    std::vector<uint8_t> ordered(rgba.size());
    for (std::size_t y = 0; y < height; y++) {
        for (std::size_t x = 0; x < width; x++) {
            std::memcpy(&ordered[(y * width + x) * 4], &rgba[ShuffledIndex(x, y, width) * 4], 4);
        }
    }
    if (Roughness(width, height, ordered) * 2 >= Roughness(width, height, rgba)) {
        return false;
    }
    rgba = std::move(ordered);
    return true;
}
