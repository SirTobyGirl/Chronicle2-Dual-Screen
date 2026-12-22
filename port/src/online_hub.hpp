#pragma once

// The Palm Brinks hub (docs/ONLINE.md): the others in the plaza, from server/hub, drawn in the town. Off unless the run
// directory has a file online-hub-test with the hub's address.
class CScene;

namespace online {

// The town is loading, and makes its texture table anew: what was drawn from the last one goes.
void TownStarts();

// Where the town steps and draws its own characters.
void Step(CScene *scene);
void DrawShadows(CScene *scene);
void Draw(CScene *scene);

// Whether the hub is on. The press that changes between Max and Monica is the Ridepod's here.
bool InHub();

// Whether the player is in their Ridepod: drawn in place of Max, who goes on walking unseen inside it.
bool Riding();
// How much faster than on foot.
float Speed();

} // namespace online
