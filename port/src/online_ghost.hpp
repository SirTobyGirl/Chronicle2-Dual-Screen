#pragma once

// Online play, steps 1 and 2 (docs/ONLINE.md): a second player's character in a town, drawn from a stream of samples. There is no
// network yet: the stream is the player's own movement, played back a few seconds late.
class CScene;

namespace online {

// Texture blocks the town's table has beyond retail's 221, and textures for them: visitors' pictures go there.
inline constexpr int kVisitorTextureBlock = 221;
inline constexpr int kVisitorTextureBlocks = 4;
inline constexpr int kVisitorTextures = 64;

// The town is loading: whatever was drawn from its last texture table goes.
void TownStarts();

// Called where the town steps and draws its own characters. All do nothing unless the test is on.
void GhostStep(CScene *scene);
void GhostDrawShadow(CScene *scene);
void GhostDraw(CScene *scene);

} // namespace online
