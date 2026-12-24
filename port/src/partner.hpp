#pragma once

// A partner in the dungeon (docs/ONLINE_DUNGEONS.md): a copy of someone met in town, moved by this game. They follow the player, fight
// what the player has locked on to, and cannot be hurt. Not one of the scene's characters, and nothing of them is in a save.
#include <string>
#include <vector>

#include "online_hub.hpp"

class CColPrim;
class CScene;

namespace partner {

// The three who are kept, in partners.txt beside config.json: this Thor's, never in a save.
inline constexpr std::size_t kKept = 3;
inline constexpr float       kFull = 100.0f;

struct Card {
    online::Person who;
    float          energy = kFull; // full again on the next floor
};

const std::vector<Card> &Cards();
bool                     Keep(const online::Person &who); // false when there are three already, or they are one of them
void                     Drop(std::size_t card);

// In a dungeon: who comes along, one at a time. They go when their energy is spent, or when they are sent back.
void Call(std::size_t card);
void SendBack();
int  Called(); // the card of who is here, or -1

// The dungeon is loading and makes its texture table anew: who was drawn from the last one goes.
void DungeonStarts();

// One step of the dungeon in play. Elsewhere, as in a scene, Rest: they wait unseen.
void Step(CScene *scene);
void Rest();

void DrawShadow();
void Draw(CScene *scene);

// Whether a hit is the partner's, which the floor's conditions must not take for something the player did.
bool Hit(const CColPrim *prim);

} // namespace partner
