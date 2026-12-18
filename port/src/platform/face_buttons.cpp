#include "platform/face_buttons.hpp"

#ifdef __ANDROID__

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>

#include "button_glyphs.hpp"
#include "platform/paths.hpp"

namespace face_buttons {

namespace {

constexpr std::array<std::string_view, 3> kChoices{"white", "black", "rainbow"};

std::filesystem::path RunDir() {
    return (PathsSaveRoot() / "..").lexically_normal();
}

std::filesystem::path ChoiceFile() {
    return RunDir() / "face-buttons.txt";
}

int &Generation() {
    static int generation = 0;
    return generation;
}

} // namespace

std::string Current() {
    std::string choice;
    std::ifstream(ChoiceFile()) >> choice;
    return std::ranges::find(kChoices, choice) == kChoices.end() ? std::string() : choice;
}

void Step(int direction) {
    const auto        it = std::ranges::find(kChoices, Current());
    const int         n = static_cast<int>(kChoices.size());
    const int         index = it == kChoices.end() ? (direction > 0 ? -1 : 0) : static_cast<int>(std::distance(kChoices.begin(), it));
    const std::string next(kChoices[static_cast<std::size_t>((index + direction + n) % n)]);

    const std::filesystem::path glyphs = RunDir() / "glyphs";
    std::error_code             error;
    std::filesystem::copy_file(glyphs / ("thor_" + next + ".png"), glyphs / "xbox.png",
                               std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return;
    }
    std::ofstream(ChoiceFile(), std::ios::trunc) << next << "\n";
    // The atlases load again from disk, and the tag change has MgTextureRefreshButtonGlyphs repaint the game's textures.
    ButtonGlyphsReset();
    ++Generation();
}

std::string Tag() {
    return Generation() == 0 ? std::string() : "|face" + std::to_string(Generation());
}

} // namespace face_buttons

#else

namespace face_buttons {

std::string Current() {
    return {};
}

void Step(int) {}

std::string Tag() {
    return {};
}

} // namespace face_buttons

#endif
