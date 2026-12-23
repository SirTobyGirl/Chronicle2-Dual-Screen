# Performance figures (AYN Thor)

Every figure worth quoting, in one place. How the work was done is in `ANDROID_THOR.md`. Add new runs here with their date and build.

## Before quoting these

- One Thor (Snapdragon 8 Gen 2, Adreno 740), one run per row, so differences of a few percent mean nothing.
- Each run is 75 seconds or a little more of the same scripted walk; the chips are read over about 40 seconds. Runs followed one another, so temperatures compare
  only roughly.
- Battery draw was read with USB plugged in. It is good for comparing rows, not for working out hours of play.
- **Not measured:** fan speed, hours of battery, the new build in heavy fights and cutscenes.
- "New" is the performance update (branch `thor-performance`), not yet released when this was written.

## Main results (2026-12-22)

Extended view, 1920x2030, 60 FPS cap except High (no cap). FPS is the median; "lowest" is the lowest one-second reading.
Late images: in-between pictures shown later than planned. GPU work is busy share times clock.

| Place | Build | Mode | Driver | FPS | Lowest | Late images | GPU work (MHz) | GPU (C) | Board (C) | Battery (mA) |
|---|---|---|---|---|---|---|---|---|---|---|
| Forest | 1345 | High | System | 87.1 | 59.6 | not counted | 644 | 68 | 56.6 | 1627 |
| Forest | 1345 | 60 FPS | System | 59.3 | 55.0 | not counted | 491 | 65 | 55.3 | 1285 |
| Forest | 1345 | 60 FPS | Turnip V39 | 60.2 | 59.3 | not counted | 454 | 64 | 54.7 | 1197 |
| Forest | 1345 | 60 FPS | Turnip T30 | 60.1 | 59.2 | not counted | 454 | 63 | 54.6 | 1236 |
| Forest | New | Standard | System | 58.2 | 47.1 | 84 of 1216 | 305 | 53 | 48.0 | 855 |
| Forest | New, flicker fix | Standard | System | 58.4 | 45.7 | not counted | 299 | 54 | 47.8 | 855 |
| Forest | New | Standard | Turnip V39 | 60.2 | 57.4 | 2 of 1218 | 295 | 55 | 48.9 | 869 |
| Forest | New | Standard | Turnip T30 | 60.1 | 58.4 | 1 of 1217 | 298 | 55 | 49.2 | 864 |
| Forest | New, flicker fix | Standard | **Turnip 26.3.3** | 60.1 | 54.0 | not counted | 300 | 53 | 47.9 | 862 |
| Palm Brinks | 1345 | High | System | 103.2 | 61.4 | not counted | 611 | 64 | 53.8 | 1427 |
| Palm Brinks | 1345 | 60 FPS | System | 59.4 | 45.1 | not counted | 437 | 59 | 52.8 | 1067 |
| Palm Brinks | 1345 | 60 FPS | Turnip V39 | 60.0 | 46.6 | not counted | 461 | 60 | 52.8 | 1024 |
| Palm Brinks | New | Standard | System | 59.2 | 42.1 | 68 of 1213 | 276 | 53 | 47.9 | 765 |
| Palm Brinks | New, flicker fix | Standard | System | 59.3 | 46.9 | not counted | 280 | 52 | 47.4 | 801 |
| Palm Brinks | New | Standard | Turnip V39 | 60.2 | 45.2 | 24 of 1214 | 303 | 53 | 48.3 | 767 |
| Palm Brinks | New | Standard | Turnip T30 | 59.7 | 47.5 | 12 of 1216 | 309 | 53 | 48.5 | 768 |
| Palm Brinks | New, flicker fix | Standard | **Turnip 26.3.3** | 59.7 | 47.5 | not counted | 316 | 52 | 47.6 | 749 |

**In short**

- Update against 1345 as it came (High, system driver) in the forest: GPU work down 53%, battery draw down 47%, board about 9 C cooler, for 60 FPS instead of 87.
- Update against 1345 at the same 60 FPS, system driver, forest: GPU work down 39%, battery draw down 33%, board about 7 C cooler.
- Turnip against the system driver in the update: same heat and battery, steadier pictures (forest 2 late against 84, town 24 against 68, both V39).
- Palm Brinks still has moments in the 40s on every driver. The late images of the driver the update carries (26.3.3) were not counted.

## High mode in the update (2026-12-23)

No frame cap, extended view. The battery was at 90% with USB in and drew differently from the day before: compare its column only within this table.

| Place | Build | Driver | V-Sync | FPS | Lowest | GPU work (MHz) | GPU (C) | Board (C) | Battery (mA) |
|---|---|---|---|---|---|---|---|---|---|
| Forest | New | System | On | 60.1 | 59.0 | 563 | 61 | 53.3 | 1006 |
| Forest | New | System | On | 60.2 | 59.1 | 560 | 65 | 57.2 | 1106 |
| Forest | New | System | On | 59.5 | 57.1 | 555 | 63 | 57.3 | 1118 |
| Forest | New | System | On | 79.2 | 57.9 | 601 | 65 | 58.1 | 1124 |
| Forest | New | System | Off | 59.5 | 59.1 | 557 | 64 | 57.4 | 1074 |
| Forest | New | System | Off | 59.4 | 58.6 | 549 | 64 | 57.5 | 1063 |
| Forest | 1345 | System | On | 60.2 | 58.0 | 569 | 65 | 57.8 | 1098 |
| Forest | New | **Turnip 26.3.3** | On | 95.6 | 65.5 | 662 | 70 | 58.7 | 1319 |
| Forest | New | **Turnip 26.3.3** | On | 95.7 | 65.2 | 660 | 73 | 61.4 | 1403 |
| Forest | New | **Turnip 26.3.3** | Off | 94.9 | 64.8 | 671 | 72 | 61.1 | 1438 |
| Palm Brinks | New | System | On | 103.7 | 59.5 | 580 | 63 | 54.5 | 986 |
| Palm Brinks | New | **Turnip 26.3.3** | On | 103.8 | 63.4 | 634 | 68 | 58.0 | 1136 |

- **System driver in High:** after a heavy spot it often stays at 60 with the GPU only 85% busy, and sometimes climbs back (79 here, 87 the day before). 1345
  does the same, so it is not the update. Turnip did not do it in three runs.
- Turnip in High is therefore faster in the forest, and warmer for it. In town they are level.
- V-Sync makes no difference.

## Earlier work, already released (2026-12-22, system driver, 60 FPS cap)

| Change | Place | Before | After |
|---|---|---|---|
| Outlines bounded to the character | Rainbow Butterfly Wood | 40 FPS, 20.7 ms display GPU | 60 FPS, 8.3 ms |
| Outlines bounded to the character | Palm Brinks | 15.6 ms display GPU | 5.5 ms |

Known dip then: Mount Gundor with a big monster close to the camera, 40-45 FPS for about three seconds on every driver.

## Raw results

Kept on the development PC, not in git: `~/.local/share/chronicle-performance/2026-12-22/` (`runs.csv` with every run, the game logs, and the test script and
walks). In `runs.csv`, leave out:

- "wood" runs before 22:20: made before the dungeon walk existed, much lighter than the later ones.
- "new Normal": an old build by mistake, really 1345 again.
- "s2", "dbg", "pace", "ring", "slack": experiments on the way.

The High runs of 2026-12-23 are in `~/.local/share/chronicle-performance/2026-12-23/`.
