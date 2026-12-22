#pragma once

class mgCTexture;
enum class MgTextureColorMode {
    IconHighlight,
    Grey,
    Sepia,
    PartyLocked
};
mgCTexture *MgTextureCreateColorVariant(const mgCTexture *source, char *name, MgTextureColorMode mode);
// Takes the colour out of a texture itself, evenly, unlike the variants' 16 steps.
void        MgTextureMakeGrey(mgCTexture *texture);
void        MgTextureSetDrawVariant(const mgCTexture *source, mgCTexture *variant);
mgCTexture *MgTextureDrawVariant(mgCTexture *source);
