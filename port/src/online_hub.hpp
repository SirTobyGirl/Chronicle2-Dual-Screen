#pragma once

// The Palm Brinks hub (docs/ONLINE.md): the others in the plaza, from server/hub, drawn in the town. Off unless the run
// directory has a file online-hub-test with the hub's address.
#include <string>
#include <utility>
#include <vector>

class COutLineDraw;
class CScene;

namespace online {

// The town is loading, and makes its texture table anew: what was drawn from the last one goes.
void TownStarts();

// Before the town steps the player's character: an emote's gesture takes the place of standing.
void Gesture(CScene *scene);

// While it lives, the player's character in the hub is drawn without its outline, as the visitors are. Its outlines take eight
// passes over the whole picture, which about one start in four the Thor's driver does at four times their usual cost: 42 FPS.
class PlainPlayer {
public:
    explicit PlainPlayer(CScene *scene);
    ~PlainPlayer();
    PlainPlayer(const PlainPlayer &) = delete;
    PlainPlayer &operator=(const PlainPlayer &) = delete;

private:
    std::vector<std::pair<COutLineDraw *, float>> widths_;
};

// Where the town steps and draws its own characters.
void Step(CScene *scene);
void DrawShadows(CScene *scene);
void Draw(CScene *scene);
// The names and what is being said: after the whole town, so that nothing of it covers them.
void DrawNames(CScene *scene);

// Whether the hub is on. The press that changes between Max and Monica is the Ridepod's here.
bool InHub();

// Whether the player is in their Ridepod: drawn in place of Max, who goes on walking unseen inside it.
bool Riding();
// How much faster than on foot.
float Speed();
// How much further off the camera follows.
float CameraDistance();

// For the bottom screen.
struct Status {
    bool        connected = false;
    int         here = 0; // in this plaza, the player too
    std::string name;     // what the others see over the player's head
};

Status GetStatus();
void   ToggleRidepod();
void   Say(int emote); // kEmotes

} // namespace online
