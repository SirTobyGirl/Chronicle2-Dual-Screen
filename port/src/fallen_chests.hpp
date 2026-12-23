#pragma once

// Chests of fallen adventurers (docs/ONLINE_DUNGEONS.md): who falls in a dungeon leaves a copy of something from their bag for others,
// and finds what others left on the same floor. The game's own treasure boxes hold them, so opening one is the game's. Nothing of it is in a save.
class CScene;

namespace fallen_chests {

// Every pass of the game's loops, outside a frame: the connection.
void Watch();
// Lets go of the connection, for the town to have.
void Release();

void DungeonStarts();
// One step of the dungeon in play.
void Step(CScene *scene);
// The player has fallen for good. Said again each step while they lie there.
void Fell();
// Whose chest it is, over those near the player.
void DrawNames(CScene *scene);

} // namespace fallen_chests
