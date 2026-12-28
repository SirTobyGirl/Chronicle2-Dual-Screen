#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "platform/scrambled_texture.hpp"

namespace {

// A smooth picture, so that any other order of its texels is rougher.
std::vector<uint8_t> Smooth(uint32_t width, uint32_t height) {
    std::vector<uint8_t> rgba;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            rgba.insert(rgba.end(), {static_cast<uint8_t>(x), static_cast<uint8_t>(y / 4), static_cast<uint8_t>((x + y) / 8), 255});
        }
    }
    return rgba;
}

std::vector<uint8_t> Shuffled(uint32_t width, uint32_t height, const std::vector<uint8_t> &rgba) {
    std::vector<uint8_t> out(rgba.size());
    for (std::size_t y = 0; y < height; y++) {
        for (std::size_t x = 0; x < width; x++) {
            const std::size_t swap = (((y + 2) >> 2) & 1) * 4;
            const std::size_t line = ((y / 4 * 4 / 2) + (y & 1)) & 7;
            const std::size_t to = y / 16 * 16 * width + x / 16 * 32 + line * width * 2 + ((x + swap) & 7) * 4 + ((y >> 1) & 1) + ((x >> 2) & 2);
            for (std::size_t c = 0; c < 4; c++) {
                out[to * 4 + c] = rgba[(y * width + x) * 4 + c];
            }
        }
    }
    return out;
}

} // namespace

TEST(ScrambledTexture, PutsTheFaceSheetsInOrder) {
    for (const uint32_t height : {876u, 680u, 748u}) {
        const auto picture = Smooth(128, height);
        auto       rgba = Shuffled(128, height, picture);
        ASSERT_NE(rgba, picture);
        EXPECT_TRUE(RepairScrambledTexture(128, height, rgba));
        EXPECT_EQ(rgba, picture);
        EXPECT_FALSE(RepairScrambledTexture(128, height, rgba)) << "already in order";
        EXPECT_EQ(rgba, picture);
    }
}

TEST(ScrambledTexture, LeavesOtherSizesAlone) {
    const auto picture = Smooth(128, 768);
    auto       rgba = Shuffled(128, 768, picture);
    const auto before = rgba;
    EXPECT_FALSE(RepairScrambledTexture(128, 768, rgba));
    EXPECT_FALSE(RepairScrambledTexture(128, 876, rgba)) << "not that many texels";
    EXPECT_EQ(rgba, before);
}
