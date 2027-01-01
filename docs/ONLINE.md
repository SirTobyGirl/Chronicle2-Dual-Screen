# Online play (branch `online-ghost`)

See also docs/ONLINE_DUNGEONS.md, the plan for the dungeons.

## The plan (decided by the user, 2026-12-22): others in the story's towns

It replaces a hub beside the story, planned earlier the same day. In their own game, players see others who are in the same town now.

- **Title menu:** **Online Features: On/Off**, on by default, and under it what being on means. Kept in `thor-settings.txt`, never in a save.
- **Only in six towns** is there a connection: Palm Brinks, Jurak Mall, Starlight Temple, Luna Lab, Gundorada Workshop and Sindain, with their houses (and since 2026-12-29 the opening's two places, below). Not in the
  other towns the player builds (the user's choice), stations but Sindain's, trains, dungeons or the story's own copies of a town. No server or no network: the game goes on as ever and says nothing.
- **Seeing and set phrases only.** Nobody can touch another's items, quests, villagers, time of day or saves. Others are walked through.
- **Strangers:** no text anywhere. Names are made of the game's words ("Brave Porcuss"). Anyone can be hidden (to do). Players reach only
  the server, so they never see each other's addresses.
- **Plazas** of 8, called groups in the game ("Groups", below).
- **Ghosts:** in every place players leave empty, walks recorded from earlier players, grey and see-through (or solid grey if that looks
  wrong), silent, not counted, gone when a real player comes. The server keeps the newest 50 or so, three minutes at most, without long
  pauses; the Thor remembers which are its own and skips them. The note at the title says so.
- **Put aside:** fishing and golf together. Ridepods are back (below).

### Order

1. **The title option, and the connection only in town** (done, below).
2. **Chat:** the set phrases on the bottom screen, and names that keep clear of each other (done, below).
3. **Ghosts:** the look, recording and playing (done, below).
4. **Story saves:** cutscenes, doors, shops, changing characters, a lost connection (done, below).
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

### The live server (2026-12-22)

- `wss://online.tobygames.duckdns.org/hub`, installed by `server/hub/install.sh` beside the crash collector: about 13 MB of memory. A move reaches
  another player in about 80 ms from the PC. The Thor joined over its own Wi-Fi, met three walkers and was known by its key.
- A release with online play: `CHRONICLE_HUB_URL=wss://online.tobygames.duckdns.org/hub` beside `CHRONICLE_CRASH_URL`. Don't run `walker.py` there for 20
  seconds or more: it would leave ghosts.

### The towns

- `TownOf` (`online_visitor.hpp`) gives a map's town by the game's own map numbers, houses included; the hello carries it. The hub keeps plazas and walks
  apart by town (`HUB_WALKS/<town>/`). Going to another town is leaving and joining.
- The future's towns can change with what the player has built, so a ghost may walk through what only this player has.
- **Shadows** only for the two nearest within 200 units (`kShadows`): each is a solid cast from the whole character, and six took the Thor's own
  driver five milliseconds a picture (Starlight Temple 43 FPS; 60 without).
- On the Thor (2026-12-22, own driver): with six more players round the start of each new town 60 FPS (lowest 58), 10 to 11 ms; a recorded walk
  came back as a ghost. Maps 101, 110 and 143 (houses) join their towns; 0, 16 and 22 join nothing. Doors in the new towns not tried.

### Sindain and its station (the user's wish, 2026-12-28)

- Town 7 for the hub (6 is the waiting room): maps 0 and 16 and the Dwarves' House, 71. The other towns the player builds stay out. **The hub has to know it first:** an
  older one closes the connection.
- The rooms of built houses (`BuiltHouse`) are the same maps in every such town, so `TownNow` keeps the town they were entered from.
- Everyone builds their own Sindain, so others can walk through what only this player has. While the player builds nobody is drawn; the others see them stand.
- The Ridepod and Monica's monster go there too, on foot in the building mode. Tried on the PC with seven walkers and their ghosts.

### The opening: a wave of ghosts (the user's wish, 2026-12-29)

- Two more towns for the hub: 8 the Channel Entrance (map 22), 9 Palm Brinks on the night the story begins (map 17, `m06`). **The hub has to know them first**, as
  with Sindain. A new game goes: the castle fight (130), the repair shop (86), then map 17. None of the first two is online. The tent (39, 40) was in town 1 already.
- **The wave** (`WAVES` in `hub.py`): nobody until the player has moved, so none pass unseen behind a scene; then a ghost every 0.4 to 1 second until the group is
  full, all begun so as to pass near that player. After that as in the towns.
- No Ridepod and no monster there (`RidesIn`).
- Tried on the PC with a hub of its own: scene 151 played, control at 10.6 s, seven ghosts in the 4.6 s after; seven beside the square's own eleven people;
  Palm Brinks, the tent and Sindain join as before. **Not known:** the Thor's frame rate there, and whether seven loads in five seconds (20 to 75 ms each on the
  PC) are felt: if so, a longer `WAVE_NEXT`, on the hub alone.
- Tried by the user on the Thor against this PC's hub (build 1459, "happy with the ghosts and online").
- **No seeded ghosts** (the user, 2026-12-29): both places begin empty and players' own walks fill them. The wave is as large as there are walks, up to seven.
- **Order:** the hub first, then the game.

### Groups, and ghosts in every empty place (2026-12-22)

- The user's worry: two friends in different plazas. Settings > **ONLINE SETTINGS** > **CHANGE GROUP**, or a tap on HERE, lists the town's groups with their
  players; a tap goes there, or to a new one. By itself a group gets six, so two places are left for friends. After a lost connection
  the game goes back to the group the player picked (`picked`).
- Ghosts fill the places players leave empty, beside players too, and make way one by one. One ghost at most of a name of someone's own, none while they are there. Seven on the Thor's own driver, two in Ridepods: 60 FPS,
  53.5 the lowest. A load stops the game for 30 to 90 ms, so a body stays after its owner has gone, for the next who looks the same (`Visitor::Fits`).
- **Fixed: with everyone standing still the connection went after 60 seconds.** The hub says nothing when nobody moves, and the game pinged only when it
  had nothing to send, but someone standing still says so every five seconds. It pings every ten now; 2.5 minutes stood on the Thor.

- One ghost per player in each town: the newest walk replaces their last, by the numbers the game already says as Mine, so no account is needed.
  On another device, or with the app's files gone, someone is new again.
- The user tried groups, fishing and losing the connection with the Thor and the Pixel on the live server: "looks great".

- **The first ghosts:** so that no town is empty at the start, the user walks about and `server/hub/seed.py` cuts it into some twenty ghosts with made-up names
  and clothes. `HUB_TAKES` keeps the whole of a visit, up to an hour, of someone with a name of their own only; nobody else's. Such ghosts are
  not of players, so do not say anywhere that every ghost is one.

  2026-12-22: 24 in Palm Brinks from 14 minutes of the user's.
- Three in four ghosts are picked to come within 400 units of a player, and begin eight seconds before that (`Walk.passes`). At random none came past the
  entrance in two minutes: the town is large and half the walks are in houses.
- The Pixel's abort at 14:04 that day, after a PS5 controller connected again, is probably the Java call from a worker's stack: see
  "Java calls from a PS2 thread's stack" in ANDROID_THOR.md.

### The diamond (2026-12-23)

- For whoever plays between the release after build 1345 and 1 January 2027 (the user's thanks to the first players): `flair-4`, given in a town or a dungeon by
  the device's clock (`thor_settings::Season`), shown until another is picked, kept for good. Older builds show no mark for it; the hub passes it on as it is.

### The Handy Stick and the Dark Cloud (2027-01-01)

- For having ICO Dual Screen on the same device (the user: for players who try it): `flair-5`, given by `ChronicleTwoFlair.lookForGames` as the game starts or comes
  back to the front, with no end date. It asks Android for the one package `io.github.sirtobygirl.ico`, named under `<queries>` in the manifest, so ICO needs no change.
  It sees that ICO is installed, not that it was played. Kept when ICO is removed, and shown until another is picked; someone who has picked a flair keeps that one.
- The picture is the game's own icon of the Handy Stick (item 9, cell 8 of `allitem_1.png`), read from the player's data as the bottom screen's are: none of the
  game's art is in the app. There is no stone bridge or wall among the icons: the georama's Bridge Block is a model only.
- While the diamond or the stick shows, the FLAIR row says what it was for: "Limited: first players, to 1 Jan 2027".
- `flair-6` is the same for Dark Cloud Dual Screen (`org.themoonpeople.chronicle`): the sword named Dark Cloud, item 57, cell 57 of the same sheet. Either app counts only
  when it is signed with this app's key, as upstream's Dark Cloud has the same package name.
- **HOW OTHERS SEE YOU**, under the rows of the online settings (the user's wish): the player's own name and flair, drawn by the code that draws them over a head
  (`online::DrawName`), as their own game shows the name nowhere else. In grey as YOUR NAME until they are in a town.
- Older builds show no mark for it; the hub passes it on as it is.

### The flairs, from the real prompts (2026-12-22, on the Thor)

- "Not really" and "Yes, I am" each unlocked both thumbs and showed neither: others got flair 0. A test crash (`--crash-test abort`), the app started from
  `ChronicleTwoSetupActivity` with `--ez chronicle.crash true`, and Send without saves: code 945HR, and others then got the beetle. The question
  about a crash belongs to that activity: started straight in `ChronicleTwoActivity` only the game's own notice shows.

### Ladders and the Ridepod

- Only four maps have ladder events (`lddr_b`, `lddr_t`): `d01e01` (a dungeon), `i04h03` (indoors), `s08` (the train) and `f01`. Map 25, Jurak Mall, loaded `f01_2`
  on the Thor, which has none, so no ladder was met where the Ridepod can go; what uses `f01` was not found. Should there be one, `RidepodOffer`
  puts Max on foot while `PortEditLadderMode` is set and back in after (not seen).
- The user leaves the other four towns without seeded ghosts on purpose: players are to feel the first there.

### Fishing

- Whoever fishes in a town is seen fishing: 21 motions from 16 on (`kFishing`), which Max has from `chara/c01_fishing.gltf`, loaded beside a visitor's own the
  first time one comes, and the rod (`chara/f_rod.gltf`) in his `gun_hand` as the fishing game puts it. Not the line, the float or the fish. Before,
  others saw him only stand. Monica does not fish. Flotsam does it with dynamite, by motions of his own.
- `walker.py --fish` stands and fishes. Seen on the Pixel.

### Two devices (2026-12-22)

- The user's Thor and their Pixel 7 Pro (Android 17, Mali-G710) met on the live server in Palm Brinks: about 60 FPS on the Pixel, "moves great and
  looks great". The renderer asks for `shaderClipDistance`, which Mali lacks: the Pixel has a private build without the clip planes
  (`gl_ClipDistance` in `mesh.vert` and `mesh_prog0.vert`, the requirement and the feature taken out), not in git. No lower screen there, so no chat.

### Flotsam

- `online_model=flotsam` in `thor-settings.txt` shows the player to others, and as a ghost, as Flotsam from Rainbow Falls: sooty, in his shorts, with a belt
  of dynamite (`event/e200/e206/e206_h_polcurse`, from the player's own disc like the rest). No menu offers it: made for the user's own Thor. The
  hub lets only the key below be him (`KEPT`); anyone else who sets it is Max to the others and as a ghost.
- He stands, walks with his bomb (running is that, hurried), talks and shouts by motions the model has. In the player's own game nothing changes.
- Loads in 33 to 40 ms. `walker.py --flotsam` brings one.

### A name of one's own

- **SirTobyGirl**, in gold and a little larger, on the player and the ghost: the user's, so that players know them (`kOwnNames`). The name cannot be
  taken by a setting: the hello carries the 16 secret bytes of `online_key` in `thor-settings.txt`, and the hub, which knows only their SHA-256
  (`HUB_OWN_NAMES`), answers with the name. A wrong key gets an ordinary name.
- The key is on the user's Thor and in `~/.local/share/chronicle-hub/` on the PC (readable by them only), with the `env` line for the server. Never in git,
  a log or a crash report.
- The overlay's font has capitals only; `online_label.cpp` has the six small letters the name needs. The bottom screen writes it in capitals.

### Flairs and the online settings

- A small mark before the name: a green beetle (**bug hunter**) once this device has sent a crash report, which shows by itself; a yellow **thumbs up** and a
  red **thumbs down** for answering "Enjoying Dark Chronicle DS?", either way. Both are earned and neither shows until the player picks it, and the
  question does not mention them, so that they sway nobody (the user's choice).
- `ChronicleTwoFlair.java` keeps them as files in the run directory (`flair-N`, and `flair-newest` for the one to show), so no server learns who sent
  what or said what until it is worn. Sent as a number in the look, checked by nobody: a thank-you, not a right.
- **Settings > ONLINE** on the bottom screen picks another or none (`flair` in `thor-settings.txt`), turns Online Features on or off at once, in town too,
  and opens the report form.
- Seen on the Thor: the three marks, the beetle on the gold name, picking each and none, off and on in town. Not tried: answering the
  question (this Thor does not ask any more), the form's button, and the mark coming from a crash report really sent.

### With a story save (2026-12-22, a copy of a Chapter 1 save, own driver, four or five walkers round the player)

- Loaded from the title's Continue: joined on arriving. The save menu, saving over the file and going on worked with others there. Between the
  files only the clocks and the play time differ. The player's own 426 files under `saves/` were the same before and after.
- Morton's Sundries: the others outside are gone inside and back after, by the game's own `EditGotoInterior` and `EditExitInterior`.
- The gate guards' scene (event 550) with walkers in its picture: nobody shows, and they are back when it ends. The Starbre walk (540), which goes on into
  another map, plays through.
- 53 to 57 FPS with four players and the two guards close before the camera; 60 elsewhere.
- Not tried: a door by hand with others at it, a second real player, Wi-Fi itself (the hub going away was, above).

### The title option and joining

- The row takes the place of retail's hard disk installer, fifth, which PAL never shows (`TITLE_MENU_ONLINE`, `title.cpp`). Its plate is the
  Extras one, lettered by `DrawTitleOnline` in the five languages.
- `online::Step` (the town) joins; `online::Watch` (`PumpHost`, every pass of every loop) leaves once the player is in another town, a
  dungeon or the title. Palm Brinks is five joined maps, 10 to 14 (`InPalmBrinks`): people in different ones see each other.
- While a menu is open the town does not read. Of the messages that wait, old positions are dropped first, never who came or went.
- When the game has not run for 30 seconds (the Thor sleeps) the connection closes, and opens again when it runs.
- The bottom screen has the online buttons only while in a plaza. 
- On the Thor (2026-12-22): off, nothing connects. On: joined, changed to Monica, a menu for 80 seconds, slept 50 seconds (left and came
  back), Palm Brinks to Sindain and back, then a dungeon; the hub absent, up, down and up again. All as meant, by a temporary probe in
  `editloop.cpp` that called the game's own travel code. The first dungeon floor is 44 FPS with online on or off.
- PC: the touched files pass a syntax check; `./build.sh` needs podman or docker, which this machine lacks. The new font test was not run.

### Ridepods in town (the user's choice, 2026-12-22: faster ways about, and to show them off)

- A button on the bottom screen, **online or not**, in the towns of `TownOf`: for Max, once the story has given him the Ridepod
  (`CheckQuickChange(USER_CHARA_ROBO)` in the party). The left stick still changes characters.
- **Out of it by itself** and back in after: indoors, in scenes and talks, on ladders, fishing (`RidepodOffer`: `No`, `Waiting`, `Ready`). Changing to Monica
  or leaving town ends the ride. The game's `InScene` decides, so scenes show Max on foot.
- **One is a visitor** like any other: `LoadRidepod` follows `SetupMainUnit` and `SetupRobo`. A look carries its four part numbers; four zeros mean on foot.
  `Checked` allows only parts of the right kind. **The player's own** is slot 7, put where Max is with no delay; Max is not drawn but goes on
  walking inside it, so controls, collision, doors and events are untouched. `online::Speed` makes him 1.6 times as fast.
- **Triggers:** those that start by walking into them have radii of 100 units or more in these towns; the Ridepod goes 8 a tick.
- **Sounds:** the player's own only: `CH_040` on `SND_PORT_CHARA`, as a dungeon has it, a port the town leaves empty. Max's own steps are off meanwhile.
- The camera follows half as far off again; walls still pull it in, so a Ridepod fades out before the camera is inside it.
- On the Thor: 60 FPS with four Ridepods and three walkers in Palm Brinks, Starlight Temple and Gundorada Workshop, 8.6 to 9.2 ms on its own driver.
  A shop, a question and back, seen. Not heard by anyone yet. Not tried: ladders, fishing, a story save that owns one.

### Monica's monster in town (the user's idea, 2026-12-28)
- The same button for Monica once she has the badge box and a badge: the monster she last changed into (`monster_id`), drawn over her as the Ridepod is over
  Max, by the same rules (herself indoors, in scenes, fishing; ended by changing to Max). Walking pace, camera and collision stay Monica's.
- Every monster of `monster_progress_tbl` loads (5 to 14 ms on the PC), and has standing, walking, running and talking under the town's own names.
- **The others see it too,** live and as her ghost (the user's choice: only of those who were one, not every ghost), from the build after 1409 on. It is sent in the
  look's Ridepod fields (`PROTOCOL.md`), so the live hub needed no change. Tried on the PC with a hub of its own, `walker.py --monsters`: four players, their
  ghosts, and an older build, which shows Monica.

### Names and emotes

- `online_words.hpp`: 32 describing words, 32 nouns, 12 emotes, all in the overlay font's capitals (it has no `!`). The hub sends only
  numbers, so add words at the end.
- `online_label.cpp` draws them, after the town and before the messages (`online::DrawNames` in `editloop.cpp`), the nearest last. Names
  show within 700 units; an emote for four seconds. The 2D interpolation key moves them smoothly with their character.
- They are drawn as triangles: the renderer takes a quad across the edge of the original 4:3 picture for part of a fade and carries it on
  to the wide screen's edge (`FrameFlanks`), which smeared letters.
- An emote's gesture (talking, or shaking the head) takes the place of standing for two seconds; walking or riding shows the words only.
- Labels keep off each other (`Arrange`): the nearest first, others lifted above; a name that would go more than two lines up is left out, what
  is said never is. The lift is eased, so names do not jump. Names show within 550 units.
- Bottom screen, in a plaza: the bar's three item buttons, no use in a town, make way for **Chat** (two buttons wide
  without a Ridepod), the Ridepod and how many are here.

### Ghosts

- **The server** records every player's walk and plays them to someone alone (`server/hub/ghosts.py`, rules in `PROTOCOL.md`). For the game a ghost
  is a visitor that comes, moves and goes by the same messages.
- **Nobody meets their own:** the welcome gives the walk's number, the last 30 stay in `my-walks.bin` beside the saves' folder, and the game
  says them back on joining. The server forgets them when the player leaves.
- **Coming and going:** every visitor fades in and out over 25 ticks (`Visitor::Go`), players too.
- During a scene or a talk the player's place is not sent, so it is neither seen nor recorded, and nobody else is drawn (`InScene`): the town
  loop's `ControlMode` says so. `CScene::event_run` does not: it stayed 0 through a cutscene.
- On the Thor (2026-12-22): four walks recorded from `walker.py --players 4 --seconds 40`; alone, three ghosts came; they left when a player
  joined and came back after; the Thor's own walk was kept, and with only that one on the shelf nobody came.

**The look:**


- A join says whether it is of a player or a ghost. A ghost is a visitor with its textures made grey after loading (`MgTextureMakeGrey`: they are the
  visitor's own) and every part at 0.6 alpha. Under full alpha the game draws an outlined character apart and lays it on whole, so no
  arm shows through the body; a hat is a part of its own and fades by itself.
- No shadow, no dark line, the name in grey, nothing said, and not counted in how many are here. Drawn after everyone else.
- On the Thor, three ghosts and three players: 60 FPS on both
  drivers, 9.1 ms on its own and 6.2 ms on Turnip.

### On the Thor (2026-12-22, Palm Brinks, seven walkers from `server/hub/walker.py`)

- **Outlines:** the player and the nearest visitor within 160 units (`kLined`). Each outlined visitor costs the Thor's own driver about a
  millisecond a picture, so all seven ran at 46 FPS, two at 57. Before outlines were bounded on that driver (docs/ANDROID_THOR.md) seven
  ran at 17, and the player's own alone made one start in four 42 FPS.
- A visitor loads in 43 to 84 ms on the game thread, once: two or three dropped frames when someone arrives.
- Footsteps of visitors are off.
- An earlier test copied the player's own character (`CCharacter2::Copy`). A copy of an outlined part shares its `COutLineDraw`, so only
  one of the two showed a hat.
- Eight on screen, four of them in Ridepods: 60 FPS. A Ridepod loads in 35 to 47 ms.

### Who is in the group (2026-12-23)

- The user could not find a third player in town. The player's own group, tapped, now lists its players (`online::Members`): their names, "(YOU)", and the game's name for
  the place they are in. Ghosts are left out. Nothing new is sent, so players on older builds are listed too.
- Out of doors in Palm Brinks everyone says map 10: `District` tells the station, square, residence and park by position.
- Seen on the PC with five pretend players. On the Thor with seven.
