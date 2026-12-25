#include "title_logo.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "log/log.hpp"
#include "menudraw.hpp"
#include "mg_drawprim.hpp"
#include "mglib.hpp"
#include "platform/datapacks.hpp"
#include "render/primitive_submission.hpp"
#include "render/renderer.hpp"
#include "title/dual_screen.hpp" // generated from port/assets/title, which scripts/title/dual_screen_logo.py draws

namespace title_logo {
namespace {

// The pictures are drawn for a 1920x1080 screen; where their tops go on it, clear of each logo and of PUSH START.
constexpr float kScreenW = 1920.0f, kScreenH = 1080.0f;
constexpr float kTopChronicle = 628.0f, kTopCloud = 588.0f;

struct Logo {
    gfx::TextureHandle texture = gfx::kNullTexture;
    float              width = 0.0f, height = 0.0f, top = 0.0f;
};

bool HasLowerScreen() {
#ifdef __ANDROID__
    return true;
#else
    static const bool preview = std::getenv("DC2_SECOND_SCREEN") != nullptr;
    return preview;
#endif
}

Logo Load() {
    Logo logo;
    // Only the PAL disc has a language list.
    const bool                     cloud = !datapacks::Asset("textures/title/lang_select.json");
    const std::span<const uint8_t> png = cloud ? std::span<const uint8_t>(kDualScreenCloud) : std::span<const uint8_t>(kDualScreenChronicle);
    std::vector<uint8_t>           rgba;
    std::string                    error;
    uint32_t                       width = 0;
    uint32_t                       height = 0;
    if (!datapacks::DecodePng(png, width, height, rgba, error)) {
        CT_LOG_WARN(Menu, "title logo: {}", error);
        return logo;
    }
    gfx::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    if (texture != gfx::kNullTexture && gfx::UpdateTextureNow(texture, 0, 0, 0, width, height, rgba.data())) {
        logo = {.texture = texture, .width = static_cast<float>(width), .height = static_cast<float>(height), .top = cloud ? kTopCloud : kTopChronicle};
    }
    return logo;
}

} // namespace

void Draw(int alpha) {
    if (alpha <= 0 || !HasLowerScreen()) {
        return;
    }
    static const Logo logo = Load();
    if (logo.texture == gfx::kNullTexture) {
        return;
    }
    const float x = static_cast<float>(mgScreenWidth) / kScreenW;
    const float y = static_cast<float>(mgScreenHeight) / kScreenH;
    const float left = (kScreenW - logo.width) / 2.0f * x;
    const float right = (kScreenW + logo.width) / 2.0f * x;
    const float top = logo.top * y;
    const float bottom = (logo.top + logo.height) * y;

    mgCDrawPrim prim;
    SetSpriteEnv(&prim, MENU_SPRITE_ENV_TEXTURE);
    prim.Bilinear(1);
    prim.Begin(6);
    prim.Color(0x80, 0x80, 0x80, std::min(alpha, 0x80));
    std::uint8_t color[4];
    mgPortPrimColor(prim, color);
    const std::array<gfx::Vertex2D, 4> quad = {
        mgPortPrimVertex(prim, left, top, 0, 0, 0, color), mgPortPrimVertex(prim, right, top, 0, logo.width, 0, color),
        mgPortPrimVertex(prim, right, bottom, 0, logo.width, logo.height, color), mgPortPrimVertex(prim, left, bottom, 0, 0, logo.height, color)};
    gfx::TextureBinding binding;
    binding.texture = logo.texture;
    binding.filter = gfx::Filter::Linear;
    mgPortPrimSubmitTexture(prim, quad, binding);
    prim.End();
}

} // namespace title_logo
