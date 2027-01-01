#pragma once

// Other players in town (docs/ONLINE.md), from server/hub, drawn in the town of the player's own game. The title menu
// turns it on and off. The address is the build's own; a file online-hub-test in the run directory gives another.
#include <string>
#include <vector>

class CScene;

namespace online {

// Whether this build has a hub to join: without one the title menu does not offer it.
bool        Available();
bool        Enabled();
std::string HubAddress();
void        SetEnabled(bool on);

// Every pass of the game's loops, outside a frame: leaves when the player is no longer in the town that was joined.
void Watch();

// The town is loading, and makes its texture table anew: what was drawn from the last one goes.
void TownStarts();

// Before the town steps the player's character: an emote's gesture takes the place of standing.
void Gesture(CScene *scene);

// Where the town steps and draws its own characters.
void Step(CScene *scene);
void DrawShadows(CScene *scene);
void Draw(CScene *scene);
// The names and what is being said: after the whole town, so that nothing of it covers them.
void DrawNames(CScene *scene);

// Whether the player is in a plaza now.
bool InHub();

// Whether the player is in their Ridepod, or Monica is a monster: drawn in place of them, who go on walking unseen inside it.
bool Riding();
// Whether what they ride, or would, is Monica's monster.
bool AsMonster();
// How much faster than on foot.
float Speed();
// How much further off the camera follows.
float CameraDistance();

// For the bottom screen.
struct Status {
    bool        connected = false;
    int         here = 0; // in this plaza, the player too
    std::string name;     // what the others see over the player's head
    int         group = 0;
    bool        known = false; // a name of their own, in gold
};

Status GetStatus();

// Who is within sight in town, the nearest first, players and ghosts: to be kept as a partner for the dungeons (partner.hpp).
struct Person {
    std::string name;
    bool        known = false; // by a name of their own
    bool        ghost = false;
    int         chara = 0; // and what they wear, as in Look
    int         arm = 0, head = 0, feet = 0, clothes = 0;
};

std::vector<Person> People(std::size_t most);

// The town's plazas, to meet a friend in: players only, ghosts make way. Asked for again while this is called.
struct Group {
    int number;
    int players;
};

// The players of this group, ghosts left out: the player first, then the others by name.
struct Member {
    std::string name;
    std::string place; // the game's name for where they are; empty until they have been heard from
    bool        you = false;
};

std::vector<Member> Members();

inline constexpr int      kGroupSize = 8;
const std::vector<Group> &Groups();
void                      ChangeGroup(int number); // 0 for a new one

// The Ridepod in town, online or not: for Max, out of doors in the towns of TownOf, once the story has given it to him. The same
// for Monica's monster once she has a badge.
enum class Ride {
    No,      // no button: not here, not him, or not yet
    Waiting, // a button that does nothing now: indoors, or a scene
    Ready
};
Ride RidepodOffer();
void ToggleRidepod();
void Say(int emote); // kEmotes

} // namespace online
