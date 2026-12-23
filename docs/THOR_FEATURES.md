# ChronicleTwo Dual Screen (AYN Thor): feature list

A fork of `TheMoonPeople/ChronicleTwo` (the Dark Chronicle / Dark Cloud 2 decompilation and native port) with a native
**AYN Thor dual-screen Android build**. The top screen runs the game as it is. The lower screen extends the picture and
carries a live, touch-driven panel that never pauses the game.

Status as of 2026-12-17. Branch `thor-dual-screen`, pushed to `SirTobyGirl/Chronicle2-Dual-Screen`. Target: the PAL
`Dark Chronicle (PAL).iso` first. Developer detail, mapped symbols and device notes: [ANDROID_THOR.md](ANDROID_THOR.md).

## Principles

- **Everything is built on the device from the user's own game data.** No retail assets are in the repository. Icons,
  menu art and the 3D town maps are decoded or baked at run time from the data the user loads. There is no PC step for an
  end user.
- **Saves stay compatible with upstream** (PC/PS2). Thor settings live in a separate config, never in a save.
- **The lower screen never blocks or steals from the top.** The second swapchain is non-blocking and touches on the lower
  screen never take controller focus.
- **Touches never change the game mid-frame.** They are queued and run at one safe point in the main tick, through a
  bridge layer that calls the game's own routines instead of writing fields.
- Kazarov (the renderer) stays untouched in git. Its changes live in `patches/kazarov-dual-screen.patch` and are applied by
  the build script.

## Platform and build

| Feature | Notes |
|---|---|
| Android APK | `port/android/build-android.sh profile --install`; Vulkan 1.3. |
| Controller layout | Nintendo-style A/B/X/Y on the Thor; menu hints and button behaviour agree (verified on device). |
| Custom GPU drivers | Settings > Display > GPU driver picks a Turnip zip from `files/drivers/`; applies on next start. Turnip cut Palm Brinks display GPU time from about 14 ms to 3 to 5 ms. |
| Adaptive resolution cap | Two levels, so heavy scenes keep their frame rate. |
| Performance log lines | `perf` lines in each session log, with `STALL` flagged. |
| Crash reports | Written by the game to `saves/crashes/<session>/`; used to fix two crashes found in testing (see "Fixed on the way"). |

## Saves

- Saves are kept in the app's files folder in the same layout and file names as the PC port.
- **Cloud saves:** the "Cloud save" row above the files on every save and load screen asks for a folder (Android Storage Access
  Framework), lists the saves in it and saves into it. Only those saves are synced, with the album, Extras and loadouts. Newer wins; the older copy goes to `save_sync_backups/`. Syncthing or PC
  friendly. Verified with a local folder; a real cloud or PC round trip is still to be checked.

## Second display

- **Extended view:** outside dungeon free play (towns, title, pause, cutscenes) the lower screen **extends the top picture**
  instead of mirroring it. The top screen shows the upper part of one taller picture and the lower screen the rest.
- **Panel mode:** in dungeon free play the lower screen shows the tab panel.
- **Movie mode:** while an FMV plays, the lower screen goes black and the picture is the top screen's alone.
- Modes switch after a short delay so the picture is not rebuilt on every flicker.
- True black backdrop for AMOLED.
- Press feedback everywhere: buttons, tabs, item cells and cards tint while a finger is on them.

## Lower-screen tab bar

Tabs along the bottom: **ITEMS, MAP, WEAPONS, PARTY, RIDEPOD, INVENT**, with the three active item slots at the right. A page
opens over the whole screen; tapping its tab again closes it. PARTY is a placeholder and RIDEPOD is greyed (deferred). (2026-12-20: RIDEPOD is now hidden; see below.)

## Items tab (dungeons)

- The game's own item-board look: bag grid six across, scrolled with a **slide bar**.
- **Tap an item** for its menu. **Drag and drop** between bag and the three active slots; stacks merge and the game's
  active-slot rules apply.
- **Tap the active slots** to use healing, repair powder and similar items.
- Item name and help text, real item icons (decoded from the user's data), a trash bin, and a status band with HP and both
  weapons' WHP/ABS.
- Actions wait while the character is busy (attacking, hit, in an event).

## Map tab

- **Dungeons:** the floor shown as the same **textured 3D map**, built from the game's own floor pieces and drawn only over
  rooms you have explored (all of it with the floor's map item). A FLAT button switches to the plain auto-map grid, which is
  also the fallback while the 3D model is baking.
- **Medal strip (dungeons):** a row under the floor title with three cells: the *clear in time* medal (countdown against the
  target, green, amber under 30 s, red once missed), the floor's *condition* medal (for example "SWORD ONLY", "NO HEALING",
  "ON TRACK" or "BROKEN"), and the number of enemies left. A gold frame marks a medal you already hold.
- **Towns and areas:** titled with the game's own area name (for example "Palm Brinks"), and a **textured 3D map** baked on the device from the game's own models and textures (for example Palm
  Brinks and Channel Entrance). Drag to turn, plus and minus zoom, a reset button, the player's arrow and door and ladder
  markers. Doors that never open (decorative ones) are not marked.
- **Rendered with the depth buffer**, each texture kept whole, repeating and mip-mapped: no flicker as the view turns, no
  squashed textures, no shimmer when zoomed out.
- **Townspeople:** every NPC standing on the map is a cyan marker on a pole, live as they walk, with a CITIZENS count by the
  title. No names yet.
- **Roof cut-away:** under a roof the view cuts it away so interiors show (ROOF CUT / ROOF ON button).
- **Spinners:** scene-animated parts such as the Channel Entrance water wheels turn at the game's own rate.
- Baking runs on a worker thread, so the map appears a moment after the area loads and never stalls the game.

## Party tab (dungeons)

- Cards for **Max** and **Monica** with HP and both weapons each (icon, name, WHP and ABS gauges), including the one you are
  not playing.
- **SWITCH** changes character in one tap, through the game's own quick change (the same as the left stick button). The
  button shows the game's reason when it is refused: not in the party yet, not on this floor, down, cannot move, wait.
- **RIDEPOD** (Max) and **MONSTER** (Monica) enter the second form through the right stick button's routine; the button
  becomes LEAVE RIDEPOD / LEAVE MONSTER while in it. The character switch is blocked while in a form, as in the game.
- Not in towns yet.

## Weapons tab

- A spindle of the character's weapons (Max: wrench and gun; Monica: sword and armlet) with WHP, ABS and gauges.
- The bag's **synthspheres** and what the bag holds that could be Spectrumized.
- **Weapon detail:** tap a weapon for its stats, synth points, and per-attribute bars against the **Build Up** requirement.
- **Build Up options** listed as READY, STATS or ENEMIES, following the game's own rule (each attribute at least 90 % of the
  target weapon's starting values). The BUILD UP button calls the game's own routine.
- **Synthspheres are sorted** by how much each one closes the gap to the chosen build-up, each marked with the stat it helps.
- **Build Up preview:** for each option, a "THEN" line shows which weapons that build-up leads on to.
- Spectrumizing goes through the game's own logic. Equip and repair actions are not confirmed in this list; check the dev
  log before relying on them.

## Inventions tab (ideas in this room)

- Lists every idea a photograph in the **current room** can give, with its name in the game's language.
- A **green tick** when the idea is in your idea book; an orange square when you carry a photo of it that the book does not
  hold yet.
- **HIDE FOUND / SHOW FOUND** filter, and a scroll bar for rooms with many ideas (Palm Brinks has 31).
- A **live direction hint** on every row (for example "NEARBY EAST", "A WALK AWAY NORTH-WEST", plus "UP HIGH" or "DOWN
  LOW"), relative to where you stand, with north at the top of the map page.
- **Tap an idea for its written hint:** where the community list says to find it, the area, and a warning when it can be lost
  for good. 148 of the 156 ideas in the list match the game's own names; the rest show the direction only.

- **Missable-photo and scoop alerts:** in a room or area where the community list marks an idea or scoop that can be lost for
  good, a banner ("2 MISSABLE PHOTOS HERE") opens a popup naming each one and how to get it.

## Fixed on the way

- Game abort in `CheckInventItem` (arm64): a stack buffer needed 16-byte alignment. This is an upstream bug.
- Pause-menu crash in the manual viewer: the lower screen's map reader called scene accessors that clear a slot when its
  resources are briefly retired. It now uses read-only lookups.
- Several black-screen and garbled-text problems on the lower screen, a crash when skipping a cutscene, and a crash after
  New Game / Continue (see the dev log).

## Not built yet

- Party tab in towns (the game's town quick change).
- Equip / Repair / Status in the item menu; throwable items (bombs) through the action state machine.
- Ridepod parts, monster transformation badges.
- Cocoon launcher gray bar (true immersive fullscreen from third-party frontends) still needs checking.
- Split title screen effect, loading splash and other polish (Phase 5).

Out of scope: camera, inventions building, Georama editor, Spheda HUD and Finny Frenzy.

## Verified and not yet verified on the Thor

Verified on device: Max / Monica switching both ways, friendly area names in Palm Brinks and Channel Entrance, extended view, tab bar and pages, items drag and drop and use, map (dungeon and town textured view,
roof cut-away, spinners), weapons page, dungeon 3D map, medal strip layout, missable-photo alerts, inventions list with hints and the filter, hint cards, save sync with a local
folder, Turnip driver, controller layout.

Not yet seen working: entering and leaving a real ridepod or monster form (the test save has neither), the floor-seal and downed reasons on the Party tab, the medal countdown running down in a real play session, the Build Up preview, the weapon detail and Build Up with a real build-up weapon, the item tap menu with a populated bag,
the green tick on an idea already in the book, inventions in dungeon rooms.
