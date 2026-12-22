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

1. **Another player's character** in town, with a look of their own (done).
2. **The server** (`server/hub`, written and tested on the PC; not deployed): joins, positions, emotes, names.
3. **The game's side:** the connection and several visitors at once (done, below); names over heads, emotes, the title button, a hub session that
   cannot touch saves. Then a beta.
4. **Fishing** together: the town code already starts fishing (`SUBGAME_FISHING`, `editloop.cpp`).
5. **Ridepods:** nothing in the town code knows them; a test of its own first, as the ghost had.
6. **Golf** (Spheda): made for dungeon floors, so a course in town is the big one.

### The connection

A WebSocket through the server's Caddy (TLS, port 443), so no new port is opened. Ten small messages a second each way;
`server/hub/PROTOCOL.md` has them. TCP can stall for a moment on bad Wi-Fi: visitors are drawn a little in the past to cover it.

## The game's side

- **`online_visitor.cpp`**, one other player's character. `Load` follows `SetupMainUnit`'s town branch (body, clothes and shoes as
  skins, hat or armband and ribbon as parts) with 4 MiB, parts and a texture block of the visitor's own. It is not in the scene's
  slots, which feed photos, talking and events: `editctrl.cpp` steps and draws it beside them, lit as `CScene::DrawChara` does.
- **Pictures:** the town's texture table gets 7 blocks and 168 textures beyond retail's 221 and 350. `TownStarts` drops the
  visitors when the town makes its table anew, and they load again.
- **Looks are checked** (`Checked`): an item number from another player is used only when it is an item of that kind for that
  character; otherwise the usual clothes. No other file can be asked for.
- **Movement:** visitors are drawn 0.3 seconds late and moved between the places heard. After standing still, the way to the next
  place starts one message before it. Motions are sent as numbers of `kMotions`; Max and Monica share the names.
- **`online_hub.cpp`** speaks `PROTOCOL.md`, sends the player's own moves ten times a second while they change, and loads one visitor
  every 20 ticks. **`ChronicleTwoHub.java`** holds the TLS WebSocket on its own threads and connects again when it breaks.
- **To turn it on:** a file `online-hub-test` in the run directory (`files/` on the Thor) with the hub's address. Plain `ws://` only to
  127.0.0.1 (`adb reverse tcp:18080 tcp:18080`). Without the file nothing runs.

### On the Thor (2026-12-22, Palm Brinks, seven walkers from `server/hub/walker.py`)

- **No outlines on visitors.** With them 7 visitors ran at 17 FPS: each outlined part is drawn to a target of its own and copied back,
  and a tiled GPU pays for every switch. With `LoadPackNoLine` it is 60 FPS; stepping and drawing them takes the CPU 2.3 ms a tick.
- A visitor loads in 43 to 84 ms on the game thread, once: two or three dropped frames when someone arrives.
- Footsteps of visitors are off.
- An earlier test copied the player's own character (`CCharacter2::Copy`). A copy of an outlined part shares its `COutLineDraw`, so only
  one of the two showed a hat.
