#pragma once

// Other players in Palm Brinks (docs/ONLINE.md), from server/hub, drawn in the town of the player's own game. The title menu
// turns it on and off. The address is the build's own; a file online-hub-test in the run directory gives another.
#include <string>
#include <utility>
#include <vector>

class COutLineDraw;
class CScene;

namespace online {

// In the town, but not in this version: getting in and out of a Ridepod.
inline constexpr bool kRidepods = false;

// Whether this build has a hub to join: without one the title menu does not offer it.
bool Available();
bool Enabled();
void SetEnabled(bool on);

// Every pass of the game's loops, outside a frame: joins when the player is in Palm Brinks and leaves when they are not.
void Watch();

// The town is loading, and makes its texture table anew: what was drawn from the last one goes.
void TownStarts();

// Before the town steps the player's character: an emote's gesture takes the place of standing.
void Gesture(CScene *scene);

// While it lives, the player's character is, when others are in town, drawn without its outline, as the visitors are. Its outlines take eight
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

// Whether the player is in a plaza now.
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
