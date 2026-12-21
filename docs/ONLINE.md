# Online play (experiment, branch `online-ghost`)

Goal: friends see each other run around Palm Brinks, each in their own game. Visitors are ghosts: no collision, no effect on
villagers, items, the story, the time of day or saves. No text chat. The game plays normally without a connection.

## Steps

1. **Ghost test, no network** (runs on the Thor; doors, costume changes and Monica still to try): a second character plays the player's own movement three seconds late.
2. **Another player's look:** load Max or Monica in their own costume, not a copy of the player's character.
3. **Relay and room codes:** two players, then four, through a server, so players never see each other's addresses.
4. **Bottom screen:** who is here, dots on the map, emotes.

## Step 1: `online_ghost.cpp`

- **The character:** `CCharacter2::Copy` copies the player's loaded body and hat into a 32 MiB arena of the ghost's own (mapped,
  touched as used). What hung from the player hangs from the frame of the same name on the copy. The copy shares the player's
  motions and pictures, so `ResourcesLive` is checked every tick and the ghost is made again when they were reloaded.
- **Not a scene slot:** the scene's slots feed photos, talking and events. The ghost is stepped and drawn from
  `EditStepChara`, `EditDrawShadowChara` and `EditDrawChara` with the same lighting as `CScene::DrawChara`.
- **The stream:** a `Sample` every 3 ticks (ten a second): map, position, turn, motion set and number, flags, speed. Positions are
  interpolated; a jump of more than 200 units, another map or a running event hides or snaps the ghost.
- **To turn it on:** a file named `online-ghost-test` in the run directory (`files/` on the Thor). Without it nothing runs.

### On the Thor (2026-12-21, Palm Brinks, scripted walk)

- Made in 1.1 ms, 59 KiB for the body and hat. The street and the bridge ran at 53 to 60 FPS with both on screen; no crash.
- **The hat's outline:** an outlined part is drawn through its `COutLineDraw`. `Copy` clones only outlines with a texture number, so
  the hat's copy shared the player's object and only one of the two had a hat. The ghost keeps outlines of its own.
