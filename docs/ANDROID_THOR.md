# Android / AYN Thor dev log

Living log for the dual-screen Android build (see CLAUDE.md). Newest first.

## Only from GitHub: installs through another app do not start (2026-12-30)
- Catalogues such as Recompa install the release's APK without the player seeing its GitHub page. `ChronicleTwoOrigin` asks Android which
  app installed this one. For a catalogue or a store the game does not start: a notice says who made it and leads to the latest release.
  **Installing the GitHub APK over the top clears it and keeps the saves; uninstalling would delete them**, and the notice says so.
- Every update through a catalogue locks it again (the user's choice). Recompa also offers its updates to copies it did not install, and goes
  on offering a version that the game's own updater already put in.
- GAFT is a website that links to our releases: a browser download, never held up.
- Never held up: Android's own installer (browser, file manager), adb, Obtainium, the app's own update.
- Test: `adb install -i <any installed app> x.apk`. `pm set-installer` refuses. An x86_64 emulator takes the APK without its `lib/`,
  signed again: the notice comes before the libraries, and a start that is let through ends in an UnsatisfiedLinkError.

## "Enjoying the app?" prompt (2026-12-21)
- `ChronicleTwoPrompts.countLaunch` (end of `ChronicleTwoActivity.onCreate`) counts launches in the `feedback`
  SharedPreferences (never a save). From the 5th, 10 s after start, it asks "Enjoying Dark Chronicle DS?" on the top
  screen: **Yes, I am** leads to Ko-fi or a GitHub star, **Not really** to the issue form (`issues/new/choose`); either ends it
  for good. **Ask me later** waits 5 more launches. Not on a launch where the update prompt showed
  (`ChronicleTwoPrompts.updateAsked`), nor once play started (`ChronicleTwoUpdater.beforePlay()`); it then tries the
  next launch. adb test launches (`chronicle.args`) don't count unless `--ez chronicle.feedback true`.
- `ChronicleTwoPrompts.show` is the shared way to show a dialog without the system bars (used by the updater too).
- Test: `adb shell run-as` can't edit a release-signed app's prefs, so launch with `--ez chronicle.feedback true` five times,
  or clear the app's `feedback` prefs.

## Spectrumized items drawn as their source item (2026-12-21)
- A Spectrumized item is a synthsphere (`ITEM_ID_SPECTOL`) that remembers what it was made from (`GetSpectolNo()`,
  `data.attach.spectol_item_no`). The panel drew its own icon (a bag); retail's menu draws the source item instead,
  in `MENU_ICON_MODE_SPECTRUM` (`DrawOneItem`: a reloaded palette, additive at quarter alpha, with a rainbow raster).
- `Snapshot::ActiveSlot::spectrum_of` and `SphereCard::spectrum_of` carry the source, and `Icon(..., spectrum_of)` draws
  that item faded and tinted blue (vertex colour 0x38, 0x68, 0x80, alpha 0x58) in the bag, the active slots, the help
  line, the item menu, the dragged item and the Weapons tab's sphere list. The raster effect is not copied.

## Launch from the Cocoon frontend (2026-12-20)
- Cocoon (`rip.moth.cocoonshell`, KansoMirai/CocoonFE Beta 3.13) installed on the Thor; the user launched Dark
  Chronicle DS from it (`START ... ChronicleTwoSetupActivity ... from uid 10141`, Cocoon's uid, which hands on to
  `ChronicleTwoActivity`).
- Top screen: edge to edge at 1920x1080 with no grey bar (screenshot at the title menu; every edge row and column is
  game art, not a flat strip). This is the Cocoon grey-bar case in CLAUDE.md, not seen on this build.
- Lower screen: Cocoon keeps its own `ExternalDisplayActivity` resumed on display 4; our `Presentation` draws over
  it (the title's extended view showed). A tap on display 4 left `mTopFocusedDisplayId=0` and the game's window
  focused, so the lower screen does not take the controller. Confirmed by hand: launched from Cocoon, a thumb tap
  on the panel in game, then the controller still moved Max.

## Phase 0: single-screen Debug APK (2026-12-15)

**Verified on the AYN Thor** (Android 13, QCS8550, Adreno 740, Vulkan 1.3.128): the PAL game boots to the language
select screen at about 118 FPS with 21,860 pipelines compiled in 5.3 s, true edge-to-edge black, logs and saves
written to the user-accessible app folder. **Not yet verified:** physical Thor controls (adb key events do not reach
SDL's gamepad path), Nintendo A/B/X/Y glyphs, gameplay, audio, Cocoon launch.

### Build
```bash
cd port/android
CHRONICLE_TOOLCHAIN=$HOME/android-toolchain ./build-android.sh debug --install   # omit the variable to download one
```
First build also needs FFmpeg for Android, once: `./build-ffmpeg-android.sh` (output in `.kazarov/ffmpeg/android-arm64`).
The shell is ported from `Chronicle-Dual-Screen/port/android`, trimmed to what DC2's native code supports (no touch
overlay, second screen or in-app disc import yet).

### Game data (temporary, until an in-app import exists)
Extract on a PC and push. `dc2data` is built with the PC target (`cmake -DPLATFORM=PC ... --target dc2data`), needs
`.kazarov/ffmpeg/linux-x64` (`kz-ffmpeg --out`, run with `LDFLAGS` unset if it is set to clang-only flags) and
`.kazarov/assets/data.zip` beside it:
```bash
.kazarov/dc2data extract "rom/pal/Dark Chronicle (PAL).iso" ~/ChronicleTwo-data/data    # -> data.zip + data.json (3.8 GB)
adb push ~/ChronicleTwo-data/data.zip ~/ChronicleTwo-data/data.json /sdcard/Android/data/org.themoonpeople.chronicletwo/files/
```
`ChronicleTwoActivity.getArguments()` passes `--run-dir <getExternalFilesDir>`, so the run directory has the PC port's
layout (`data.zip`, `data.json`, `saves/`, `logs/`, `config.json`) and saves copy to and from a PC unchanged.

### Changes outside port/android
- `CMakeLists.txt`: `PLATFORM=ANDROID`. `port/CMakeLists.txt`: on Android `darkchronicle` is `libmain.so`
  (SDLActivity loads it); `-fexperimental-library` (NDK 27 libc++ hides `std::jthread`/`stop_token`);
  `-Wl,-Bsymbolic` (FFmpeg's arm64 asm uses ADRP on its own tables).
- `port/src/main.cpp`: includes `SDL_main.h` on Android and defines `main(int, char **)` (a `const char **` signature
  is a C++ overload, so `SDL_main` was never exported and SDL could not start the game).
- `port/src/runtime.cpp`, `port/src/log/log.cpp`: bionic's `rand`/`srand` are not `noexcept`; no
  `program_invocation_short_name`.
- `patches/kazarov-android.patch` (applied by `build-android.sh`, nothing committed in `tools/kazarov`): Rust core
  without default features (no desktop GUI crates, as iOS); ARM64 fiber switch for Android (bionic has no
  `swapcontext`).
- `minSdk 33`: the NDK exports Vulkan 1.3 entry points (`vkCmdWriteTimestamp2`, `vkResetQueryPool`) only from API 33.
- `kazarov-dual-screen.patch` from DC1 does **not** apply to this Kazarov pin (`gfx.hpp` ~746, `renderer.cpp` ~1569):
  Phase 1 must rebase it by hand.

### Crash after New Game / Continue (fixed, 2026-12-15)
Two causes, both Android-only:
1. **CP932**: bionic's `iconv` has no CP932, so every Shift-JIS config string failed ("CP932 encoding unavailable") and
   the game then crashed (SIGSEGV). `legacy_encoding.cpp` now has an Android branch using a table generated by
   `port/android/gen-cp932-table.py` (`port/src/platform/cp932_table.inc`, mapping data only).
2. **Luau scripts**: `.stb` files are Luau modules loaded from `scripts/` (`File open error "mainchr/max.stb"`).
   The APK now carries `scripts/`, `glyphs/` and `fonts/` (staged by CMake target `ct_android_assets` into
   `assets/chronicletwo/`) and `ChronicleTwoActivity` unpacks them into the run directory after each install.
   `KZ_ANDROID_RESOURCE_DIR` (set by the activity, read by `PathsExecutable` in `kazarov-android.patch`) makes the
   native side look there instead of beside `app_process`.
Verified: `--jump dungeon:1` reaches the dungeon map screen with fonts and glyphs at ~118 FPS and stays up.

### Nintendo glyphs (2026-12-15)
The Thor's pad reports vendor 0x2020 / product 0x0111 with no SDL pad type, which Kazarov filed under Xbox. In
`kazarov-android.patch`, `InputGlyphFamilyForGamepad` maps AYN's vendor id (0x2020) to the Switch family, so
`input.glyph_device` = Auto draws the Nintendo A/B/X/Y art (`glyphs/switch.png`, by position: the square button is Y,
the triangle X, cross B, circle A). Options > Glyph style still overrides it. Verified on the dungeon map: Exit Dungeon
shows Y and Save Progress shows X, where Xbox art showed X and Y. Whether the labels match the printed buttons depends
on SDL's south/east mapping for this pad: check on hardware.

### Garbled enemy label (2026-12-15)
In a Skeleton Soldier fight the name label read "Ske è tın Sodi er", identically every run on the Thor (so
deterministic, not timing). Static text and the message font are pixel-identical to the PC build in the same scene
(0 differing pixels in the text box). Suspect: arm64 Android's `char` is unsigned (PC x86-64, Apple arm64, PS2 and the
Switch are signed). `port/CMakeLists.txt` now builds Android with `-fsigned-char`, as DC1's Android port and Kazarov's
Switch build do. **Confirmed fixed on the Thor** (label reads correctly). A windowed PC build for comparison is in `~/ChronicleTwo-pc/`.

### Performance note
In a dungeon floor (Rainbow Butterfly Wood, 646 draws) the tick held 60/60 but FPS read 28 on the Thor; menus run at
~118. To profile later (`KZ_PERF_LOG=1`, `--perf-seconds`).

### Test hook
`adb shell am start -n org.themoonpeople.chronicletwo/.ChronicleTwoActivity --es chronicle.args '"--jump dungeon:1 --fast-load"'`
appends game arguments (`--jump`, `--give`, `--invincible` ...).

### Open items found
- Session id in the log header and crash bundle name has garbage bytes on Android (uninitialised buffer somewhere
  in session-id formatting). Check against single-screen upstream before treating it as ours.
- Exiting through the "data missing" error path ends in `FORTIFY: pthread_mutex_lock called on a destroyed mutex`
  (static destruction racing the logger thread). Only on the error exit; same rule as constraint 9: verify upstream.
- The Android SDK/toolchain in `~/android-toolchain` is reused; Rust 1.99.0 + `aarch64-linux-android` target needed.

## Phase 1: second display (2026-12-15)
- `patches/kazarov-dual-screen.patch`: DC1's secondary swapchain (`src/cpp/gfx/secondary_screen.cpp`), rebased onto the
  pinned Kazarov. `gfx::SetSecondaryWindow` / `SetSecondarySource`; hooks in `RendererShutdown` and end of
  `PresentImage`. Non-blocking: acquire timeout 0, a not-ready image is skipped. `patches/kazarov-android.patch`
  stays separate. Both apply from a clean submodule.
- Java: `ChronicleTwoSecondScreen` (a `Presentation` on the non-default display, `FLAG_NOT_FOCUSABLE` so taps never take
  controller focus). Native: `port/src/platform/second_screen.cpp` (JNI surface handoff).
- `port/src/thor_bridge.*` reads game state (loop, `DngStatus.dungeon_no`, `DngSaveDataDungeon->floor_id[]`,
  `GetUserDataMan()->GetActiveChrNo()`, `GetBattleCharaInfo()->GetNowHp_i/GetMaxHp_i`). `thor_panel.*` draws the HUD
  with Kazarov's `OverlayDrawText` into a 1240x1080 render target; called from `mgEndFrame` in `render/mglib.cpp`
  before the main target is selected.
- Verified on the Thor: Screen-2 is 1240x1080 (Android display id 4); top screen stays 118 FPS, tick 60.3/60;
  the lower screen shows the HUD ("DUAL SCREEN HUD").
- Caveat: `adb shell screencap -d <lower display id>` does not show the presentation (it returns the AYN system
  panel), so judge the lower screen by eye.
- Not yet verified: HUD lines inside a dungeon (HP, character, floor); tap input (not wired); Cocoon fullscreen.

### Crash on skipping a cutscene (2026-12-15)
New Game, skip the opening cutscene -> SIGABRT. `saves/crashes/last_crash.json`: "terminate: uncaught exception
lua_exception: runtime error" (the game's own handler wrote an empty bundle). The same flags (`--jump dungeon:1:1
--skip-events`) run clean on the PC build, so it is Android-specific. A skip raises a Lua error value from a wait;
with Luau native code generation on, that exception unwinds through JIT frames the NDK unwinder cannot walk.
`port/src/luau_runtime.cpp` now leaves codegen off on Android (interpreter only). Verified: the repro no longer dies.
Cost: slower scripts (not measured). Revisit if script time shows in profiles; a fix would register the JIT's unwind
info (`__register_frame`) with the NDK's libunwind.
Fixed (same day): the crash bundle's folder name had garbage bytes and `report.txt` was missing, and log files had lost
their `-xxxx` suffix and `.log` extension. Cause: `LogSessionId()` (`port/src/log/log.cpp`) formatted a `char[32]`
array with `std::format("{}")`; libc++ formats all 32 elements (NUL and leftovers included), libstdc++ stops at the NUL.
Now formatted as a C string. Verified with `--crash-test terminate`: `saves/crashes/<session>/report.txt` written,
`last_crash.json` clean. Upstream bug too, for any libc++ build.

## Phase 2: items (in progress)
### Mapped DC2 symbols
- Active items are per character: `CHARA_DATA::active_item[3]` (`userdata.hpp`); the dungeon reads them through
  `GetBattleCharaInfo()->GetActiveItemInfo(i)`. Selected slot: `DngStatus.active_item` (0..2).
- Bag: `CUserDataManager::GetUsedDataPtr(index)`, size `GetNowBagMax(ITEM_BOARD_MAIN|ALL)`. `CGameDataUsed` has
  `item_no`, `GetNum()`, `GetName(ITEM_NAME_TYPE_*)` (CP932 bytes), `DeleteNum(n)`.
- Retail use: `CBattleCharaInfo::UseActiveItem(item)` -> `MenuUseItemCheckFunc(item, target, 1)` (menucls1.cpp):
  applies the effect to the character and `item->DeleteNum(1)`; refuses when the floor has
  `DNG_FLOOR_DISABLE_ITEMS`. Repair items target the equipped weapon inside it. Items whose
  `GetUsedItemAfterEffect()` is 0 (bombs, throwables) go through `CActionChara::UsedItemAction` from the action script,
  so they are refused by `thor::UseActiveItem` for now.
- Safe hook: `thor::ProcessTick()` runs in `dng_main.cpp`'s `case DNG_STATUS_FIELD:` just before `DngMainKey()`
  (free-roaming floor only, so events, menus and pause are excluded). Gate: `thor::CanAct()` (loop, mode, eye view,
  `DNG_PAUSE_PLAYER_CONTROL`, `MainChara__2->CheckRunEvent()`).
### Built so far
- Touch: `ChronicleTwoSecondScreen` touch listener -> JNI `nativeSecondTouch` -> `thor::PanelTouch` queue; the window
  stays `FLAG_NOT_FOCUSABLE`. Three active-item buttons on the panel (name, count, selected frame, press highlight,
  dimmed when the game cannot take input); a tap (down and up on the same button) calls `thor::UseActiveItem`.
- Not yet: bag grid, drag and drop, trash, name/help text, throwables, town (edit loop) support, real icons.
- Bag + drag and drop (this step): `thor::MoveItem` (bridge) moves between bag cells and active slots with retail's
  `GameDataSwap`, `AddNum` stack merge, and the item menu's rule for active slots (`CDataCommon::active_set` and
  `CheckItemEquip`). Retail's own `MenuDataSwap` is `static` in `menusys.cpp` and needs menu state, so its relevant cases
  are rebuilt from the same primitives rather than patching upstream. Panel: 5x4 scrolling grid (UP/DN buttons),
  press-and-move drags an item (floating copy follows the finger), tap a bag cell shows its name, tap an active slot uses it.
  Touches are discarded whenever `CanAct()` is false so nothing queued during a cutscene replays afterwards.
- Layout is in design units (1240x1080) scaled by the render target's real pixel size (the target is not 1240x1080).
- Icons: the dungeon loads the game's icon atlases (`allitem.json`, block 0x50) only to fill the status bar's dummy
  textures and then `DeleteBlock(0x50)`s them, so `mgTexManager.GetTexture("itemicon")` is null while playing (found by
  logging; the first attempt used it). The panel instead decodes `textures/img/allitem_0.png` (items) and `_1.png`
  (weapons/attachments), 256x768, 32x32 cells, 8 per row, itself at first use: `datapacks::Asset` (honours texture
  replacement packs) -> `ReadFileBytes` -> `DecodePng` -> `gfx::CreateTexture` (logical 256x768) -> `UpdateTextureNow`.
  Cell = `GetItemIconNo(item)`; sheet = `1 - CDataCommon::icon_texture_no` (0 is the weapon sheet, _1; 1 the item sheet, _0: confirmed on the Thor). Falls back to text. No retail art in git.
- Item page removed from the dungeon pause menu (user decision 2026-12-15: Y/Triangle still opens the retail menu, minus
  Items; L3 swap stays retail until Phase 4). `SetCommonMenuModeID()` (menumain.cpp) calls `thor::DropRetailItemPage`
  after filling `CommonMenuModeID2`, only for `MENU_OPEN_MAIN_DUNGEON` (not `_ITEM_OVER`, which must still reach the
  item page so a full bag can discard) and only while the lower screen is up. One call added to an upstream file.
  Dungeon page list is now: Chara Change, Inventions, Map, Options, Manual.
- Trash (2026-12-15): a TRASH box beside the help bar. Dropping a bag or active-slot item on it calls
  `thor::DiscardItem`, which applies retail's eligibility (`CGameDataUsed::IsTrush()` and `IsDispTrushCommand()`; a
  fishing weapon, `CheckFishingWeapon()==1`, is refused because `CheckTrushWeapon` is not exported) and removes the whole
  stack with `DeleteNum(GetNum())` as the item menu's throw-away does, then `CheckEnableHaveItemNum()`. The box lights up
  only while a throwable item is dragged over it. Key items (Help Receiver) are refused. Verified through injected taps
  (`adb shell input -d 4 swipe ...`) and the log: `discarded 268 x5` / `discard refused (... throwable 0)`.
- Item help text: each item's description is in the **menu** message file (`GetMenuMainMessageBuffer()`, `allmenu.mes`,
  which the dungeon keeps loaded in `MenuArg.pack`) at `GetItemMessageNo(item, 1)` (= `message_no + 10000`); the system
  file has only the name there. `thor::ItemHelp` reads the line and converts glyph codes to ASCII (code < 0x3B: +0x20;
  0x40..0x5A: +0x21), turns breaks into spaces, drops colour/insert codes (so "Current medals: ." loses its number), and
  caches the result. The panel wraps it in the help bar beside the icon. Code `0xFAF9` begins every line (ignored).
- Colours darkened for AMOLED (cells 0x05/0x05/0x08, scroll buttons 0x08/0x08/0x10, drag box 0x10/0x10/0x20).
- Test aid: `--input SCRIPT` (frame-number button presses, e.g. `300 cross`) clears the dungeon map and the opening event
  so a run reaches free control with no pad; `--log-level menu=debug` logs `thor:` lines; `adb shell input -d 4 tap/swipe X Y`
  injects lower-screen touches (design units equal pixels here: 1240x1080).
- Still open in Phase 2: throwables (bombs), town (edit loop) support.

### Pause-menu mirror, menu theme and status band (2026-12-16)
- User decision: the Item page is back in the Y/Triangle pause menu (`DropRetailItemPage` and its `menumain.cpp` hook are
  removed, so `menumain.cpp` is untouched again). While the game is not in free play (`!thor::CanAct()`: pause menu,
  cutscene, loading, town) `DrawPanel` hands `gfx::kMainTarget` to `SetSecondarySource`, so the lower screen shows what
  the top screen shows, and queued touches are dropped. Back in free play it switches to the panel. UNVERIFIED on the
  Thor at the time of writing: whether the secondary blit of `kMainTarget` has the finished frame.
- Theme: the panel draws `textures/menu/0/mn_bg_0.png` (the menu's leather and gold line-work, 512x512, decoded at first
  use from the user's data like the icon sheets, no art in git) stretched over the panel, with translucent dark-leather
  plates and gold frames (selected item brighter gold). Colours are standard 0..255 values now: the renderer's vertex
  colours are PS2-style (0x80 = full), so `Rect` halves them (this is why the earlier "dark" values looked bright).
- Status band across the top: character name, dungeon/floor, HP gauge (green) with numbers, and one plate per weapon with
  its icon, name, WHP gauge (red) and ABS gauge (blue). Data: `Snapshot::weapon[2]` from
  `CBattleCharaInfo::GetEquipTablePtr(0|1)` (`CHARA_EQUIP_MELEE`/`SUB`), `GetNowWhp(slot, out)` and `GetNowAbs(slot, out)`
  (`out[0]` now, `out[1]` max), the same calls `dng_status.cpp` uses for the top HUD. The three active-item slots below it
  are the top HUD's item circles.
- Not on the lower screen yet: the mini-map arrow, status-effect icons, and the top HUD's other transient elements.

### Black lower screen on attack / outside dungeons (2026-12-16)
- Cause 1: the panel was shown only while `thor::CanAct()`, and `CActionChara::CheckRunEvent()` is false whenever the
  character is held in an action (`hold_type != ACTION_HOLD_NONE`: every attack, hit, event). Each swing therefore took
  the panel away. New `thor::InPlay()` (dungeon, `DNG_STATUS_FIELD`, no eye view, no `DNG_PAUSE_PLAYER_CONTROL`) decides
  what is shown; `CanAct()` is `InPlay()` plus `CheckRunEvent()` and gates only actions (slots dim while busy).
- Cause 2: the "mirror" (`SetSecondarySource(kMainTarget)`) was black, as the main target is not a readable image by the
  time the second screen is presented. Kazarov patch now has `gfx::SetSecondaryMirror(bool)`: `PresentSecondary` takes
  `PresentImage`'s `source` image (exactly what the top screen presents) and blits it, letterboxed, to the second
  display. The panel turns it on whenever `!InPlay()` (pause menu, cutscene, loading, town, title), so out of the
  dungeon the lower screen is a second render window of the game. Patch regenerated; both patches apply to a clean submodule.
- Crash folders: after the `LogSessionId` fix new ones are named `YYYYMMDD-HHMMSS-xxxx` with files in them. The
  older nameless/empty ones on the Thor (`.../saves/crashes/2026121*`) predate the fix; they are app-owned, so adb
  cannot delete them: remove them from a file manager.

### Extended picture on the lower screen outside dungeons (2026-12-16)
- User decision: the lower screen is not a mirror. Outside the dungeon loop it shows what lies directly below the top
  screen; in the dungeon loop it keeps the panel (dimmed while paused or in a cutscene). The mirror code
  (`SetSecondaryMirror`) is gone.
- Kazarov patch, `gfx::SetCanvasExtension(rows, shown_width)`: the main raster becomes `1920 x (1080 + rows)`
  (`DesiredMainExtent`, so every resize path follows; `g.canvas_extra_raster` records it). `MainMapping` places the 4:3
  frame in the raster's upper part (scale and offsets from the top screen's rows only), so the top screen's picture is
  unchanged; Fill mode then extends 3D, culling box and frame-covering 2D into the rows below, as it already does at the
  sides of a wide window. `PresentImage` blits only the upper rows to the swapchain (FSR is skipped while extended);
  `PresentSecondary` blits the lower rows, centred, `shown_width` of the raster's width wide, to the second display.
  `UiSideShift` keeps anchored HUD on the top screen. The raster is remade (contents lost) when the request changes.
- Physical sizing (assumed, tune on the Thor): the upper screen is 1920x1080 at about 367 ppi, the lower 1240x1080 at
  about 417 ppi, so the lower spans 1091x950 of the upper's pixels: `kExtensionRows = 950`, `kExtensionShownWidth = 0.568`
  in thor_panel.cpp. The bezel gap is ignored (0 rows). Adjust if the join looks off.
- `thor::DrawPanel` turns the extension on when the loop is not the dungeon (`InDungeon()`), off in it. It resets the
  extension only when the second display goes away.
- Test aid: `KZ_CANVAS_EXTRA=950` on a PC build makes the raster taller; `--headless --window 1920x1080 --screenshot`
  then writes the whole 1920x2030 raster (ReadbackFrame reads the full image), which shows the lower screen's part.
- Seen so far: the world continues below the frame (town and dungeon). In the PC screenshots the ground right under the
  original frame edge is a different, magnified piece of geometry (the game clips some meshes at the 4:3 frame), and a
  dungeon floor's ground ends about 560 rows down. Cost: about 35 FPS in Palm Brinks on the Thor with the 1920x2030
  raster (game logic holds 60/60); `video.render_scale` / a lower raster would buy it back.

### Lower-screen modes: panel, extended, movie (2026-12-16, later)
- User feedback: FMVs break under the extension (push them to the top screen), and cutscenes showed the item panel
  (use the extended view there; the panel is for actual play).
- `thor_panel.cpp` now picks one of three modes each frame: `Panel` (dungeon loop and `InPlay()`), `Movie`
  (`MoviePortOpen()`, new in `video/movie.cpp`: a movie is open; extension off and the lower screen black), else
  `Extended` (towns, title, pause menu, dungeon cutscenes and loading). A change must hold 20 frames (2 for a movie)
  before the renderer's raster is remade, so brief state flickers do not rebuild it. State resets if the second display goes.
- Verified on the Thor by log: raster 1920x2030 while loading/map, 1920x1080 in free play, 1920x2030 at the Y menu and back
  to 1080 when it closes. NOT yet exercised: an actual FMV (the opening/ending), so `MoviePortOpen()` is untested in play.

### Performance log lines (2026-12-16)
- `thor_panel.cpp` `LogPerformance()` (once per game frame, while the second display is up) turns on Kazarov's frame
  timings (`gfx::SetFrameTimingEnabled`) and drains them (`TakeFrameTimings`) once a second. It writes, in category
  `gfx`, one line for any window with a stall (a presented frame or a game frame over 50 ms, marked `STALL`) and one
  window in ten otherwise:
  `perf[ STALL]: loop N mode panel|extended|movie raster 1080|2030  ticks X/s (max ms)  presented Y/s (max ms; <=1.25p a <=2.25p b <=3.25p c longer d)  cpu display avg/max  gpu display avg/max  canonical cpu avg/max gpu avg/max`
  (`p` is one 60 Hz period; `ticks` is game frames, which the game runs at about 30/s in many scenes.)
  Find a cutscene's hitch with `grep perf logs/<session>.log` and read the lines around the time; script compiles
  (`luau: compiled ...`) and `main raster` lines are in the same file for correlation.
- First reading on the Thor (a long session, so the device may have been warm): Palm Brinks extended 2030 rows: display
  GPU 17.7 ms, presented 25-28/s; dungeon free play 1080 rows: display GPU 15.0 ms, presented 15-29/s, ticks 26-27/s. So
  the extension costs about 3 ms of GPU per display frame, not a doubling; most of the lost frame rate is the device
  (compare the 57 FPS seen earlier in a cooler run).

### Cutscene slowdown and the adaptive cap (2026-12-16)
- Cause found from the perf lines: in a Palm Brinks cutscene (`m06b_1`) the display frames needed 43 ms of GPU (normal
  15-20 ms) with the 1920x2030 raster, so it ran at about 16 FPS; the tick-side render stayed at 13 ms, and a script
  compile cost one 240 ms hitch only.
- `gfx::SetCanvasExtension(rows, shown_width, height_limit)` gained a cap. `LogPerformance()` (thor_panel.cpp) caps the
  extended raster to 720 output rows (1280x1353) after 3 consecutive one-second windows with display GPU time over 30 ms,
  and restores it after 5 windows under 9 ms or at any mode change. Both log a `perf:` line. Checked on the Thor with a
  temporary 10 ms threshold in Palm Brinks: the raster went to 1280x1353, GPU per display frame fell from 17 to 9 ms and
  presentation rose to about 50/s, and it restored when light. The shipped threshold is 30 ms.
- Replay of the cutscene (Thor in high performance mode, which changed little): display GPU time climbed 16 -> 45 ms over
  about 8 s; the level-1 cap (30 ms trigger) at 23:17:24 brought it to 24 ms and presentation from 11 to 22/s, and it
  restored at 23:17:49. Second step: the trigger is now 22 ms (about 45 fps), and a level-2 cap (540 rows, 960x1015, about
  0.28 of the full raster's pixels) follows if level 1 is still over 22 ms for 3 windows. Restore needs GPU time under 9 ms at
  level 1 or 5 ms at level 2 for 5 windows (those are about 17-18 ms at full size, under the trigger, so it cannot flap).

### Outlines and the lower view (2026-12-22)
- **Cause of the low frame rate on the Thor's own driver:** each outlined part of a character (11 on a quiet floor) was blended five
  times over the whole 1920x2030 raster in display frames. The renderer bounds them to the object, but `outline.cpp` allowed that
  only where the driver has a dynamic colour write mask (to reset alpha alone outside the bounds). The Thor's driver has none; the
  Turnip ones do, which is why they looked four times as fast. `KZ_PERF_PRESENTATION_REGIONS=1` shows it: `fallback=11.0 roi=1.000`.
- **Fix:** without the mask the alpha outside the bounds is left alone, as in the tick's own image, and the parts are bounded
  (`outline.cpp`, `patches/kazarov-outline-bounds.patch`; now `fallback=0.0 roi=0.014`). Outlines look the same.
- **Measured (own driver, 60 FPS cap, display GPU time):** Rainbow Butterfly Wood 40 FPS, 20.7 ms -> 60 FPS, 8.3 ms; Palm Brinks 15.6 ms ->
  5.5 ms. Towns 0-4 and a floor of every dungeon while running: 60 FPS. Six town starts of six fast (before, some stayed at 42).
- **The view below the top screen is not drawn while a page covers it** (`CoverExtension`): almost half the pixels. A second after a
  page opens the raster goes to 1080 rows; it is back at once when the page closes.
- **Still dips:** Mount Gundor, a big monster close to the camera with no page open: 40-45 FPS for about three seconds, on every driver. The
  tick's image and the display frame take 9-13 ms each. With the view below off, or a page open, it holds 55-60.
- The Switch build's switches (`KZ_DEAD_ALPHA_RESETS`, `KZ_OUTLINE_TILES`, `DC2_OUTLINE_EDGE_DEPTH`, `KZ_OCCLUSION_PREPASS`,
  `KZ_ALPHA_PREPASS_INDICES`, `KZ_ADDITIVE_LAYER`) and V-Sync made no useful difference here.
- Compare drivers knowingly: a test run directory has its own `config.json`, with the device's driver unless `gpu_driver` is set.

## Custom GPU drivers (2026-12-16)
- **Use:** put a driver package (a Turnip `.zip`, or its unzipped folder) in `<run dir>/drivers/` (on the Thor
  `/sdcard/Android/data/org.themoonpeople.chronicletwo/files/drivers/`), then Settings > Display > **GPU driver** cycles
  System / each package found. It applies at the next start (Vulkan opens once). Stored as `video.gpu_driver` in
  `config.json`, never in a save; empty is the device's driver. A driver that is missing or fails to load logs a warning
  (`gpu driver:`) and the game starts with the device's.
- **How it works:** `platform/gpu_driver.cpp` reads `meta.json` from the package, copies its `libraryName` into the app's
  private `files/gpu_driver/` (Android refuses to load a driver from storage anyone can write), and opens it with
  libadrenotools (`adrenotools_open_libvulkan`, `ADRENOTOOLS_DRIVER_CUSTOM`). The handle goes to the renderer through
  `gfx::SetVulkanLibrary`.
- **Renderer change:** Kazarov was linked straight to the device's `libvulkan`, so it could not use another. On Android its
  Vulkan commands are now arm64 trampolines (`vulkan_dispatch_android.cpp`, list in `vulkan_commands_android.hpp`) that
  jump through a table filled from the chosen library (`dlsym`), then from `vkGetInstanceProcAddr` once the instance
  exists. The window surface is made through the same table instead of SDL's (`CreateWindowSurface`), because SDL's would use
  the device's library. A command the renderer starts using must be added to the list (a missing one is an
  undefined symbol at load).
- **Build:** `build-android.sh` clones libadrenotools at a pinned commit into the toolchain folder (BSD-2; not in git) and passes
  it as `-DADRENOTOOLS_DIR`; its four hook libraries ship in the APK beside `libmain.so` (`extractNativeLibs` was already on).
- **Measured on the Thor (Palm Brinks, extended view, 1920x2030):** display-frame GPU time 14 ms on the device's driver
  (Vulkan 1.3.128), 3-4 ms on Mr_Purple T30 (Vulkan 1.4.359), 5 ms on Turnip Gen8 V39 (1.4.367); both run the town without
  errors. The Gen8 package says A8xx but reports and runs on this Adreno 740. Heavy cutscenes (the `m06b_1` one) are still to retest.

## Save sync (2026-12-16)
- **Use:** Settings > Game > **Save sync folder** (Left/Right) opens Android's folder picker; choose a folder in Google Drive, a
  Syncthing folder, or any folder the PC also reads, and allow access. Choosing again turns it off. **Sync saves now**
  runs it by hand. The row shows the folder and when it last synced, or "Failed: ...".
- **PC side:** run the PC build with `--save DIR` (or `DC2_SAVE=DIR`) pointing at the same synced folder, or copy the files by
  hand. The files are the game's own, unchanged, in the layout of the save root (`<run dir>/saves/`): `saves/` (the
  numbered `BESCES-51190dkcl<N>.json` saves and `autosave.json`), `mc0/` and `mc1/` (photo album and Extras, each entry in
  its own folder), `imported/` and `quick_loadout.txt`, which is what docs/PC.md says to back up.
- **Fixed 2026-12-21:** before build 1281 the sync covered only the files directly inside `mc0/` and `mc1/` and
  `quick_loadout.txt`, a layout from before upstream moved saves to `saves/*.json`. So **no save slot was ever synced**:
  the user's sync folder held only `quick_loadout.txt`. Now the four folders are synced with their sub-folders; files
  being written (`*.tmp`, `*.sync`) and hidden ones are skipped.
  Device-only files (pipeline cache, logs, crash reports) are not synced.
- **How:** `ChronicleTwoSaveSync.java`. The game only reads and writes its local `saves/`. A sync runs before the game starts
  (up to 25 s, then it carries on in the background), every 15 s while the game runs once a changed save has been quiet for
  5 s, and when the game is paused or closed. A file that changed on one side since the last sync is copied to the
  other (a pull goes through a temp file and a rename). If both changed, the newer wins and the older is kept in
  `save_sync_backups/<time>/`. Nothing is ever deleted. What was last seen is in `save_sync_state.json`.
- **Where the choice lives:** the folder is Android SharedPreferences (`save_sync`), needed before the native game starts; it is
  not in `config.json` or a save.
- **Verified on the Thor with a local Documents folder:** a first sync, a new local save going out, a change in the folder
  coming in, and a conflict (the newer won, the older was backed up). Not tried against real Google Drive or Syncthing, and not
  with a PC running at the same time. Test aid: `am start ... --ez chronicle.pick_sync true` opens the picker.
- **Limits:** a Drive folder syncs as fast as the Drive app's provider lets it; a save changed on the PC while the Thor game
  is running arrives at the next start (there is no mid-game pull). The write to the folder is not atomic.

## Tab bar and pages (2026-12-16)
- **Layout:** the lower screen is the extended picture everywhere except a movie (black). In a dungeon or a town (loops
  `LOOP_DUNGEON`, `LOOP_EDIT`) a bar sits over its foot (the bottom 150 of 1080 design rows): six tabs on the left (ITEMS, MAP,
  WEAPONS, PARTY, RIDEPOD, INVENT; the last two are greyed until the game reaches them) and the three active-item buttons on
  the right. A tab opens its page over the whole screen, and its tab (or another tab) closes or changes it. Pages never pause
  the game.
- **Pages:** ITEMS is the old always-on board (status band, bag grid, help text, trash; drag a bag item to a bar button). MAP,
  WEAPONS and PARTY are placeholders. The MAP plan: the floor map in a dungeon, and only the area's name outside one.
- **Renderer:** `gfx::SetSecondarySource(target, strip)`: with the extension on, a strip < 1 draws the bottom `strip` of the panel
  over the extension's foot (blit, no blending: the bar is opaque); 1 draws the whole panel instead of the extension.
- **Touches:** handled in the draw (`HandleTouches`), so tabs answer in towns, menus and pauses. What they decide to do to the
  game (use, move, discard) is queued and done by `ProcessTick` at the dungeon tick's safe point, as before; items stay
  disabled (dimmed) while the game is not in play.
- **Log:** `thor: page <name>` when a page opens or closes. Checked on the Thor by tapping the bar over adb: all four built tabs,
  the closed toggle, the greyed tabs ignored, and a bag-to-slot drag reaching the bridge. How it looks is the user's to judge: a lower-display screenshot over adb
  returns the system's panel, not ours.

## Map tab (2026-12-16)
- **Dungeon:** `thor::ReadMap()` (thor_bridge) reads `AutoMapGen`: `GridCells()` (kind, wall, visible, attr), `grid_w/h`, `cell_w/cell_d`,
  `minimap_enable`, and the player from `MainChara__2->position / cell size` (a cell's centre is its whole number). The page draws
  the cells the game's mini map has revealed, as flat colour with their walls: path, room, door (red), healing point (green),
  way in/out (blue); unexplored cells show dimmed only when the floor says so (`MINIMAP_REVEAL_ROOMS`); a blinking white square
  is the player. Boss floors have no map (`boss_map`), and the page says so. Not drawn yet: monster, treasure and geostone symbols.
- **Outside a dungeon:** `AreaName()` is the town scene's map file name (`GetMainScene()->GetMapName`, e.g. `s32`), which is
  not a friendly name. The real names are in `mapname.mes` / the world-map tables (`WMAP_POS_DATA::name`, `spi_wmappos_tbl`),
  loaded only when the world-map menu is built; mapping them is the next step for towns.
- **Checked on the Thor:** the page opens, and a debug line (`thor: map ...`) shows what it read: a 14x14 grid, 86 cells with parts,
  3 seen at the start of the floor, the player on a seen cell. Not yet checked: how it looks, or after exploring.

## Map symbols, items slider, Nintendo layout (2026-12-16)

- **Map symbols.** `thor::ReadMap()` asks the game's own symbol sources (`GeoStone`, `ActiveMonster`, `TreasureBoxMan`,
  `RandomCircle` `DrawMiniMapSymbol`) what the mini map would draw. `CMiniMapSymbol::DrawSymbol` (`object/dun/automap.cpp`) first
  offers each symbol to `thor::CaptureSymbol`, which, while `ReadMap` collects, takes it instead of drawing. Shown when its cell
  is seen, or everywhere with `MINIMAP_REVEAL_SYMBOLS` (the Magic Crystal). Drawn as red (monster, blinking ones blink),
  orange (treasure box), yellow (circle) and pink (geostone) squares. Verified by log (symbol count); look unverified.
- **Items page.** The UP/DN buttons are replaced by a slider (track and thumb) on the grid's right: drag or tap it. A dragged
  item held at the grid's top or bottom edge scrolls a row after about 0.3 s, then every 0.25 s.
- **Nintendo layout (Android).** Once per install (marker `.nintendo_layout` beside `config.json`), `ConfigLoad` sets
  `input.glyph_device` to `switch` if it was `auto`, and binds cross/circle/square/triangle to SDL `b`/`a`/`y`/`x` where the
  player had no binding of their own, so confirm is the button labelled A. Later changes in the Controls page stay.

## Weapons tab: spindle, synthspheres, Spectrumize (2026-12-16)

- **Layout.** Left: a vertical spindle of the character's weapons (equipped ones and the bag's of that character's types; fishing
  rods left out); swipe vertically to turn it, tap a neighbour to bring it to the centre. The centre card shows WHP, ABS, ATK,
  DUR, synthesis points left and the non-zero attribute values (labelled P1..P8 until the game's names for them are mapped).
  Right, top: the bag's synthspheres (`ITEM_DATA_SPECTOL`), drag one onto a weapon. Right, bottom: the whole bag; items retail
  would offer Spectrumize for are bright, the rest dimmed. Both lists have a slider.
- **Fuse.** Drop opens a confirm with the points before/after and the stat changes (`PreviewFuse`, run on copies). Confirm queues
  `Action::Fuse`; at `ProcessTick`, `FuseSphere` calls retail's `AfterSpectolFusion(weapon, copy)` and `DeleteNum(1)` on the sphere.
  Refused when `RemainFusion() < spectol_value` (the dialog says so).
- **Spectrumize.** Tap a bright item: a count picker (-, +, MAX, up to retail's limit: stack size, 100, or 1 for coins). Confirm
  queues `Action::Spectrumize`; `Spectrumize` mirrors `IsSpectolTrans` step 1: copy the item with `num = count`, `DeleteNum(count)`,
  take the same place (whole stack) or `SearchSpaceUsedData()`, `ToSpectolTrans(place, -1)`. The new sphere is shown first, framed, "NEW".
  Allowed when `IsSpectolTrans() && IsTrush() && IsDispTrushCommand() && CheckFishingWeapon() != 1`.
- Both actions run only at the dungeon safe point (`CanAct()`); the confirm buttons are dimmed and ignored otherwise.
- Verified: both builds compile. Not yet exercised on the Thor.

## Town view on the Map tab (2026-12-16, first try: Palm Brinks)

- Outside a dungeon (`LOOP_EDIT`) the Map page draws the shape of the map the player is in. `thor::ReadTown()` builds a
  `TownModel` once per map (re-built when `CMap*` or `place_parts_num` changes): every shown placed part's collision
  triangles (`CMapParts::GetPoly(1, ...)`, world space), a shade from the normal's `y`, steep ones as walls; and the event
  points (`func_point` of the map and of each placed part, world position from `frame.GetLWMatrix`), doors being
  `FUNC_EVENT_DOOR|ED_DOOR|CLOSE_DOOR`, ladders likewise; plain events are kept but not drawn.
- Drawing (`DrawTownView`): CPU projection (yaw, tilt, zoom, centred on the player), triangles binned by depth far to near
  and clipped to the view, drawn flat-shaded as one `Draw2D` triangle batch; orange poles with diamonds for doors, blue for
  ladders, a white arrow for the player along its heading. Drag turns/tilts; +, -, RESET buttons.
- Unverified: look, performance, whether heading is the right way round, whether every door is flagged as a door.
  The log line `thor: town model of <map>: N triangles, M marks` says what was found.

- **Dungeon 3D map.** `ModelFromMap(MapSnapshot)` extrudes the automap grid into the same `TownModel` (a tinted floor quad per
  revealed cell in the flat map's colours, gold wall quads 0.6 cell high along the wall flags, monsters/boxes/circles/geostone as
  poles with diamonds, the player's arrow from `MainChara__2` rotation), drawn by `DrawTownView`. The FLAT/3D button (bottom
  right of the Map page, dungeons only) switches back to the flat grid. Unverified on device (the Thor was not connected).

## Items page in the game's look, long-press menu (2026-12-16)

- The bag grid is now the game's item board: six columns by five rows of bare icons on a gold-framed leather panel (no cell
  boxes, no names), the stack count at each icon's corner, a dashed light-blue frame round the chosen one. Below it a name
  plate (name, count, two lines of help) and the trash. Dragging shows just the icon.
- **Long press** (0.45 s resting on a bag item) opens a menu with the commands retail's confirm would offer that can be done from
  here: `ItemCommands(place)` gives USE ON MAX/MONICA (items `GetUsedItemAfterEffect` accepts), SET AS ACTIVE ITEM (greyed with no
  free or same-item slot), SPECTRUMIZE (opens the count dialog), THROW AWAY (confirm dialog). Equip/repair/status are not
  offered yet (equipping live needs the character model reloaded). Actions run at `ProcessTick` like the rest.
- The synthesis/Spectrumize dialog is now shared (`DrawDialog`/`DialogTap`) between the Weapons and Items pages, with a new
  throw-away confirm.

## Item menu on tap, press feedback, weapon detail and Build Up

- A tap on a bag item selects it and opens its menu (the long press is gone); dragging never opens it. Every button, tab,
  item cell, card and menu row lights while pressed, and for ~0.2 s after a tap (`Pressed`/`PressTint` in `thor_panel.cpp`).
- Weapons tab: tapping the centre weapon opens a detail over the spindle: WHP/ABS, synth points, every stat against what the
  chosen build-up needs, the (up to 3) build-up options with READY/STATS/ENEMIES, and a BUILD UP button.
- The rule is retail's `CGameDataUsed::IsBuildUp`: each of attack and the eight attributes must reach 90% of the target
  weapon's starting value (`wepdat` `buildup_weapon`), and `CheckBuildUpMonsterCondition` (enemies defeated) must hold.
  `thor::ReadWeapons` keeps the figures (`WeaponCard::have`, `BuildOption::need`), `thor::BuildUpWeapon` re-checks and calls
  `BuildUpWeaponTrans` (no animation; the model changes on the next equip).
- With the detail open, the synthsphere list is sorted by how much each closes the gap to the chosen option, tagged
  "HELPS +N <stat>"; spheres that help nothing are dimmed.
- Not yet verified on the Thor: all of the above, including building up an equipped weapon.

## Baked 3D maps (baker prototype, 2026-12-16)

The map page's 3D view is moving from the extruded grid / collision triangles to the game's own models, shrunk and with their
textures, baked ahead of time rather than drawn a second time.

- `scripts/bake_map.py <data.zip or extracted dir> <map, e.g. d01e01> <out dir>` (Pillow + numpy) reads the converted game
  data (glTF per room piece, `gameplay/map/**/<map>.map.json` for parts, placements and the `anime` points that turn pieces,
  `textures/map/**` PNGs), writes `<map>.map3d` and a preview `<map>.png`. Output is generated from the user's own data and
  never committed.
- Format `M3D2`: models (triangles: f32 xyz + u16 uv), parts (named lists of instances: model, spinner id, 3x4 matrix),
  placements (part + matrix; a fixed map has them, a dungeon floor has none because the game places its room parts when it
  makes the floor, so the loader places the baked parts where `CMap::place_parts` has them), spinners (axis, speed), marks
  (events: door/exit, ladder/stairs, other), one RGBA8 atlas (all of a map's textures shrunk to 64/32/16 px tiles).
- UVs are clamped (the game's sampler mode), not wrapped; wrapping per vertex smeared walls.
- Checked on PC with the preview picture: Channel Entrance (`d01e01`, 9 parts, 10 placements, 5 spinning pieces: the side
  wheels at x = +-420), a house interior (`a01ia`, roof hides the inside: needs a cut-away) and the dungeon kit `d01f01`
  (238 room/door parts, 15 textures, 2 MB).
- To do: runtime loader and renderer on the Thor (draw placed parts, turn spinners, cut away ceilings above the player's
  height), room-part placement from the live floor, a C++ port of the baker so the device can bake from its own data.zip
  (until then: bake on the PC and push the `.map3d` files to the run directory).

### On-device map baking (2026-12-16)

Everything is made on the device from its own game data: `port/src/thor_mapbake.cpp` (a C++ port of `scripts/bake_map.py`)
reads the scene file, glTF pieces and PNG textures from `datapacks::Base()` on a worker thread the first time the Map page
needs a map, shrinks the textures into one atlas and builds the model in memory (no files written, nothing shipped).
`ReadTown` swaps the collision triangles for the baked, textured ones when ready (`TownModel::baked`), and the town view draws
them from an atlas texture with the same depth-binned painter, with the turning pieces remade every call.
- Verified on the Thor, Channel Entrance (`--jump town:22`): `baked map d01e01: 14 models (8137 triangles), 9 parts, 10 placed,
  18 textures, 5 spinners` in about 100 ms; the lower screen shows the textured level (checked with `adb shell screencap -d
  <display id>`, which works for the lower display: ids from `dumpsys SurfaceFlinger --display-id`).
- Spinners: the game keeps an `anime` point's param/speed in degrees (`CObjAnime::SetParam` does `PI * param / 180`) and
  steps it once per game tick (60 / `mgFrameRate` a second); the baker converts to radians and the view turns the piece about
  its own origin. The wheel model (`d01g06-m`) is a 320-wide disc, 120 thick, centred on its origin, so that is its pivot.
  Checked on the Thor: two screenshots 20 s apart differ only around the wheels.
- Roof cut-away (ROOF CUT / ROOF ON button, bottom right of a baked map): when a triangle lies over the player's spot (seen
  from above, 60+ units above their feet) the player is under a roof, and every roof or ceiling face (|normal.y| > 0.25) above
  that height is left out; walls stay. Checked on the Thor in the house interior `a01ia` (bed, rug and lanterns show) and under
  the Channel Entrance plateau.
- Not yet: dungeon floors (kit parts placed from the live floor), friendly area names.

## Inventions tab: ideas in this room

The INVENT tab lists the ideas a photograph of something in the current room can give, with a tick once the idea book holds
each one. `thor::ReadIdeas()` (thor_bridge.cpp) walks the `FUNC_POINT_INVENT` points of the active map(s) and of every placed
part, keeps each `invent.neta_no` once (30001 is an NPC marker, skipped), and names it with the game's own
`GetPhotoNameStr` (the picture-name table `neta2.lst` is already loaded at start-up, so names follow the game language).
State per idea: **learned** = `CInventUserData::CheckNetaFlag(id) >= 0` (ticked); **photo taken** =
`CheckNetaFlagHavePhoto(id) >= 0` but not yet in the book (the game adds a photo's idea to the book when the photos are
reviewed in the invention menu); otherwise empty. The list is cached per map/part count and the state re-read each frame.
The page has a scroll bar for rooms with more than 24 ideas (Palm Brinks has 31).

Also fixed on the way: the scene accessors `CScene::GetMap/GetCharacter` clear a slot whose resources are momentarily retired,
so the panel now uses read-only peeks (`PeekMap`, `PeekCharacter`); a pause-menu crash (null character in `MenuManualDraw`)
came from the panel clearing the player slot. `CheckInventItem`'s `teigi_buffer` needed `alignas(16)` (arm64 abort in
`stSetBuffer`; upstream bug).

Not verified on the Thor: the tick itself (the test save's idea book is empty); dungeon rooms (the dungeon scene is read
through `DngMainScene`, untested).

### Hints and the found filter

Each idea row shows a hint: where its photo point lies from the player (`RIGHT AROUND YOU`, or `NEARBY` / `A WALK AWAY` / `FAR`
plus a compass word, and `UP HIGH` / `DOWN LOW` for a height difference over 300). North is the top of the map page
(-z in world space, +x east), checked against the town map in Palm Brinks. The point's position comes from the func point's
local-to-world matrix (placed parts are referenced to their own frame first). The game has no written hints, so these are
derived, not authored. An orange square in the tick box marks a carried photo that is not in the idea book yet. The
HIDE FOUND / SHOW FOUND button in the header filters out the ticked ideas (UI state only; not saved anywhere).

### Written hints

Tapping an idea row opens a hint card: the idea's name, then where the community list of Dark Chronicle's ideas says to find
it (area, text, and a note when it can be lost for good as the story goes on), then the live direction from the player. The
list is `scripts/data/dark_cloud_2_ideas_and_scoops.csv`; `scripts/gen_idea_hints.py` turns its 156 `Idea` rows (scoops are
left out: they are taken of enemies, not places) into `port/src/thor_idea_hints.cpp`, which is compiled in. Rows are matched
to the game's own idea names by lower-cased letters and digits; 148 of the 156 match (the rest are named differently in the
game, e.g. "Show Window" is "Window" there) and show the direction only. A name that appears in several areas lists each one.
The CSV is a fan-written guide, not game data, so it is the one piece of non-retail content shipped in the repo.

## Medal tracker, Build Up preview, missable-photo alerts (2026-12-17)

**Medal strip (Map tab, dungeons).** `thor::ReadMedals()` reads, without writing anything: `DNGMAP_ROOM_INFO` of the floor
(`BattleAreaScene->floor_manager.GetDngMapFloorInfo(floor)`: `fast_destroy_time` in 1/60 s, `practice_type`,
`practice_param`), the floor's save record (`DNG_FLOOR_SAVE::flag`: `FAST_DESTROY_CLEAR`, `PRACTICE_CLEAR` mean the medal is
already earned), `BattleAreaScene->timer` (game ticks), `subject_counter` and `practice_actions`. Clear-in-time uses retail's
own sum from `IsClearMostFastDestroy`: `(play_time - subject_counter) * 6 / 5` in 1/60 s (play time counts 50 units a second,
so that is real time). A time-limit condition compares `timer` with `practice_param`; ticks are `mgFrameRate / 60` seconds
each. The six condition types (time, items only, one weapon only, ridepod only, monster only, no healing) break exactly when
retail's `IsClearPractice` would fail them (the action bits in `practice_actions`; `DNG_PRACTICE_ACTION_HEAL` for no
healing). Enemies left = `ActiveMonster->GetMonsterNum(-1)` + `TreasureBoxMan->MimicCount()`, the sum retail uses to decide
the floor is cleared. A gold frame on a cell = medal already earned. Seen on the Thor (dungeon 2 floor 2 test floor: "CLEAR IN
4:45", "SWORD ONLY, ON TRACK", enemies); the countdown running down was not watched, because `--jump` does not count play time.
A real run should confirm the clock speed.

**Build Up preview (Weapons tab).** `BuildOption::leads` lists, for the chosen build-up, the weapons it builds into and the
ones after those, from `buildup_weapon[3]` of `GetWeaponInfoData`. Drawn as "THEN ..." under the option rows (the stat bars
were tightened to make room). Not yet seen on the Thor: the test save has no weapon with a build-up.

**Missable-photo alerts (Inventions tab).** `scripts/gen_idea_hints.py` also writes `AlertRows()`: every scoop and every idea
the list marks missable (50 rows). A banner at the foot of the page counts the missable ones for where the player is and opens
a card with each one's trigger text. Dungeons are matched by number (0 to 6 = Underground Channel, Rainbow Butterfly Wood,
Starlight Canyon, Ocean's Roar Cave, Mount Gundor, Moon Flower Palace, Zelmite Mines; number 1 confirmed on the Thor), Palm
Brinks by its map name (`m01`); other towns are not matched yet. In Starlight Canyon the banner also says the time of day
(`CMap::GetNowTime`) for the sun and moon photos. Each row has the game's
own photo number (`neta_id`, from `neta2.lst`; `PHOTO_NO` in the generator), and `thor::HasPhoto` leaves out what is in the idea
book, among the carried photos or marked obtained in the scoop memo.

## Dungeon floors on the textured 3D map, bigger medal strip
- The medal strip is a row of its own under the floor title (three 390x84 cells, size-4 text); the map view starts below it
  (`g_view_dy`, `TownView()` etc. are functions now). The ROOF toggle sits left of FLAT in a dungeon.
- `thor::ModelFromFloor` places the baked kit's parts (the baker's `Baked::parts`, no placements for a floor) at each live
  `CMapParts` (`place_parts[p].frame.GetLWMatrix`), keeps only triangles over explored cells (all of them with the floor's
  map item) and scales world units to cells. The grid model remains as the fallback while the bake is not ready.
  The view is framed on the explored part. Verified on the Thor: Underground Channel floor 2 shows the textured room.

## Party tab (Max / Monica switch)
- `thor::ReadParty()` shows both characters: HP, and the two weapons each (WHP/ABS) read straight from
  `CUserDataManager::chara_data[c]` (`equip[CHARA_EQUIP_MELEE/SUB]`), so the other character's gear is visible too.
- Whether a switch is allowed is retail's own answer: `CheckQuickChange(c, &reason)` (party membership, `chara_change`
  flags, the floor's `DNG_FLOOR_DISABLE_MAX/MONICA` seals, alive, not stopped or stone). The button shows the reason in its
  place when not ("NOT IN THE PARTY YET", "NOT ON THIS FLOOR", "DOWN", "CANNOT MOVE", "WAIT").
- `thor::SwitchCharacter()` (ProcessTick, needs `CanAct()`) does what `DngMainKey` does for L3: `ChangeSetUnit(
  DNG_CHANGE_UNIT_PARTNER)` (refuses while the last change effect plays), then the same hand-over to
  `MENU_OPEN_MAIN_CHARA_BG_DUNGEON`. The port's own quick-change loader and effect then run, so it looks like the stick press.
- Verified on the Thor (Underground Channel floor 3, Monica temporarily unlocked through a local test edit that is not
  committed): Max to Monica and back, top screen and both panels follow, no crash. Towns (EditLoop quick change) and the
  ridepod / monster change (`DNG_CHANGE_UNIT_RIDE`) are not wired yet.

### Ridepod and monster forms on the Party tab
- Each card has a second button: Max's RIDEPOD, Monica's MONSTER (and LEAVE RIDEPOD / LEAVE MONSTER while in the form).
  `thor::ChangeForm()` runs `ChangeSetUnit(DNG_CHANGE_UNIT_RIDE)` and the same hand-over as `SwitchCharacter()` (both go
  through `StartChange`). `ReadParty()` takes the form into account: the card of the character whose form is being played
  stays PLAYING ("IN RIDEPOD" / "MONSTER"), and the partner switch is refused while in a form ("LEAVE THE RIDEPOD"),
  as the stick buttons do. The other character's form button says "SWITCH FIRST".
- Reasons shown when the form is not available: "NO RIDEPOD YET", "NO BADGES YET", "NOT NOW", "WAIT".
- Verified only as far as the request: on the test save (no built ridepod) the button queued the change (`thor: change to
  unit 2`), the character-change menu ran and closed without changing, and play went on normally. Entering and leaving a
  real ridepod and the monster form needs a save that owns them: **not yet confirmed on the Thor**.

### Lost taps on the Party buttons, Monica hidden until she joins (2026-12-20)
- User report: the RIDEPOD button "seems to do nothing, it took a few attempts". Cause: the Party tab cancelled a press
  on any move event before the lift, and a thumb on the touch screen nearly always moves a pixel or two, so only a
  perfectly still tap went through (the Settings tab already ignored moves). Moves now keep the press; the lift on the
  button decides. This affected SWITCH as well.
- A change tapped while the character is busy (`CanAct()` false: mid-swing, hit, or the last change's effect still
  playing, when `ChangeSetUnit` refuses) used to be dropped. It now waits up to 45 ticks (about 0.75 s at 60 fps) and is
  logged as refused after that. Only one change can be pending, and one per tick batch, so a double tap cannot switch
  there and straight back.
- Monica's card and its buttons are not shown (or hit) until she is in the story's party
  (`CheckQuickChange(1) & QUICK_CHANGE_STATE_IN_PARTY`, `PartyMember::joined`); floor seals still show NOT ON THIS FLOOR
  once she has joined.
- Verified on the Thor (build 1270, `--jump dungeon:1`, a save where Monica has not joined): the Party tab shows only
  Max's card. The tap fix needs a real thumb (adb taps do not move): not yet confirmed by hand.
- Confirmed by hand (build 1272, Underground Channel, a screen recording of the user playing): RIDEPOD put Max in the
  Ridepod within a second of the tap (the button turned to LEAVE RIDEPOD / IN RIDEPOD), and LEAVE RIDEPOD brought him
  back as quickly, several times through the floor.
- Confirmed by hand (2026-12-20, launched from Cocoon): the Party tab's SWITCH changes between Max and Monica.

### Ridepod tab hidden (2026-12-20)
- The RIDEPOD tab had no page (it was drawn greyed out), so it is off the bar: `kTabShown` in `thor_panel.cpp`. The six
  remaining tabs share the bar left of the active-item buttons (x 16..768, 8 apart, about 119 wide each, up from 98).
  Page numbers are unchanged (Ridepod keeps 4), so bringing it back is a one-value change.
- Plan (user's idea): no separate tab. When the Party tab's RIDEPOD button has put Max in the Ridepod, the lower screen
  shows the Ridepod's information and controls (parts, its HP and fuel, its weapons) until he leaves it.
- Verified on the Thor (build 1270): six tabs across the bar, robot gone; the Party tab opens from its new place.

## Friendly area names
- The Map tab's town title uses the game's own area name: `thor::AreaTitle()` takes `GetMapTitle(map_no)` (the name the
  pause menu shows; map 10 uses `now_sub_map_no`, as `MenuMainInit` does) through retail's `ConvertFontCode`, keeping plain
  ASCII. If the game has no title for the map the page falls back to the map's file name.
- Verified on the Thor: "PALM BRINKS" (map 10) and "CHANNEL ENTRANCE" (map 22) in place of M01 and D01E01. Other towns and
  the sub-areas of map 10 are not checked.

### Doors that do not open are not marked
- `FUNC_EVENT_CLOSE_DOOR` ("close_door" in the map script) is a door that only plays the "won't open" motion
  (`editevent.cpp`: the point's event is replaced by a fixed one). The town model no longer marks them. Palm Brinks went
  from about 35 door markers to 7. Doors that are locked by story state rather than by kind are still marked.

## New map renderer, and the townspeople
- **Renderer:** the 3D map no longer sorts triangles by hand and squeezes every picture into one small atlas. The baker keeps
  each picture whole (halved to at most 256 a side, with its alpha; `Baked::textures`, `Vertex::texture`, UVs unclamped), the
  panel makes each into a texture with a mip chain, and `DrawTownView` draws every triangle with the renderer's own depth
  buffer: `Clear` of depth in the view's rectangle, `DepthTest::GEqual`, depth written, a scissor for the view, one `Draw2D`
  per picture, `Wrap::Repeat`, alpha test for cut-out texels. Nearest surface wins whatever the order, so nothing flickers as
  the view turns or the player moves (two frames taken a second apart are byte-identical), repeating textures are right
  (the old atlas clamped UVs to 0..1), and mips stop the shimmer when zoomed out.
- Pure-black shadow pictures (average colour under 24) are not drawn: they were the black patches over the streets.
  Faces with no picture (position-only helper hulls) are still left out.
- **Townspeople:** `TownModel::citizens` is refreshed at every `ReadTown()`: every scene character except the player's slot
  that is shown (`CObject::show`, `draw_off`) and standing on the map (spare slots sit at the origin or far off). Drawn as
  cyan markers on short poles, with "CITIZENS n" beside the title. Palm Brinks: 6, and they move as the game moves them.
  The characters carry no names the panel can use (`CCharacter2::name` is empty for most), so there are no labels yet.

## Who is here (townspeople roster)
- Only one of Palm Brinks' six citizens is in the villager manager (model code `p01_19a`); the rest are event-placed, and the
  game holds no readable names for any, so the markers cannot be labelled from the CSV. Instead the CITIZENS label opens a
  roster over the map: `scripts/data/dark_cloud_2_npcs.csv` -> `scripts/gen_npc_hints.py` -> `port/src/thor_npc_hints.cpp`
  (`NpcRow`), listing the people of the area named by the game's area title, with their usual spot. Cyan square = can join.

## Named townspeople, pinch and pan
- The game names its townspeople: scene character slots 8..63 hold them and `scene->chara[i].chara_no` through `GetNPCName`
  gives the name (the one ClsMes::StepNpcName floats over them: Giles, Fournet, Magenne, Cocos in Palm Brinks). Markers carry
  that name. The CSV is only the recruit list (they are different people), so it stays as the "who is here" roster.
  Slots 122/123 are spare characters parked far off the map and are skipped.
- Two fingers: the Java touch listener sends 10 (distance apart), 11 (midpoint), 12 (lifted) while two pointers are down and
  cancels the one-finger gesture; the panel zooms by the change in distance and moves the view by the midpoint's travel
  (`g_view_pan_*`, RESET clears it). One finger still turns the view.
- The black areas of Palm Brinks are not drawn because m01 has no geometry there: the scene file's 219 placements are all
  there is (218 shown, 1 hidden, same as the live `place_parts`), and the black patches stay black with hidden placements, plain
  faces and black pictures all drawn. They are most likely the other area maps (m02..m08) streamed in at the gates.

## Palm Brinks black areas (first look; wrong, see below)
- `CMap::GetPoly` over the whole map gives 1632 collision polygons, all of them already in the parts' collision (the same
  1632, x -3702..2744, z -943..2214): the game has no walkable surface in the black regions of the loaded map. The map file
  holds 219 placements, all baked (the pack's three unused models are not placements), and the collision floor drawn
  underneath fills only the river and one small patch. So the black is void between the town and the ring of cliff wall, not
  geometry the baker missed; the other areas (Channel Entrance and so on) are separate maps reached through doors and exits.

## Palm Brinks black areas: streamed maps
- The black areas are other maps the town streams into a second scene map slot as the player walks towards them, without
  making them the active map: m04 (seen on the way through town) and m05, Palm Brinks Park. `ReadTown()` now joins every
  loaded slot's name into a bake key ("m01+m05"); `mapbake::Get` bakes each and merges them (`BakeMaps`: model, texture,
  part and spinner indices offset, placements unchanged, the scene files share the world's coordinates). Verified on the Thor:
  in the park the map shows the park's ground, lake, pier, spire and its townspeople; the log reads "scene maps m01+m05".
- Stitched up front: the town loop (editloop.cpp, the sub-map loads) streams m02..m05 (map numbers 11..14) off m01, so
  for m01 the map bakes m01+m02+m03+m04+m05 at once and the whole of Palm Brinks is one map from the start. Any other area
  a town streams in is kept once seen (it stays after the game lets it go). Long area titles drop to size 3.

## Spheda course view
- `ReadSpheda()` reads `GetSphidaPtr()` while `play_flag` is set: `ball_pos`, `pin_pos`, `par_count`, `club_no`,
  `omake_mode`, and the aiming guide's points `mm_line_pos[0..4]` while `mm_line_flag == 1` (the dungeon minigame script's
  draw_shot_guide fills them as it traces the predicted shot). Read-only.
- The Map tab, while a hole is played: the whole floor in 3D (explored or not), BALL and PIN on poles (world positions turned
  into the floor model's cell units, / cell size + 0.5), the aimed arc as a dotted line, and a "shot from the side" strip
  at the bottom of the view (height over distance from the ball; pin marked). Header: par and ball-to-pin distance.
- Test only: `--jump spheda` starts the developer menu's sub-game Spheda hole (dungeon map 2, floor 1, event 4000,
  dbg/sg0.cfg.json). Verified on the Thor: course, ball and pin. The arc needs a shot aimed by hand (not yet seen).
- CLAUDE.md: Spheda moved from out of scope to in scope (read-only), at the user's request.

## APK updater (2026-12-19)

The app updates itself from this fork's GitHub releases (`ChronicleTwoUpdater.java`, started at the end of
`ChronicleTwoActivity.onCreate`, on its own thread so the game never waits for it):

- **Build numbers.** `app/build.gradle` sets `versionCode` to the commit count (`git rev-list --count HEAD`;
  1230 when this landed) and `versionName` to `0.1-dual-<count>`. Releases are tagged `thor-build-<count>`.
- **Check.** `GET api.github.com/repos/SirTobyGirl/Chronicle2-Dual-Screen/releases/latest` (generic User-Agent,
  no account). A tag newer than the installed `versionCode` with an `.apk` asset gets downloaded to
  `files/updates/thor-build-N.apk` (via `.part`, renamed when complete).
- **Checks before install.** The archive must be `org.themoonpeople.chronicletwo`, carry exactly build N, and be signed
  with the installed app's key (`GET_SIGNING_CERTIFICATES`); anything else is deleted.
- **When it installs.** An install closes the app, so it waits (up to a minute) until no game has started this run:
  `nativeBeforePlay` (`platform/android_updater.cpp`) is true until `GetNowLoopNo()` has been `LOOP_EDIT` or
  `LOOP_DUNGEON`. (A first version waited for `LOOP_TITLE` and never fired on the PAL language screen, which runs
  before the main loop.) If the player has already started, the APK stays staged and goes in at the next start,
  before the game loads anything.
- **How.** `PackageInstaller` session with `USER_ACTION_NOT_REQUIRED`. The first update asks the player to allow
  installs from ChronicleTwo (the app was put there by adb or a file manager); after that Android lets it update
  itself without a tap. A declined or failed install is tried again at the next start.
- **Off switches.** Launches with `chronicle.args` (the adb test launches) skip it unless `--ez chronicle.update true`
  is given; a file `files/no-auto-update` turns it off for good.
- **Publishing.** `port/android/release-apk.sh` builds the profile APK at a committed, pushed HEAD and runs
  `gh release create thor-build-N`. It must run on the PC whose debug key (`~/.config/.android/debug.keystore`)
  signed the installed APKs, or Android refuses the update; that is also why there is no CI release job yet. The APK
  holds no retail data (code, luau scripts, glyphs, fonts from the repo); the disc is still converted on the device.

Verified on the Thor (staged APK pushed to `files/updates/`, normal launch): 1230 found staged 1231, checked it, and
opened the installer; the one-time "allow from this source" page appeared, then the update went in and the installer of
record became `org.themoonpeople.chronicletwo`.
The second staged update (1232) still asked: unattended updates also need the normal permission
`UPDATE_PACKAGES_WITHOUT_USER_ACTION` in the manifest (Android 12+), which the installed build lacked. Added; the
first update to a build carrying it is still confirmed once.
1233 went in after one tap; the installed app now holds the permission.

**Update prompt (2026-12-21).** At the user's request the updater no longer installs on its own. When a newer release
exists it shows a dialog on the top screen, "Update available: build N", listing what the update contains and offering
**Install**, **Later** and **Skip this update**. Install downloads, checks and installs as above (still only before play
starts, else staged for the next start); Later asks again at the next start; Skip stores the build in the `updater`
SharedPreferences and asks again only for a newer one. The list is the release's `What's new:` section, which
`release-apk.sh notes.txt` writes from a player-facing file (one `- ` line per change); without one, the commit subjects
minus `docs`, `test` and `README` ones (`ChronicleTwoUpdater.whatsNew`). The dialog is shown unfocusable first and
copies the activity's system UI flags, so it doesn't bring back the status or navigation bar. Builds up to 1283 still
install by themselves, so the first release with the prompt reaches them that way; the prompt applies after it.
1234 then went in with no prompt at all (staged, normal launch). After an update Android drops to the home screen. A
`MY_PACKAGE_REPLACED` receiver that reopened the game was tried (1235/1236) and removed: Android 13 blocks it as a
background activity start (`allowBackgroundActivityStart: false`). The toast now says the game closes and to open it
again. Reopening would need the player to grant "display over other apps", or a notification to tap.

First real release: the repo was private (an earlier "public" reading came from `gh` resolving to the upstream remote;
`release-apk.sh` now passes `-R` for origin on every call) and was made public. The launcher PNGs turned out to be
Dark Cloud box art copied from the DC1 repo; they were replaced by an original vector icon
(`res/drawable/ic_launcher_foreground.xml`) and the release carrying them (1239) deleted; the old PNGs remain in history.
Release 1240 was downloaded by 1237 on the Thor from GitHub in about 5 s.
Then 1240 and 1241 arrived the same way (download, staged, installed at the next start; `releases/latest` can lag about a minute behind a new release).

## Disc import on the Thor (2026-12-19)

All a player needs is the Thor and their own `Dark Chronicle (PAL).iso` on it: the PC `dc2data` step is gone.

- **Entry.** `ChronicleTwoSetupActivity` is now the launcher activity. It loads `libmain` and asks
  `FirstRunDataMissing(<files>/data)` (`platform/android_setup.cpp`); with current data it starts
  `ChronicleTwoActivity` at once (intent extras forwarded, no animation), otherwise it shows the import screen.
  `ChronicleTwoActivity` stays exported for the adb test launches.
- **Picking.** `ACTION_OPEN_DOCUMENT`; a persisted read grant is kept (Thor prefs `thor-setup`, never in saves) so a
  later data-version bump re-converts without asking. Scoped storage gives no path to the document, so the image is
  copied to `files/disc-import.iso` first (natively, `nativeCopyImage`: `fdatasync` + `POSIX_FADV_DONTNEED` every
  64 MB) and deleted afterwards. Needs the image size + ~6 GB free; checked up front.
- **Conversion.** `kazarov::extract_tracked_with_script_policy(image, <files>/data, jobs, LuauOnly)` on a thread,
  polled for `extract_status()` (stage + fraction) every 500 ms, as iOS does (`ios/bridge.cpp`). The extractor needs
  the gameplay seed (`gameplay/*.json` built from `port/gameplay`, no disc data) at `<files>/data.zip` before it starts;
  `port/CMakeLists.txt` packs `${CMAKE_BINARY_DIR}/assets/data.zip` as `assets/chronicletwo/seed/data.zip`, and the
  finished archive replaces it. `TMPDIR` points at the app cache (the extractor's spill file).
- **`patches/kazarov-android-extract.patch`.** Android takes iOS's source path: the image is read a resource at a time
  (mmap slices) instead of whole into memory, and the model pass spills waiting bytes to a file. The game's own
  `data.zip` reads keep their memory map (only `archive.rs` source loading and `spill.rs` change).
- **Memory, measured on the Thor (11.5 GB).** First tries were ended by `lowmemorykiller` ("critical pressure and
  device is low on memory"): (1) the Java copy left 4.7 GB in the page cache; (2) the extraction with two workers grew
  to ~4 GB RSS within 15 s (Planning ~2.5 GB) while reading the image kept `MemFree` near 100 MB with ~5 GB of clean
  cache. lmkd judges by free memory under PSI pressure, so it killed down to adj 102 (the import screen). Fixes: the
  native copy above; a janitor thread that `posix_fadvise(DONTNEED)`s the image and the output archive every 500 ms
  during extraction; one worker (`--ei chronicle.import_jobs N` to try others). With one worker: Planning peaks ~2.7
  GB, conversion holds ~1 GB, `MemFree` stays above 4.5 GB.
- **Memory again (report AVBK3, 2026-12-23):** build 1345 ended by Android for memory, in front, with no game log: most likely this import, on a Thor
  with less memory free (not proven; the import itself was never ended in our runs). The janitor above never worked as meant: `posix_fadvise` cannot drop
  pages that are mapped, and the image is mapped whole; and the archive has a temporary name (`.dc2data-stage-*`) until it is done. The copy left the
  picked image cached too: that file is behind Android's storage service, which `posix_fadvise`, `O_DIRECT` and `MADV_PAGEOUT` from the app do not reach.
  Now (`android_setup.cpp`): `MADV_PAGEOUT` on every big mapping each 100 ms, `fdatasync` + `fadvise` on every big open file, and a copy that rests
  while free memory is under 600 MB (about a minute instead of ten seconds). Taking memory and giving it back before the conversion was tried and
  dropped: it made some runs worse. Measured with memory locked away by a helper; "kills" are other apps ended by `lowmemorykiller`, and the last column is
  the nearest to the foreground (100 is the home screen, 900 and over idle in the background). Same `output_sha256` every time.

  | Memory left to Android | Run | Kills | Nearest |
  |---|---|---|---|
  | as an 8 GB Thor | before, whole import (472 s) | 673 | 100 |
  | as an 8 GB Thor | now, whole import in the background, screen off (517 s) | 1 | 975 |
  | as an 8 GB Thor | now, to the end of planning, 3 runs | 6, 6, 1 | 955 |
  | about 6.5 GB | before, whole import | 190 | 50 |
  | about 6.5 GB | now, to the end of planning, 3 runs | 4, 5, 4 | 955 |

- **A foreground service does the work** (`ChronicleTwoSetupService`, 2026-12-23), with a notification and a wake lock: it goes on when the player opens
  another app or turns the screen off (tested, with USB in), and says when it is done. The setup screen only shows its state, and can be closed and opened.
- **What setup leaves:** `logs/darkchronicle-setup.log` (step, memory; the crash report sends it as the log, so it has the log's line format, which the
  collector insists on). A setup that was ended leaves the copied image and its stage, up to 8 GB: `clearLeftovers()` deletes them at the next start.
- **To test it beside the player's game:** `CHRONICLE_APP_SUFFIX=.test ./build-android.sh profile` builds a copy with its own files.
- **After the conversion the game starts in a new process** (`ChronicleTwoRestart`, 2026-12-22). Before, it went on in the converting one, whose
  allocators keep much of what they took: report M4EZW was ended by Android at 4.5 GB, playing at the Channel Entrance minutes into a new game.
  The game alone takes 1.7 to 2.1 GB and does not grow by standing, by the lower screen's pages or by changing areas (measured). The restart
  was tested with `--ez chronicle.restart true` and, 2026-12-23, after a real conversion. The restart is not taken for a crash.
- **vm.max_map_count.** Past memory, the model pass ("Converting models and animation…") aborted with `Scudo ERROR:
  internal map failure (NO MEMORY)` at ~1 GB RSS: `/proc/self/maps` held 65531 entries, 31k one-page
  `[anon:scudo:secondary]` blocks each with an 8 KB guard. Scudo sends a size class's overflow to its secondary
  allocator, a mapping per block, and Linux allows 65530. The patch makes mimalloc the Rust global allocator on
  Android (Cargo.toml target dependency, `Cargo.lock` entry, `#[global_allocator]` in `lib.rs`) and maps the image
  once, whole (`SourceData::Whole`), instead of a mapping per resource. The setup logs the mapping count every 10 s.
- **Verified on the Thor:** the PAL image converted in 480 s (indexing 5 s, assets 141 s, models 268 s, archive and
  verification 61 s), mappings ~2500 throughout, RSS 1-5 GB (the image mapping counts), no low-memory kills. The
  result matches the PC extraction's `data.json` but for archive size (+1741 bytes) and hash; the game booted on it and
  Palm Brinks (`--jump town:10`) rendered normally.
- **Test aid.** `adb push <iso> files/test.iso` then `am start -n .../.ChronicleTwoSetupActivity --es
  chronicle.import_iso test.iso` converts it in place without the picker.

## Face-button colours (2026-12-19)
Thors ship with different face-button caps, so on first start (before the disc import, or before the game if the data
is already there) `ChronicleTwoSetupActivity.chooseFaceButtons` asks which the player has: **White** (white buttons,
black letters), **Black** (black buttons, white letters) or **Colour** (white letters; A red, B yellow, Y green, X blue).
Each option previews the four buttons in the Thor's diamond (X top, Y left, A right, B bottom); D-pad + A or a tap
chooses. The choice is `face-buttons.txt` beside `config.json` (`white`, `black` or `rainbow`), not the save or the config.

- The atlases `port/assets/glyphs/thor_{white,black,rainbow}.png` are `xbox.png` (repo art, not retail) with the four
  face glyphs recoloured by `scripts/gen_thor_glyphs.py` (Pillow): rim, disc and letter are separated per pixel, keeping
  the anti-aliasing. Re-run it if `xbox.png` changes.
- The Thor draws the `xbox` style (`ApplyHandheldLayout` in `config.cpp`: its caps read A/B/X/Y like an Xbox pad), so
  `ChronicleTwoActivity.applyFaceButtons` copies the chosen atlas over `glyphs/xbox.png` at every start, after the asset
  unpack that would restore the original.
- Verified on the Thor: the screen shows on first start, D-pad focus and A confirm work, and `glyphs/xbox.png` is the
  chosen atlas afterwards. Not yet seen on an in-game prompt screen.
- **Options > Controls > Button colours** (Android only, `port/src/platform/face_buttons.cpp`) cycles the three:
  it writes the file, copies the atlas over `glyphs/xbox.png`, calls `ButtonGlyphsReset()` and bumps a tag that
  `ButtonGlyphsStyle()` appends, so `MgTextureRefreshButtonGlyphs` repaints the game's textures on the next frame.
  Verified on the Thor: the first-start screen writes `face-buttons.txt` and the atlas. The Options row is not yet
  seen on hardware (adb key events do not reach the game's input). PC build: the touched files pass a syntax check;
  `./build.sh` needs podman or docker, which this machine lacks.

## Tab icons and the save-folder picker (2026-12-19)
- **Tab icons.** The panel's tabs show gold icons drawn from triangles (`Pen` and `Icon*` in `thor_panel.cpp`, no art
  files): backpack (Items), folded map with a pin (Map), sword and gun (Weapons), party hat (Party), cog (Ridepod, still
  greyed), lightbulb (Inventions). The open tab reads HIDE, since tapping it closes the page. The triangles take
  full-range vertex colours, where `Rect`'s quads take them halved. Verified on the Thor's lower screen.
- **Save sync folder picker.** One press on Options > Save sync folder opened the picker 6 and then 11 times (logcat:
  repeated `OPEN_DOCUMENT_TREE` starts about 70 ms apart): the row's Left/Right repeats while the picker has focus.
  Choosing a folder closed the top picker and showed the next one. `ChronicleTwoSaveSync.pick` now opens one until it
  returns, and `clear` is ignored for 1.5 s after it. Not yet re-tried with a cloud folder on the Thor.

## Settings tab (2026-12-19)
A seventh tab (cog icon; Ridepod now has a robot) holds the Thor's settings, one row each, changed by the arrows or a
tap on the value (`DrawSettingsPage` / `SettingsTouch` in `thor_panel.cpp`, values in `platform/thor_settings.cpp`):

| Row | Values | Stored in |
|---|---|---|
| Button colours | White, Black, Colour | `face-buttons.txt` |
| Top screen info | Off, FPS, Details (FPS, battery %, `+` charging, the time) | `video.show_fps` + `thor-settings.txt` `overlay=` |
| Power | High (uncapped, interpolated, 3D at display lines), Standard (60 FPS; the default since 2026-12-23), Saver (30 FPS, interpolation off, 480 lines); Custom only if `config.json` was edited by hand | `video.max_fps`, `video.interpolation`, `video.render_scale` |
| Graphics driver | System, each package in `drivers/`; from the next start | `video.gpu_driver` |
| Autosave, Skip intro | On, Off | `game.autosave`, `game.skip_intro` |
| Auto updates | On, Off (On: ask at start when an update exists) | the updater's `no-auto-update` marker |
| Save sync | Choose folder / Sync now | `ChronicleTwoSaveSync` |

- Changes are queued and run by `thor::ProcessSettings()` from `PumpHost` (`main.cpp`, Android only), outside any
  recording: `ProcessTick` runs only in the dungeon loop, so in a town they never ran.
- Details is `PresentFpsText` + `thor_settings::OverlaySuffix()` (re-read once a second; SDL power info, local time).
- The panel font has no `<` `>`, so the arrows are drawn as triangles (`ArrowButton`).
- Verified on the Thor in Palm Brinks: Details showed `FPS 60.2  BAT 90+  00:14`; Power Normal wrote `max_fps` 60 and
  the counter read 60; both set back afterwards. Not tried yet: Saver's frame rate, Button colours from this tab, Save
  sync from this tab.

## Title backdrop for recording (2026-12-20)
- Test option `--title-backdrop` (`GameTitleBackdrop()` in `test_hooks`): the title screen draws only its level (map
  `s19`, the cave with the mural, its camera panning on its own path) with no logo, PUSH START or menu, and the idle
  count stays at zero so the attract movie never starts. Off by default; for trailer footage.
- On the Thor: `am start -n org.themoonpeople.chronicletwo/.ChronicleTwoActivity --es chronicle.args
  '"--jump title --title-backdrop"'`. The lower screen shows the extended picture (the water below the mural).
- Recorded 2 minutes of both screens with `screenrecord --display-id`; the camera's path returns to the mural after
  about 2 minutes. Verified on the Thor (build 1272).

## Town crash after a larger town (2026-12-21)

- **Report:** abort at 16:52 in build 1283 after almost three hours (`loop: edit`, map 16). The stack is `EditDraw` >
  `mgCMemory::stSetBuffer` > abort; the disassembly of the released library shows the abort is `InvalidBinding`.
- **Cause (upstream code, same at upstream/master):** `FitWorkBuffer` (`editloop.cpp`) keys one `ArenaBlock` to `WorkBuffer`, and
  the block keeps the largest extent any town asked for. In a town with fewer Georama part slots the buffer is bound smaller. When
  a frame uses more than half of it, the next one asks for twice the size; that still fits the block, so the same live block comes
  back and `stSetBuffer` refuses to rebind past the current extent.
- **Fix:** `FitWorkBuffer` detaches the buffer before binding it again. It holds nothing between frames.
- **Checked:** a small program linked to the APK's `libmain.so` ran the sequence on the Thor (400000, 60000, then 120000 quadwords):
  the same abort without the detach, and a working buffer with it. `MgMemory.DetachedRootGrowsWithinItsLiveBlock` covers it; the
  test suite has not been run here (no PC toolchain image). The crash itself has not been replayed in the game.

## Save sync and Google Drive dates (2026-12-21)

- **Seen:** from build 1283 the slots do reach a Google Drive folder, but nearly every autosave also left a copy in
  `save_sync_backups/`. Drive dates a file again after it was sent, so the sync took its own upload for a change made elsewhere. The
  newest progress was never lost, but Drive's date could be put on a newer save.
- **Fix:** `save_sync_state.json` also records each file's SHA-256. A new date with the same contents is not a change. Any local
  file about to be replaced is now kept in `save_sync_backups/`, and a pull is dropped if the game saves in the meantime.

## Crash reports to a collector (2026-12-21)

- **What:** after a crash, the next launch asks Send / Don't send / Always send, with a tick box for the saves
  (`ChronicleTwoCrashReport.java`). It asks in `ChronicleTwoSetupActivity`, before the native libraries load, so a crash at
  startup can be reported too. The answer is a short code; after an automatic send, the same message can turn that off.
- **What it knows:** the game's bundle in `saves/crashes/`, and Android's `ApplicationExitInfo`, which also covers kills for
  memory and crashes before the handlers are installed. A kill in the background is not a crash.
- **What it sends:** `report.txt`, `config.json`, the log (first 200 lines and the last 1.5 MB, without the renderer's timings),
  the autosave and the newest slot by `unique_counter`, the device model and the Android version. Folder paths are cut out.
- **Where:** `crashUrl` in `build.gradle`, or `CHRONICLE_CRASH_URL`. Empty by default, and then nothing is asked or sent. HTTPS only;
  plain HTTP is allowed to `127.0.0.1` for tests over `adb reverse`, and `release-apk.sh` refuses such a build.
- **The other end:** `server/crash-collector/`.
- **The game's own notice** of a crash (`last_crash.json`) is cleared once this prompt is answered, so players see one message.
- **Test launch:** `--ez chronicle.crash true` asks even with `chronicle.args`.

## Weapons tab: spheres the weapon has no points for (2026-12-21)

- A synthsphere that costs more synthesis points than the weapon has left has its cost (**PTS 3**) struck out on its card. It is checked
  against the weapon in the middle of the spindle, or the one the sphere is dragged over (`DrawSphereCard`, `thor_panel.cpp`). It
  only marks the card: dropping it still explains why it cannot be synthesized.

## 3D map: light beams left out (2026-12-21)

- Rainbow Butterfly Wood's shafts of light were solid white bars on the bottom screen's map. The game adds them to the picture
  behind (texture `d02m01a_16`, black with a white patch), but neither the model nor the scene file says so.
- `IsLightBeam` (`thor_mapbake.cpp`) drops a triangle whose picture is pure white across the face and whose vertex alpha
  (`COLOR_0`) reaches nothing at a corner. In d02f01 that is all 608 triangles of the beams and no other. The `baked map` log line
  counts them.

## Prompts that bounced (2026-12-21)

- Build 1296's update prompt, with seven notes, was about as tall as the screen and bounced: the dialog kept gaining and losing room
  for the hidden system bars. `ChronicleTwoPrompts.show` now takes the dialog out of inset layout, makes it 70% of the screen wide
  with 14 sp text, and caps it at 80% of the height (a longer message scrolls).
- **The next release's notes must be short** (four lines at most): build 1296 shows them with the old prompt.
- **Test launch:** `--ez chronicle.show_update true` shows the prompt for the newest release even when it is installed.

## Crash report prompt: openness (2026-12-21)

- Players could fear being tricked into an upload, so: saves are unticked by default (`include_saves`, a new preference: 1296's
  ticked default does not carry over), the message says what is not in it, and **See what's sent** lists the files and opens each one.
  They are the same bytes that `pack` zips, collected before the prompt shows.
- `keepCopy` keeps the last ten sent zips in `files/sent_reports/<code>.zip`. **Always send** is offered only after a report has gone.

## Java calls from a PS2 thread's stack (2026-12-22)

- **Reports:** 49PXU and 5WVXQ (players, build 1341) and XRREN (the user's Thor) have the same trace: `abort` from `art::JavaVMExt::JniAbort`, `CheckInstance`,
  under `android_os_Parcel_writeInterfaceToken` (`libandroid_runtime.so+0x163f5f`), with `sp` in a heap block (`0xb4...`).
- **Cause:** Kazarov runs PS2 threads as fibers whose stacks come from `malloc`. A debuggable app has CheckJNI on, and it takes an object passed from a
  stack that is not the OS thread's for an invalid one. So any SDL call that reaches a Java system service aborts there.
- **Triggers:** the first rumble of a pad that has it (the controller thread; in both players' logs the `rumble: pad` line is the last), and by inference the battery
  text of TOP SCREEN INFO, read once a second, when a loading screen presents (XRREN). The user's pad says `rumble no`.
- **Fix:** `KzRunOnMainStack` (`patches/kazarov-main-stack.patch`) runs such work below the suspended main thread's frames. Used by `ClockPump`, the controller
  thread's step, the battery read and the two polls in `present.cpp`. New host code that can run on a PS2 thread and reaches Java must use it too.
- **Checked on the Thor (2026-12-22):** a standalone program, 100,000 switches from a worker, always on the OS stack, nothing overwritten. Build 1341 aborted again as a
  dungeon floor loaded, battery text on (FDT3J, the user's). Build 1343 loaded floors with the battery text on, a controller coming and going, and three hits
  gave three `EV_FF` effects on a pad with rumble, no abort. The rumble abort itself was not reproduced on 1341 here; the players' logs show it.
- **Testing rumble:** the Thor (system of 2026-02-06) hides real pads and passes on copies without force feedback, a DualSense too; its own pad has none. Both players'
  had it, one named "Odin Controller (Wayfinder)". `adb shell uinput FILE` adds a pad with `FF_RUMBLE`; with id 2020:0111 the system leaves it alone. It must
  join second: the game takes two pads and reads the first.
- **Open:** when the first pad goes while a second is connected, the game stays on the empty first place, and any pad that joins next gets it. Reconnecting the pad helps.

## Standard power mode, Turnip carried, leaves that flickered (2026-12-23)

- **Each image drawn once at 60** (`present.cpp`, `ShowsTickImages`): the tick's own image used to be drawn and then drawn again for the display. At
  `max_fps` 60 it is now shown itself: a 30 Hz game frame (dungeons, towns) costs two renders instead of three, a 60 Hz tick one instead of two. The Switch build does it
  on its render thread, which Android runs without (`renderer.cpp` forces `Off`), so `BetweenTicks` does it. Not where the tick's image differs from the
  display's (letterbox bars, a pause picture). `DC2_TICK_IMAGES=0` puts the old way back.
- **When they show:** 0.85 and 1.85 fields into the game frame. Sooner, Qualcomm's `vkQueuePresentKHR` holds the game for 10-20 ms: the GPU, clocked down,
  is not done with the image before.
- **The lower screen waited for the GPU** (`vkWaitForFences` in `secondary_screen.cpp`, one job): now four jobs, and a frame is skipped if none is free.
- **Measured** (same scripted walk, 60 FPS cap, extended view, 1920x2030, battery current with USB in):

| | GPU work | GPU | Board | Current | FPS |
|---|---|---|---|---|---|
| 1345 High (the old default), wood | 644 MHz | 68 C | 56.6 C | 1627 mA | 87 |
| 1345 at 60, own driver, wood | 491 MHz | 65 C | 55.3 C | 1285 mA | 59.3 |
| Now at 60, own driver, wood | 299 MHz | 54 C | 47.8 C | 855 mA | 58.4 |
| Now at 60, Turnip 26.3.3, wood | 300 MHz | 53 C | 47.9 C | 862 mA | 60.1 |
| 1345 High, Palm Brinks | 611 MHz | 64 C | 53.8 C | 1427 mA | 103 |
| Now at 60, Turnip 26.3.3, Palm Brinks | 316 MHz | 52 C | 47.6 C | 749 mA | 59.7 |

  GPU work is busy share times clock. Runs of 75 s one after another, so temperatures are comparable only roughly.
- **Turnip is for steadiness, not heat:** images between that came too late, of about 1217: 84 on the own driver, 2 on Turnip (V39), wood.
- **Carried driver:** `port/android/build-turnip.sh` builds Mesa 26.3.3 unmodified into `<toolchain>/turnip/assets/driver/Turnip.zip` (2.6 MB); `build-android.sh` puts it in the APK, and
  `release-apk.sh` refuses without it. `ChronicleTwoDriver.java` unpacks it to `drivers/`, asks once before the first start (only on QCS8550/SM8550, and not a
  player who already picked a driver), and passes the answer in `driver-choice.txt`. `driver-start.txt` counts starts that did not reach five seconds; after two
  the device's driver is back, with a word to the player. Test: `am start ... ChronicleTwoSetupActivity --es chronicle.driver ask` (or `count`) with `chronicle.args`.
- **Default:** a player on the old default (High) is moved to Standard once (`power=asked` in `thor-settings.txt`); Saver stays. Custom goes to the
  nearest mode: over 60 or no cap is High, 30 or less is Saver, the rest Standard. V-Sync is put on at the same time.
- **Locked in the game's own options** (`LockThorRows`, `options/rows.cpp`): frame cap, interpolation and 3D resolution (the power mode sets them), window
  mode, resolution and V-Sync. They stay in view, greyed, and the help line says where to change them.
- **Leaves flickered on the own driver only:** a leaf is two sides on the same corners. Qualcomm's driver loses the culling set before a pipeline change, so both were
  drawn and fought. The cull mode and front face are set again after each `vkCmdBindPipeline` (`draw.cpp`). `invariant gl_Position` and 24-bit depth did
  not help. Checked with `--frames 3000 --screenshot` on the same scripted walk: the own driver's image now matches Turnip's.

## Stick lights (2026-12-23, branch thor-lights)

- **How they are set:** `/sys/class/sn3112l/led/brightness` (left) and `sn3112r` (right), which any app may write: `1-R:G:B`, each 0 to 255 already multiplied by the
  brightness. Found in AYN's OdinSettings.apk. One write for the whole text (the shell's `echo`, not its `printf`), line ending or not. Reading them gives an I/O error.
  The app is let in because this system's SELinux only logs (`permissive=1`); one that enforces would refuse, and the setting then says NOT HERE. The player's own are in `Settings.System`: `joystick_led_light_picker_color`
  (`#aarrggbb,#aarrggbb`), `joystick_light_enabled` (`1,1`), `led_light_brightness_percent` (0 to 1; the user's is 0.03, so 7 of 255).
- **Not used:** `PServerBinder`, AYN's service that runs commands as root.
- **What they show** (`platform/thor_lights.cpp`, `thor::ReadVitals`): Full: who is played (Max blue, Monica rose, ridepod green, monster violet), in towns and
  dungeons. In a dungeon, Full and Warnings: health 40% amber, 20% a slow red pulse, on both; a weapon at 25% an amber pulse, 10% a red one, on its hand's ring.
  A pulse takes 1.8 s: nothing flashes. Settings > Stick Lights: Off, Warnings, Full (`lights=` in `thor-settings.txt`; Full as it comes).
- **The player's colours come back** at `onPause` and at exit; after a crash the marker `lights-in-use` has them put back at the next start
  (`ChronicleTwoLights.java`). Rings switched off are never touched; unreadable settings leave the lights alone.
- **On the Thor (2026-12-23):** the app reads those settings and writes the rings; a dungeon with Max gave blue on both, and leaving gave the player's colours back
  (by the log and the marker, not by eye). **To check by eye:** the colours and fades at low brightness, the warnings, and whether AYN's software writes over them.

## Player reports of 2026-12-23: throwing, taken photos, orb icons (built, not run on the Thor yet)
- **Throwables in the three active slots did nothing** (and food that can be thrown, such as the Poisonous Apple, went to the character instead).
  `GetUsedItemAfterEffect` is true for every item with a record, so it never told them apart. A tap on a slot whose item has `ITEM_ACTION_THROW`
  now chooses that slot (`DngStatus.active_item`) and sets `PAD_BTN_ACTION_SQUARE` for the tick: `ProcessTick` runs before `DngStep`, whose action script
  then throws as for the real button (`UsedItemAction`, `ThrowItemObject`). Max and Monica only, not the Ridepod or the monster.
- The bag menu's USE is offered only for what can be drunk, eaten or applied.
- **Missable photos** already taken are no longer listed (see above).
- **Spectrumized spheres** showed as a bag in the SYNTHESIZE? and THROW AWAY? dialogs: `g_d_spectrum_of` carries the source item to the icon.

## The US disc (Dark Cloud 2, SCUS-97213)

The port plays from the US disc as well as the PAL one. Both US versions (v1.00 and v2.00) have the same program and
differ in one script the port does not read. How the US disc differs, measured over all files:

- **Index:** no `DATA.HD4`. `DATA.HD3` lists the same files in 16-byte records (name, size, sector, sector count), so the
  converter reads that and drops the count.
- **Names:** one language, so 15 pictures lack the `_1` the game asks for (Game Over, the dungeon title cards, the Spheda
  bar and others). The converter also stores them under the PAL names (`pal_names` in `archive.rs`). `e448.img` is two
  files on the PAL disc and gets both names.
- **Old tables:** `menu/cfg`, `cfg2`, `cfg3` and `cfg4` are left out. The game reads `cfg7`, which is the same on both.
- **Movies:** 30 fps rather than 25, and as long as the PAL ones, so subtitles (timed in seconds) fit. `vtuto18` and
  `vtuto30` stop 10 and 8 bytes short of their stated sound length; the converter ends them with silence.
- **Text:** the same message numbers with American spelling. `message_text.cpp` knows the US files by their header words
  and says "Dark Cloud 2" where a message names the game.
- **Scripts:** the port's scripts come from the PAL disc and play both. Apart from PAL's timing code, the US scripts
  sampled differ in spelling and in later PAL changes.
- **Language:** the US disc has no language list (`title/lang_select`), so the game starts in English without asking.

All of it is in `patches/kazarov-us-disc.patch` and the files above. Saves are the same format under the same names, so a
save moves between the two versions.

**Checked on the PC** (headless, both discs with the same inputs): 201 map numbers, 14 dungeon floors, the five Georama
areas, the title, menus and opening, and all 187 cutscenes in the event list ended the same way on both, including the
few numbers that stop or crash on PAL too. These ran for 260 to 1200 frames, not to their ends. A save made on one
version loads on the other, both ways. **Not yet checked on the Thor:** the conversion there, the lower screen and
online play with US data.

**PC build without the container:** the system clang builds it from a clean environment:
`env -i HOME=$HOME PATH=/usr/bin:$HOME/.cargo/bin KZ_FFMPEG_DIR=$PWD/.kazarov/ffmpeg/linux-x64 cmake -S . -B <dir> -G Ninja
-DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ -DPLATFORM=PC -DCT_LTO=off
-DCT_BUILD_TESTS=OFF`, then `ninja`. It had been broken by the frame pacing (`present.cpp`) and the stick lights
(`thor_lights.cpp`) and builds again.

## Turning parts on the lower map

An anime point (`CObjAnime`) names a part, a piece and mostly a **frame** inside the piece, and the game turns that frame
alone about its own origin. The map used to turn the whole piece, and without end: in the locomotive (`s08`) the gauge
needles took the engine cab round with them. `thor_mapbake.cpp` now bakes such a frame as a model of its own, and follows
the point's mode: loop, repeat, back and forth, or stop at the end. Clock hands, frames that look at the player and ones that
tremble stay still, as before.

Compared before and after on the PC (`--jump town:N`): 72 maps with turning parts, 64 of which gave a model, all with the
same number of triangles as before. In `s08` 144 of 5231 turn, where 3365 did. Maps whose main piece used to turn (`s09`,
`s37`, `d04b01`, `g03` and others) open zoomed out further, as their size is now measured with that piece in it.

## Cloud saves on the save screen (2026-12-23)

Replaces the rule of "Save sync" above that every save is sent. The folder and the way files are compared are unchanged.

- **Row:** "Cloud save" stands above the files on every save and load screen (`menu_save.cpp`; a `SaveSlot` with `cloud_action`,
  put in by `SaveSlotRefresh` where the platform has cloud saves). Without a folder it explains and opens the picker, then lists
  what the folder holds. With one it makes a new cloud save, or on the load screen looks for newer ones.
- **Which saves sync:** the folder's `saves/` is `cloud/saves/` under the save root; the device's own `saves/` is never sent. File
  names and contents are the PC port's, so a PC can use the folder as its save root as before. Both kinds count their files
  from 1, so a cloud save is marked "Cloud" and named so in the questions.
- **Autosave:** goes with the save being played: to the cloud after loading or saving a cloud save, to the device after a new game.
- **Still shared by all games:** `mc0/`, `mc1/`, `imported/` and `quick_loadout.txt` sync as before once a folder is chosen.
- **Coming from an older build:** saves that were already synced (listed in `save_sync_state.json`) move to `cloud/saves/` once, at
  the first start, so they stay in step.
- **Another folder, or none:** the cloud saves are first brought up to date in the old folder. What could not be sent becomes a save
  of the device, and after switching sync off all of them do. Copies go to `save_sync_backups/`.
- **Same number, two games:** a save made here and another in the folder under one number, neither seen by a sync before: the one
  here moves to the next free number. An overwrite is refused if a sync has replaced that save since it was listed.
- **Checked on the PC:** 8 new tests in `save_slots_test.cpp`; the screens headless, with a stand-in for the picker; and
  `ChronicleTwoSaveSync.java` on a desktop JVM with stand-ins for Android's classes and real folders (choosing, both directions,
  two games on one number, offline, another folder, off, coming from an older build). Then on the Thor, in
  the test app with the US disc and a folder on the device: choosing the folder, a new cloud save, an overwrite, a save added from
  outside, a load, and a save of the device that stayed out of the folder. **Not yet run with Google Drive, nor the move from an
  older build on real saves.**
- **US disc on the Thor:** converted there through the setup screen in 7 min 54 s, 85960 entries as on the PC; title, dungeon and town start.

## Glows on the lower map (2026-12-23)

A lamp's light on the floor showed as a black square: the game adds that sheet to what is behind it (`app` after `--` in the frame's
name, read by `mgSetFrameAttr`), and the lower map draws only solid faces. The baker now leaves such a sheet out when at least a
third of its faces show black in their picture; water, waves and waterfalls are marked `app` too but have no black, so they stay.
Sheets that darken what is behind (`ann`) are left out. The mark passes to the frames below. Compared on the PC, old and new, on 128 maps:
39 look different, and the 15 that changed most were looked at: the black squares are gone and floors and furniture stay.

## Saves from a PlayStation 2 or an emulator (2026-12-24)

Asked for in issue #1. A row "PlayStation 2 save" at the end of the load screen opens Android's file window and adds the saves in the
chosen file to the list; formats and layout are in `docs/PC.md`, "PlayStation 2 saves". Nothing in it is particular to Android:
the window is SDL's (`file_pick.cpp`), called on the main stack because the game's threads are fibers that Java cannot run on.

- **Checked on the PC:** 8 new tests. A copy of a real save of the port, turned into a PS2 one and packed by another program as
  `.ps2`, `.psu` and `.max`, comes back the same in every value, towns included.
- **On the Thor (test app, US disc):** a PAL save out of a `.ps2` card, imported, loaded and played to the dungeon map; the same
  save again ("already in your list"); a file without a save; and leaving the window, which changes nothing.
- **With the real games:** six saves of the port, made into PS2 ones, loaded in AetherSX2 on the Thor in both the PAL and the US disc
  (v1.00). The user walked on and saved there. Both new saves come in with only the place, clocks, health and floor counts changed.
- Bringing in old images used to lose a town's culture points until the town was next analysed. Fixed here for the port's own legacy saves too.

## Other lower screens, and seeing one on the PC (2026-12-24)

The lower screen was laid out for the Thor's 1240x1080 and stretched or framed on any other. It now takes the shape of the display:
`SetPanelShape` gets its size, and how much of the top screen's width it spans from the pixels per inch both displays state (Java,
`share`). Without a believable answer the two screens' pixels are taken to be the same size.

- **Pages:** drawn in the same 1080 units of height. A wider screen gets a wider panel: everything stays where it is on the Thor, in the
  middle, with the background, the bar and the dimming carried on to both sides. A narrower one keeps the Thor's shape.
- **The picture carried on below:** rows and width follow the screen's shape, never more rows than the top screen has.
- **On the Thor nothing changes:** its shape is recognised and keeps the numbers measured on it (since 2026-12-26 with the hinge, see the last section).
- **Not run on any other handheld.** Seen on the PC only, at 1280x960 (Retroid Pocket Duo) and 1024x768 (AYANEO Pocket DS), with
  pages opened by taps. Speed, drivers, and which display is which on those devices are unknown.
- **PC preview** (`second_screen_preview.cpp`, not in the Android build): `DC2_SECOND_SCREEN=1280x960:0.75` turns the lower screen on,
  `DC2_SECOND_TOUCH="690:480,893"` taps it at a frame, `DC2_SECOND_SHOT=out.png` saves the last frame's, `DC2_SECOND_RECORD=file:700`
  writes both pictures of every frame from the 700th, raw.
  `DC2_SECOND_BETWEEN=2` records two pictures a tick, 60 a second, as frame interpolation shows them; `DC2_SECOND_REALTIME=30` holds the game
  to the clock, which online play needs. Slower than real time needs the hub slowed too by the same factor.
- **Found with it:** button labels sat right of and below their middle, and the Items page cut off the floor number, because text was
  measured with an older font's width. `TextWidth` is right for the font in use.
## Crash on closing a Help movie (2026-12-25, player report DHRMQ, build 1405)
- `MenuManualDraw`, SIGSEGV at 0xd50, after "scene character 0 dropped: its resources retired without a release". Opening a Help movie resets the
  player character's storage for the captions; the character was not released first, so the scene dropped it and closing the movie used a null one.
- Fix in `CManualMenu::KeyStep` (upstream's file): `PrepareUnitReload` before the reset, as the character menu does. Upstream has the same code.
- PC, before: crashed on every close (2 of 2). After: dungeon and town close normally, a second movie plays, walking and attacking work.

## Crash when Monica turns into a monster (2026-12-28, player reports GUZKJ, AMPWP and FDSAT, builds 1405 and 1407)
- `thor::ReadSnapshot`, SIGSEGV at 0x6e, in a dungeon with the lower screen on. The monster form carries no weapons, so `CBattleCharaInfo::SetChrNo`
  leaves `equip` null; `GetEquipTablePtr(1)` then gave the address 0x6c instead of null, which the null checks in `thor_bridge.cpp` let through.
- Fix in `GetEquipTablePtr` (upstream's file): null when there is no table. The weapons page also called the monster's page Max's; now Monica's.
- PC with the lower screen preview, before: crashed on the first change, at the same address. After: ten changes to and fro, and every page
  opened and tapped as the monster and in the ridepod.
## "Dual Screen" on the title screen (2026-12-25)

- The title screen says "Dual Screen" under the game's own logo: orange on Dark Chronicle, yellow on Dark Cloud 2. It fades in and
  out with the logo (`title_logo::Draw`, called from `TitleModeDraw`), and is drawn on a handheld, or on a PC with `DC2_SECOND_SCREEN`.
- The disc is told by its language list (`textures/title/lang_select.json`), which only the PAL one has.
- The two pictures (`port/assets/title/`) are our own, made by `scripts/title/dual_screen_logo.py` from the free font Risque (OFL),
  and are compiled into the program. Nothing of the game's logo is stored in the repository.
- Checked on the PC with both discs: title, PUSH START, the menu after it, and a PC without a lower screen. Not yet run on the Thor.

## The picture runs on behind the hinge (2026-12-26)

- Until now the lower screen began with the row right under the top picture, as if the two screens touched. Between them are 20.5 mm of hinge, so
  every line that crossed was broken. Measured with the Colossus port from photos of a test picture (`~/DEV/Thor-Template/starter/thor/HINGE.md`): the
  lower screen spans 75.2 of the top's 132.8 mm. In the top screen's pixels: **296 rows hidden, then 947 shown, 1087 wide** (were 0, 950, 1091).
- `kThorHinge`, `kThorRows`, `kThorShare` in `thor_panel.cpp`; `SetCanvasExtension` has a fourth number, the hidden rows. The raster is 1920x2323 (was
  1920x2030), 14 % more. Other handhelds: their hinge is not known, so none is left out, as before.
- **What neither screen shows is not shaded** (`CoverUnseenExtension`, `draw.cpp`): behind the hinge and to both sides of the lower screen, 57 % of the
  added rows, get the nearest depth right after the depth clear, less a margin of a fortieth of the width. What tests depth is then skipped there.
  `KZ_CANVAS_COVER=0` turns it off. By area less is shaded than before the change; what that is worth on the Thor is **not measured yet**.
- Checked on the PC with the preview, three scenes before and after and ten more places (towns 0, 1, 2, 14, 20, dungeons 2 to 6): the top picture is as it was, the
  lower one is rows 1376 to 2323, and with and without the covering both are the same to the last bit.
- **To see on the Thor:** a post or path that crosses the hinge, the frame rate in Palm Brinks, glow and blur at the lower screen's edges, a cutscene.
- The title: the edge of the water, which the lower screen used to begin with, now lies behind the hinge; below it is only the ground.

## Update prompt: the notes of every missed release (2026-12-28)
- `ChronicleTwoUpdater.notesSince`: when an update exists, the release list is read too, and the "What's new:" sections of all releases after the installed
  build are shown newest first, under their build numbers, whole releases up to 24 lines. Without the list it shows the newest one's, as before.
- Try it: `--ez chronicle.show_update true --el chronicle.show_update_from 1369`.

## Photos: the top screen only (2026-12-28, seen by the user on build 1434)
- The camera grabs `mgPortVisibleExtent`, which since the extended picture (2026-12-16) also held the lower screen's rows: photos came out tall. With the
  hinge the parts nobody sees are not drawn, and photos showed them as a flat frame. `SceneView` (photo.cpp) now ends at the retail screen.
- PC with the preview: before, the frame; after, a wide picture like the viewfinder's, in the photo and its thumbnail.

## World map: marks on their places (2026-12-28, seen by the user on build 1434)
- The renderer stretches a picture that covers the retail frame over all the target shows (`StretchFrameCovers`): the map went over both screens, the
  marks, names and cursor stayed at their 4:3 places. At 16:9 alone they were off sideways too, also upstream.
- `WorldMapPlacement` (menu_mouse_map) gives the map the top screen; picture, moving parts, marks, name, place list, cursor and mouse use it. The lower
  screen is black behind the panel. Checked on the PC at 16:9 with and without the lower screen, 4:3 and 1:1, and the four map versions.

## The map of a town being built (2026-12-28, the user's idea)
- The map was baked from the scene file's placements; in the five towns that are built the ground, houses, trees and river are not placed there but by
  the game (`CEditMap::edit_parts`), so the map had a hole. Such a town is now baked with every part of its scene (`g01*`) and the pieces all these
  towns share (`g00*`, `map/cmn/g00`), and `ApplyBuiltTown` (thor_bridge.cpp) places them as the game has them now. It only reads.
- Placed pieces: `edit_parts` with state PLACED, by `info->parts_name`, with position, turn, scale and painted colours (`color`, over the defaults in
  the scene's piece `materials`). The piece in hand: `PortEditHeldParts` (editmode.cpp), blue where it fits, red where not.
- River: `CEditGrid` cells, four quarters each, pressed flat just over the ground; the deep faces are drawn as water. Night-only pieces are left out.
- Only what changed is made again, so carrying a piece remakes that piece. While building, "roof cut" does nothing.
- PC: `perf-georama-place.input` (Sindain), `perf-georama-river.input` (Moon Flower Palace), and all five towns on foot.

## Playtest: the whole game played by a script on the PC (2026-12-28, branch `playtest`)
- `port/src/playtest.*`: with `DC2_PLAYTEST=<unix socket>` a program outside steps the game frame by frame, presses the pad, touches the lower screen, reads
  the state and takes pictures of both screens. Linux only, off without the variable. The programs that play are kept outside the repo
  (`~/.local/share/chronicle-work/playtest-20261228/`: `dng.py` floors, `towns.py`, `events.py`, `boss2.py`, `chain.py` the story in order, `fuzz*.py` wild input).
- Played from a chapter 2 save, no damage, long scenes jumped to by event number: every story event to both endings, every dungeon floor, every town and
  house, every boss, a new game's start, and wild input in dungeons, towns, menus and online against a local hub.
- **Crash found and fixed** (`menuchr.cpp`, upstream's too): pause menu, Character, with a companion in the party: a character confirmed while the page
  still slides in (about the first 0.4 s). `LoadBGNPCModel` ran when the page had opened, reset the arena and the read queue, and the change's files were gone:
  "character replacement has no live root model". Now it is skipped while a change is under way. Before 10 of 10 crashed, after 0 of 24.
- **Crash found and fixed, ours** (`thor_bridge.cpp`, `CanAct`): the lower screen let a change of character, item or weapon through while fishing or at Spheda.
  Taking the Ridepod from the Party page with the line out crashed in `RodStep`. In every release up to 1435.
- **Memory fault found and fixed, upstream's too** (`menusys.cpp`, `EffectDrawCheck`): a synthesis on an *equipped* weapon tints the item board's part by the
  weapon's slot number, which lies past the board: four bytes a frame were written over other cards' names ("whp0" of the monster's card), and showing that
  card crashed (`GetPartInfo`, null name).
- AddressSanitizer build (`-DPLATFORM=PC -DCT_SANITIZERS=address`, run with `ASAN_OPTIONS=halt_on_error=0:detect_leaks=0`; `poison_history_size=20000` names who
  released the memory): what it reported is harmless so far: files loaded into an arena's free space (`CManualMenu::KeyStep`, `LoadSeEnv`, the inventor's sound,
  the town's read buffer) and resets of leftover arena descriptors (`MenuActionCharaBuffer` in scene mode, `MenuMainStack_Next`), which only move a counter.
- A jump into a dungeon floor from the title's Extras (Spheda practice) crashes in `RunScript`: only the test's jump can do that.
- **Crash found and fixed, upstream's too** (`fishing.cpp`, `sgRestartFishing`): fishing in a dungeon, the pause menu opened, Items looked at and closed: the
  reload of a 253-byte sound file asked for 0x4000 quadwords, more than was free, and the arena aborts on that.
- Behind it (`menusys.cpp` `MenuItemInitCore`, `menuchr.cpp`): in a dungeon the Items page takes scene stack 5, where fishing keeps rod, line and bait. It now
  sets `MENU_ETC_FLAG_CHARA_RELOAD` while a subgame runs, so fishing loads afresh as after a change of rod. Before, the float flew off sideways.
- **Crash found and fixed, ours** (`thor_mapbake.cpp`): closing the game while a map is still being made on its thread used a destroyed table.
- **Open:** "UI scale" below 100% in the game's Options (Display) is upstream's own option and shrinks the pause menu to a box with the game and stray lines
  round it, with one screen too. The default is 100%. To decide: leave it, or do not offer it on the Thor.
- The project's own tests: 26 of about 2700 fail, the same 26 with and without the night's changes (most want the graphics validation layer or a debug build).
- Lower screen: names on the Items page were half under the gauges; town map names lay over one another; floors are numbered from 1; boss rooms show no time
  medal; Monica stays Monica as her monster; "for now" and "nothing to take a photo of" reworded; the Ridepod's ABS has no "/0".
- Looks like a fault and is none: the title keeps the cave of `s19` as its backdrop on purpose; beating Shingala is a game over (throw Electric Fish); an
  empty transform gauge forces a choice of character; the Rainbow Butterfly's life can stand at 0 until its trick is used; events 22020, 25010-25030, 26040
  and maps 29, 35, 40, 63 cannot be reached in play and crash when jumped to.

## Devices whose graphics cannot run the game (2026-12-28)

Reports on 1435 from a Samsung SM-A356B (Mali-G68), an Anbernic RG 476H (Mali-G57: no `dualSrcBlend`, no `shaderClipDistance`) and a Retroid Pocket
Flip 2 (Adreno 650, own driver at Vulkan 1.1) were all the renderer's refusal at the start, shown as a crash.
- `ChronicleTwoGraphics.java` asks first, before the disc is converted. `android_gpu_check.cpp` gathers the driver's abilities with a Vulkan of its own and
  leaves the verdict to the renderer's `MissingRequirements`, so the two cannot disagree.
- Adreno 6xx/7xx with too old a driver: Turnip is offered, marked as untested. Our Mesa 26.3.3 lists the 650 and gives the 6xx Vulkan 1.3 with both features
  (`tu_device.cc`). **Not tried on such a device.** Two starts that fail lead to a message with another try (`ChronicleTwoDriver`).
- Anything else gets a plain no.
- Test aid: `--es chronicle.graphics "Adreno (TM) 650|Vulkan 1.3 (it has 1.1)"`. The dialogs and the count were tried in the emulator with the three real classes in
  a small test app; the real app needs a start on the Thor.

## Scrambled faces in four scenes (2026-12-28)

Monica's face was noise in event 12552 (Rainbow Falls), seen on the Thor and the same on the PC.
- The disc conversion (`tools/kazarov/src/rust/textures.rs`, also `tim2.cpp`) undoes the PS2's shuffled 8-bit order only when both sides are multiples of
  16. Four sheets of faces are 876, 680 or 748 lines high and stay shuffled in the converted data: `e255_monica_0`, `e304_monica_0`, `e240_mints_0`,
  `e732_mints_0`. The PAL and the US data have the same four, among all their pictures.
- `scrambled_texture.cpp` puts them in order as they are loaded, so nobody converts again. It acts only on a height that is a multiple of 4 but not of 16,
  and only when the result is much smoother, so data from a corrected converter would be left alone. Datapack pictures are not touched.
- Called from both picture loaders: `datapacks.cpp` (catalog) and `model_assets.cpp` (character models, which these are).
- Looked at in the game: Monica in 12552 and 13040. Mint's two sheets come out right as pictures; her scenes were not looked at up close.
- The converter itself is unchanged; the fault is upstream's.
