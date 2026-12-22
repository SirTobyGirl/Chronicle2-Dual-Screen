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
5. **Ridepods** (they run in town: below). To do: a button on the bottom screen, picking parts, sounds, and what Monica rides.
6. **Golf** (Spheda): made for dungeon floors, so a course in town is the big one.

### The connection

A WebSocket through the server's Caddy (TLS, port 443), so no new port is opened. Ten small messages a second each way;
`server/hub/PROTOCOL.md` has them. TCP can stall for a moment on bad Wi-Fi: visitors are drawn a little in the past to cover it.

## The game's side

- **`online_visitor.cpp`**, one other player's character. `Load` follows `SetupMainUnit`'s town branch (body, clothes and shoes as
  skins, hat or armband and ribbon as parts) with 4 MiB, parts and a texture block of the visitor's own. It is not in the scene's
  slots, which feed photos, talking and events: `editctrl.cpp` steps and draws it beside them, lit as `CScene::DrawChara` does.
- **Pictures:** the town's texture table gets 8 blocks and 192 textures beyond retail's 221 and 350. `TownStarts` drops the
  visitors when the town makes its table anew, and they load again.
- **Looks are checked** (`Checked`): an item number from another player is used only when it is an item of that kind for that
  character; otherwise the usual clothes. No other file can be asked for.
- **Movement:** visitors are drawn 0.3 seconds late and moved between the places heard. After standing still, the way to the next
  place starts one message before it. Motions are sent as numbers of `kMotions`; Max and Monica share the names.
- **`online_hub.cpp`** speaks `PROTOCOL.md`, sends the player's own moves ten times a second while they change, and loads one visitor
  every 20 ticks. **`ChronicleTwoHub.java`** holds the TLS WebSocket on its own threads and connects again when it breaks.
- **To turn it on:** a file `online-hub-test` in the run directory (`files/` on the Thor) with the hub's address. Plain `ws://` only to
  127.0.0.1 (`adb reverse tcp:18080 tcp:18080`). Without the file nothing runs.

- **Texture names:** models find textures by name in every block, and two Maxes' have the same names. `Load` sets the texture
  manager's `name_suffix` to the visitor's own, as retail does for monsters and menu characters. Without it a Ridepod's Max wore
  the next Max's shirt.

### Ridepods

- A Ridepod is a visitor like any other: `LoadRidepod` follows `SetupMainUnit` and `SetupRobo` (the legs are the character; arm, body, Max,
  energy pack and hat hang on them). A look carries its four part numbers; four zeros mean on foot. `Checked` allows only parts of
  the right kind, and only Max has a seat.
- **The player's own** is a visitor too, slot 7, put where Max is with no delay. Max is not drawn, but goes on walking unseen inside it, so
  the town's controls, collision, doors and events are untouched. `online::Speed` makes him 1.6 times as fast.
- Motions: standing, walking and running with the endings for legs or tracks, by what the legs have.
- In and out with the bottom screen's Ridepod button or a press of the left stick (in the hub it no longer swaps Max and Monica);
  indoors the player is on foot.
- The camera follows half as far off again (`online::CameraDistance`, through the port's camera-distance setting, which takes the
  mouse wheel's place while riding); walls still pull it in.
- A save without a Ridepod gets the first part of each kind.

### Names and emotes

- `online_words.hpp`: 32 describing words, 32 nouns, 12 emotes, all in the overlay font's capitals (it has no `!`). The hub sends only
  numbers, so add words at the end.
- `online_label.cpp` draws them, after the town and before the messages (`online::DrawNames` in `editloop.cpp`), the nearest last. Names
  show within 700 units; an emote for four seconds. The 2D interpolation key moves them smoothly with their character.
- They are drawn as triangles: the renderer takes a quad across the edge of the original 4:3 picture for part of a fade and carries it on
  to the wide screen's edge (`FrameFlanks`), which smeared letters.
- An emote's gesture (talking, or shaking the head) takes the place of standing for two seconds; walking or riding shows the words only.
- Bottom screen, in the hub: the bar's three item buttons, no use in a town, are Emotes, Ridepod, and how many are here.

### On the Thor (2026-12-22, Palm Brinks, seven walkers from `server/hub/walker.py`)

- **No outlines on visitors.** With them 7 visitors ran at 17 FPS: each outlined part is drawn to a target of its own and copied back,
  and a tiled GPU pays for every switch. With `LoadPackNoLine` it is 60 FPS; stepping and drawing them takes the CPU 2.3 ms a tick.
- A visitor loads in 43 to 84 ms on the game thread, once: two or three dropped frames when someone arrives.
- Footsteps of visitors are off.
- An earlier test copied the player's own character (`CCharacter2::Copy`). A copy of an outlined part shares its `COutLineDraw`, so only
  one of the two showed a hat.
- **No outline on the player either** (`online::PlainPlayer`). The outlines are eight passes over the whole picture. In 4 starts of 15 the
  same work took the GPU 18.6 ms a picture instead of 11.7, for as long as the game ran: 42 FPS. Why the driver does so is not known. Nine
  starts of the plain town without the hub did not show it. Without the outline 10 starts of 10 settled at 9 ms.
- Eight on screen, four of them in Ridepods: 60 FPS. A Ridepod loads in 35 to 47 ms.
