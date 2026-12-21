#pragma once

// Online play, step 1 (docs/ONLINE.md): a second player's character in a town, drawn from a stream of samples. There is no
// network yet: the stream is the player's own movement, played back a few seconds late.
class CScene;

namespace online {

// Called where the town steps and draws its own characters. All do nothing unless the test is on.
void GhostStep(CScene *scene);
void GhostDrawShadow(CScene *scene);
void GhostDraw(CScene *scene);

} // namespace online
