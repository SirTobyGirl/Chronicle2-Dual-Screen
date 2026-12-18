# CLAUDE.md — ChronicleTwo Dual Screen (AYN Thor)

## Project Goal
Fork of `TheMoonPeople/ChronicleTwo` (Dark Chronicle / Dark Cloud 2 decompilation & native port) adding a native **AYN Thor dual-screen Android build**.
- **Top screen:** Unmodified gameplay (dungeon, town, cutscenes).
- **Bottom screen:** Always-on, touch-driven live menu (**Items, Dual Weapons, Max/Monica swap**) that **never pauses the game**.
- **Speed Strategy (Mirror DC1):** Directly mimic the proven architecture, UI layout, drag-and-drop feel, and Android/Vulkan plumbing from `SirTobyGirl/Chronicle-Dual-Screen` (`../Chronicle-Dual-Screen` if present locally). Do not reinvent UI widgets, touch handling, or swapchain code—adapt DC1's working implementation to DC2's data structures.

## DC1 → DC2 Blueprint Mapping
Reuse `Chronicle-Dual-Screen` patterns 1-to-1 and adapt only where DC2 differs:

| Subsystem | DC1 Reference (`Chronicle-Dual-Screen`) | DC2 Adaptation (`ChronicleTwo`) |
|---|---|---|
| **Android Shell & Build** | `port/android/build-android.sh`, `ChronicleActivity.java`, `ChronicleSecondScreen.java` | Port directly; harden fullscreen/insets (see Cocoon note) and user-accessible saves. |
| **Vulkan 2nd Swapchain** | `patches/kazarov-dual-screen.patch` (`secondary_screen.cpp`) | Rebase onto `ChronicleTwo`'s pinned `tools/kazarov` commit. |
| **Texture Decoding** | `PortDecodeGameTexture` (`port/src/texture.cpp`) | Mirror the same runtime decode pattern against DC2's PAL texture/icon archives. |
| **Item Board** | Bag grid + 3 Active Slots + Trash + Use/Organise + tap for name/help (`thor_panel.cpp`) | Same touch/drag-and-drop board mapped to DC2's bag and active item slots (healing, repair powder, bombs). |
| **Weapons Tab** | 1 weapon per ally, WHP/ABS, Equip, Repair, Level Up, Build Up, Attachments | Adapt to **2 weapons per character**: Max (Wrench + Gun), Monica (Sword + Armlet), showing WHP, ABS, SP, and Build Up. |
| **Character Plate & Swap** | Tap ally name under board; live plate with HP, WHP, stats | Tap **Max / Monica** to swap mid-dungeon (respecting floor seals); live plate with HP, active weapon WHP, and stats. |
| **Glyphs & Polish** | `glyph_draw.cpp` (Nintendo A/B/X/Y), AMOLED black backdrop, split title screen | Port directly; adapt title screen vertical shift/hooks to DC2's title loop. |

## Non-Negotiable Constraints
1. **PAL first, NTSC later.** Target `Dark Chronicle (PAL).iso` exclusively for now. Avoid hardcoding PAL-only offsets where region-agnostic decomp symbols exist so NTSC can be added later.
2. **No retail assets in git.** Decode all icons, plates, fonts, and menu artwork at runtime from the user's own `Dark Chronicle (PAL).iso`.
3. **Keep `tools/kazarov` clean.** Never commit directly inside `tools/kazarov`. All renderer, secondary swapchain, and glyph changes live in `patches/kazarov-dual-screen.patch` and are applied by `build-android.sh`.
4. **Never block the primary swapchain.** The secondary Vulkan swapchain (`secondary_screen.cpp`) must remain non-blocking so lower-screen stalls or display sleep never drop frames on the top screen.
5. **Preserve touch focus.** Tapping the lower screen must never steal controller focus from the top gameplay window.
6. **Portable, upstream-compatible saves.** Save files must be 100% binary-compatible with upstream `ChronicleTwo` (PC/PS2) and easily moveable between devices. Never store dual-screen UI preferences inside game save files.
7. **Launcher-agnostic immersive fullscreen.** The top screen must always render true edge-to-edge fullscreen with no stray status bar or gray inset strip—whether launched directly or via third-party frontends (e.g., Cocoon).
8. **Match upstream style & isolate changes.** Follow `.clang-format` and `.clang-tidy`. Keep dual-screen logic in dedicated files to minimize merge conflicts with upstream.
9. **Verify upstream before debugging.** `ChronicleTwo` is an active WIP decomp. If a crash reproduces on single-screen upstream, log it and do not chase it as a dual-screen bug.

## Architecture & File Map
- `port/android/...` — `ChronicleTwoActivity.java`, `ChronicleTwoSecondScreen.java`, `build-android.sh`, `build.gradle`
- `port/src/platform/second_screen.cpp` — Native bridge between Android secondary `Presentation` surface and Kazarov
- `patches/kazarov-dual-screen.patch` — Secondary Vulkan swapchain + Nintendo-layout glyph overrides
- `port/src/thor_panel.hpp` / `thor_panel.cpp` — Lower-screen UI state machine, hit-testing, drag-and-drop, and rendering (ported from DC1)
- `port/src/thor_bridge.hpp` / `thor_bridge.cpp` — **Safe game-state mutation layer** (decouples `thor_panel` from raw DC2 decomp structs)
- `docs/ANDROID_THOR.md` — Living dev log (architecture decisions, discovered DC2 symbols/structs, device test notes)

## Live Game-State Safety Rules (`thor_bridge`)
Mutating DC2 state while the main loop is running is the #1 source of crashes. Every touch action must pass through `thor_bridge`:
- **Never mutate mid-render.** Queue touch actions from the lower screen and execute them at a single deterministic hook point in the main game tick (before gameplay update, outside active draw passes).
- **Gate unsafe states.** Disable or defer swaps/uses during cutscenes, loading screens, save/load, fishing/Spheda/Georama modes, hitstun/knockdown, or active attack animations.
- **Call retail logic, don't duplicate it.** Invoke decompiled retail functions for equip, repair, item use, weapon level-up, Build Up, and Max/Monica swaps rather than manually poking fields.
- **Maintain DC2 invariants:**
  - Dual weapons: Max (Right = Wrench, Left = Gun), Monica (Right = Sword, Left = Armlet).
  - Respect dungeon floor seals (Max-only / Monica-only floors) before allowing a character swap.

## Save Game Portability
- **User-accessible location:** Store or sync saves in a user-accessible directory (e.g., Android Storage Access Framework / user-chosen folder like `Documents/ChronicleTwo/save/`, or explicit Export/Import) rather than trapping them in `/data/data/...`.
- **Syncthing & PC friendly:** Keep the exact same folder layout and filenames as the PC port (`port/run/save/`) so saves copy/sync directly between the AYN Thor and PC without conversion.
- **Separate config:** Store Thor-specific settings (panel layout, dimming, glyph style) in a separate config file, never inside game saves.

## Known Android / Launcher Edge Cases
- **Cocoon frontend gray bar (needs investigation):** Users launching `Chronicle-Dual-Screen` via the Cocoon frontend reported a gray bar remaining on the top screen. In `ChronicleTwoActivity.java`:
  - Use `WindowInsetsControllerCompat` (`BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE`) to hide status and navigation bars, and re-apply immersive mode in `onResume()` and `onWindowFocusChanged(true)`.
  - Set `layoutInDisplayCutoutMode = LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES` (or `ALWAYS`) and `WindowCompat.setDecorFitsSystemWindows(window, false)`.
  - Ensure the window background and SDL/Vulkan clear color are true black (`#000000`), not default Android theme gray.
  - Check whether creating/showing the secondary `Presentation` display triggers a focus or inset change on the primary display.

## Phased Roadmap (Strict Scope Control)
Complete and verify each phase on hardware before starting the next:
- **Phase 0 — Audit & Android Baseline:**
  1. Inspect `ChronicleTwo` for existing `port/android/` files, Gradle setup, and pinned `tools/kazarov` commit.
  2. Port missing/stale Android build shell from `Chronicle-Dual-Screen`.
  3. Confirm a single-screen Debug APK boots `Dark Chronicle (PAL).iso` on the AYN Thor with Vulkan 1.3 and Nintendo A/B/X/Y glyphs.
  4. Wire up user-accessible, PC-compatible save storage.
- **Phase 1 — Second Display Plumbing:** Port `kazarov-dual-screen.patch` + `Presentation` display; render AMOLED black + live debug HUD (HP, active char, current floor/area) on bottom screen with zero top-screen frame drop. Verify true fullscreen (no gray bar) both standalone and from Cocoon.
- **Phase 2 — Live Active Items & Bag (MVP):** Port DC1's drag/drop item board; tap-to-use (healing, repair powder, bombs), item name/help text; works in dungeons and towns.
- **Phase 3 — Dual-Weapon Management (MVP):** Adapt DC1's weapon tab for Max (Wrench/Gun) and Monica (Sword/Armlet) with WHP, ABS, SP, stats, equip, repair, level up, and Build Up.
- **Phase 4 — Max / Monica Switcher (MVP):** One-tap switching between Max and Monica mid-dungeon with live character status plate (respecting floor restrictions).
- **Phase 5 — Polish:** Split title screen effect, loading splash ("Dual Screen running"), AMOLED polish.
- **Deferred (Post-MVP):** Ridepod parts & switching, Monster Transformation badges, NTSC-U support.
- **Explicitly Out of Scope:** Georama editor, Finny Frenzy.
- **Spheda (in scope, read-only):** the Map tab shows the hole being played as a 3D course with the ball, the pin and the aimed arc. It only reads `CSphida`; it never moves the ball or takes a shot.

## Build, Test & Debug Workflow
```bash
# Build & install Debug APK over ADB
cd port/android
./build-android.sh debug --install

# Filter device logs for dual-screen & crashes
adb logcat -s ChronicleTwo:V ThorPanel:V AndroidRuntime:E libc:F
```
- Before completing any phase: run `clang-format` on touched C++ files, confirm the PC build still compiles (`./build.sh`), and update `docs/ANDROID_THOR.md` with what changed and what was verified on the Thor.

## Working Style for Claude
- **Port, don't rewrite:** When implementing Android, Vulkan, or `thor_panel` features, reference `../Chronicle-Dual-Screen` first and reuse its structure verbatim where possible.
- **Explore before editing:** Always grep/read the decompiled DC2 inventory, weapon, and character-switch functions in `ps2/` or `port/` before writing `thor_bridge`—never assume DC1 struct layouts carry over.
- **Small, testable commits:** One subsystem or UI interaction per step, testable via `adb install` on the Thor.
- **Log discoveries:** Record every mapped DC2 symbol (active item array, weapon structs, party state flag, texture loader) in `docs/ANDROID_THOR.md`.