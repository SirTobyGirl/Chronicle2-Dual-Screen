# The install demo

Something to play in the ten minutes the first setup takes (`ANDROID_THOR.md`, "Memory again"): a small wireframe room with the game's own
way of fighting. Agreed with the project's owner on 2026-12-23. The setup fix is released first.

## What it is
- **Monica**, as the game opens with her: sword combos, armlet magic, lock on, block. One bare room.
- **One kind of enemy** that keeps coming, faster over time. No end but the player's.
- **A high score**, kept on the Thor and shown to others: beaten monsters, with more for not being hit.
- **The game's rules and buttons**, from the decompiled code: the same controls and prompts, weapon wear and repair powder, items on the lower screen while
  the fight goes on. The game's motions, models, sounds and textures are on the player's disc, so none of them: our own shapes, of lines.
- **More detail as the setup goes on** (after the first version): lines, then solid shapes, light and colour, and last perhaps textures from the player's
  own disc.
- When the setup is done it says so and lets the player finish. It never throws them out of a run.

## Together
- **Everyone has a room of their own, and the side walls are windows** on the rooms next door (the owner's idea, 2026-12-23, after others and ghosts in one room
  looked messy: a ghost that fights nothing adds little). Behind the glass is the neighbour's whole fight, enemies too, with their name and score. Nobody can go there.
- Two neighbours: players first, in a ring by their numbers in the group, so that two next to each other both see so; ghosts only in a room no player has.
  Their rooms are drawn half as deep and they half as large again, to be made out from the middle.
- A sixth place on the hub (`server/hub/PROTOCOL.md`, "The waiting room"), with the towns' names, groups of 8, flairs and rules.
- **High scores:** one a player, the first ten on the wall in a replay and eight on the lower screen. The server doubts what the time does not allow.
- Asked on the first start screen, before anything connects; Y changes it there later. Online Features off in the game counts as no. Without a connection it is
  played alone.
- **Title menu > Extras > "Replay Install Demo"**, so a player who has the game can join a friend whose Thor is still at it, by the group number both pick.
- Extras is retail's (`object/menu/title.cpp`): the bonus dungeon and the fish race, greyed until a save has unlocked them. The demo's entry is there
  from the start; the others stay locked as they were.

## Limits
- It must not be why a setup fails: a fixed small amount of memory, a low frame rate if need be, and back to the plain bar when Android reports low memory.
- It has to run before the game's data exists (from the setup screen) and from the title menu, so it is written once, apart from the game's loops.
- Nothing from the disc in the app or in git.

## Built so far (branch `install-demo`, 2026-12-23)
- Step 1: the room, offline, in Java (`port/android/.../demo/`): `DemoRoom` has the rules and `DemoLines` the drawing, neither with any Android in it, so
  `tools/demo/run.sh play` (simple players of some skill) and `shots` (pictures) run on a PC. `DemoView` draws with OpenGL ES 2, `DemoSound` makes the
  sounds, `DemoLower` is the lower screen, `ChronicleTwoDemoActivity` holds them. "Play while you wait" on the setup screen opens it; START leaves.
- Hers are the game's: 180 units a second, 108 locked on, the five hits with their lunges and windows, the leap at 40 to 100 units, the charge, the flip.
- Measured on the Thor with no setup running: 138 MB for the whole app, 2% of the GPU at its lowest clock, about a tenth of one core.
- **The opening** (`DemoRoom.Stage`): choosing the disc goes straight in. The setup's bar and log fill the screen, the camera draws back from what turns out to
  be a screen on the north wall, and comes to Monica and the start screen; A skips. The log names the files as the converter makes them
  (`extract_newest`, `patches/kazarov-android-extract.patch`). In the fight the wall goes on showing it, and says when the game is ready; START goes there.
- A whole setup with the demo played by scripted presses, memory as on an 8 GB Thor (2026-12-23): 522 s against 517 without, one other app ended, the same data.
- **It must not look as if the setup had stopped** (the owner, 2026-12-23): two decimals that glide, a clock on the wall, and "your install is still running"
  when Monica falls. The extractor's own number counts work, not time (28% after four of nine minutes, then 17% in ten seconds), so
  `ChronicleTwoSetupService.time` turns it into the share of time gone, by pairs measured on one Thor over one import.
- **Title menu > Extras > Replay Install Demo** (`platform/install_demo.cpp`, `object/menu/title.cpp`): Extras is open for it; retail's rows stay locked until
  earned. Without a setup the wall shows the best score.
- Not yet: played by a person. Standing still and pressing A reached 5900 points, which may be too kind.

## Order
1. The room alone, offline: Monica, one enemy, the score. Fun as bare lines, or it stops here.
2. The Extras entry. Built.
3. Ghosts, the high scores, neighbours. Built, tried on the Thor with a hub on the PC and recorded fights (`tools/demo/run.sh scenes`). Live and released as build 1369 (2026-12-23).
4. Detail that grows.
