# Online play (branch `online-ghost`)

## The plan (decided by the user, 2026-12-22): others in the story's Palm Brinks

It replaces a hub beside the story, planned earlier the same day. In their own game, players see others who are in Palm Brinks now.

- **Title menu:** **Online Features: On/Off**, on by default, and under it what being on means. Kept in `thor-settings.txt`, never in a save.
- **Only in Palm Brinks** is there a connection. No server or no network: the game goes on as ever and says nothing.
- **Seeing and set phrases only.** Nobody can touch another's items, quests, villagers, time of day or saves. Others are walked through.
- **Strangers:** no text anywhere. Names are made of the game's words ("Brave Porcuss"). Anyone can be hidden (to do). Players reach only
  the server, so they never see each other's addresses.
- **Plazas** of 8. The fullest one with room fills first; a new one opens when all are full.
- **Ghosts:** with nobody there, up to three walks recorded from earlier players, grey and see-through (or solid grey if that looks
  wrong), silent, not counted, gone when a real player comes. The server keeps the newest 50 or so, three minutes at most, without long
  pauses; the Thor remembers which are its own and skips them. The note at the title must then say so.
- **Put aside:** Ridepods in town (`online::kRidepods`, off; the code stays), fishing, golf.

### Order

1. **The title option, and the connection only in Palm Brinks** (done, below).
2. **Chat:** the set phrases on the bottom screen, which already work, under that name.
3. **Ghosts:** the look first, then recording and playing.
4. **Story saves:** cutscenes, doors, shops, changing characters, losing Wi-Fi.
5. **The user's server**, then a second real player.
6. **One release** with all of it.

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
- **The address** is the build's: `CHRONICLE_HUB_URL=wss://host/hub ./build-android.sh profile`. Without one the title menu has no
  Online Features and nothing runs, as on the PC. `release-apk.sh` refuses a `ws://` one. A file `online-hub-test` in the run directory
  (`files/` on the Thor) gives another address. Plain `ws://` only to 127.0.0.1 (`adb reverse tcp:18080 tcp:18080`).

- **Texture names:** models find textures by name in every block, and two Maxes' have the same names. `Load` sets the texture
  manager's `name_suffix` to the visitor's own, as retail does for monsters and menu characters. Without it a Ridepod's Max wore
  the next Max's shirt.

### The title option and joining

- The row takes the place of retail's hard disk installer, fifth, which PAL never shows (`TITLE_MENU_ONLINE`, `title.cpp`). Its plate is the
  Extras one, lettered by `DrawTitleOnline` in the five languages.
- `online::Step` (the town) joins; `online::Watch` (`PumpHost`, every pass of every loop) leaves once the player is in another town, a
  dungeon or the title. Palm Brinks is five joined maps, 10 to 14 (`InPalmBrinks`): people in different ones see each other.
- While a menu is open the town does not read. Of the messages that wait, old positions are dropped first, never who came or went.
- When the game has not run for 30 seconds (the Thor sleeps) the connection closes, and opens again when it runs.
- The bottom screen has the online buttons only while in a plaza. The player's outline is left out only while others are there.
- On the Thor (2026-12-22): off, nothing connects. On: joined, changed to Monica, a menu for 80 seconds, slept 50 seconds (left and came
  back), Palm Brinks to Sindain and back, then a dungeon; the hub absent, up, down and up again. All as meant, by a temporary probe in
  `editloop.cpp` that called the game's own travel code. The first dungeon floor is 44 FPS with online on or off.
- PC: the touched files pass a syntax check; `./build.sh` needs podman or docker, which this machine lacks. The new font test was not run.

### Ridepods (off: `online::kRidepods`)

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
