# Online play (branch `online-ghost`)

## The plan (2026-12-22): a Palm Brinks hub

A place of its own beside the story: players run around Palm Brinks together, for fun.

- **In:** **Play Online** on the bottom screen at the title, with how many are online. No codes, no accounts: the hub finds a plaza
  with room. Out: back to the title.
- **Who:** Max or Monica in an outfit picked for the hub.
- **Saves:** the hub never loads or writes the player's saves. Everyone gets the same town, time and villagers.
- **Plazas** of 8. The fullest one with room fills first, so few players still meet; a new one opens when all are full.
- **Strangers:** no text anywhere. Names are made of the game's words ("Brave Porcuss"). Emotes from a set. Anyone can be hidden.
  Players reach only the server, so they never see each other's addresses.
- **An empty hub is no fun:** the villagers stay, the title shows who is about, and meet-up times can be announced.

### Order

1. **Ghost test** (done) and **another player's look** (done): the two sections below.
2. **The server** (`server/hub`, written and tested on the PC; not deployed): joins, positions, emotes, names.
3. **The game's side:** the connection, several visitors at once, names over heads, emotes, the title button, a hub session that
   cannot touch saves. Then a beta.
4. **Fishing** together: the town code already starts fishing (`SUBGAME_FISHING`, `editloop.cpp`).
5. **Ridepods:** nothing in the town code knows them; a test of its own first, as the ghost had.
6. **Golf** (Spheda): made for dungeon floors, so a course in town is the big one.

### The connection

A WebSocket through the server's Caddy (TLS, port 443), so no new port is opened. Ten small messages a second each way;
`server/hub/PROTOCOL.md` has them. TCP can stall for a moment on bad Wi-Fi: visitors are drawn a little in the past to cover it.

## Step 1: `online_ghost.cpp`

- **The character:** `CCharacter2::Copy` copies the player's loaded body and hat into a 32 MiB arena of the ghost's own (mapped,
  touched as used). What hung from the player hangs from the frame of the same name on the copy. The copy shares the player's
  motions and pictures, so `ResourcesLive` is checked every tick and the ghost is made again when they were reloaded.
- **Not a scene slot:** the scene's slots feed photos, talking and events. The ghost is stepped and drawn from
  `EditStepChara`, `EditDrawShadowChara` and `EditDrawChara` with the same lighting as `CScene::DrawChara`.
- **The stream:** a `Sample` every 3 ticks (ten a second): map, position, turn, motion set and number, flags, speed. Positions are
  interpolated; a jump of more than 200 units, another map or a running event hides or snaps the ghost.
- **To turn it on:** a file named `online-ghost-test` in the run directory (`files/` on the Thor) with `copy`, `max` or `monica`, then,
  if wanted, five item numbers to wear by `CHARA_EQUIP_SLOT` (`max 0 0 113 119 260`). Without the file nothing runs.

### On the Thor (2026-12-21, Palm Brinks, scripted walk)

- Made in 1.1 ms, 59 KiB for the body and hat. The street and the bridge ran at 53 to 60 FPS with both on screen; no crash.
- **The hat's outline:** an outlined part is drawn through its `COutLineDraw`. `Copy` clones only outlines with a texture number, so
  the hat's copy shared the player's object and only one of the two had a hat. The ghost keeps outlines of its own.

## Step 2: a visitor with a look of their own

- `Load` follows `SetupMainUnit`'s town branch (body, clothes and shoes as skins, hat or armband and ribbon as parts) with memory,
  a read buffer and parts of the visitor's own. What to send for it: the character and four item numbers.
- **Pictures:** the town's texture table gets 4 blocks and 64 textures beyond retail's 221 and 350; a visitor's go in block 221.
  `TownStarts` drops the visitor when the town makes its table anew, and they load again.
- **Motions** go by name: Max and Monica share the names, but the numbers may differ.
- **On the Thor (2026-12-21):** Monica in 82 ms and 800 KiB, a differently dressed Max in 40 ms and 761 KiB, one time each, on the game
  thread. That is two or three dropped frames when someone arrives; it should move to a worker or be spread out later.
