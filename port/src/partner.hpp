#pragma once

// A partner in the dungeon (docs/ONLINE_DUNGEONS.md): a copy of someone met in town, moved by this game. They follow the player, fight
// what the player has locked on to, and cannot be hurt. Not one of the scene's characters, and nothing of them is in a save.
class CColPrim;
class CScene;

namespace partner {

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
