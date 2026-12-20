---
title: "ChronicleTwo Dual Screen"
description: "Native Android port of Dark Chronicle (Dark Cloud 2) for the AYN Thor: the game on the top screen, a live touch menu for items, weapons, party and maps on the bottom"
date: "2026-12-19 12:00"
slug: "chronicletwo-dual-screen"
category: "game"
project_page: "https://github.com/SirTobyGirl/Chronicle2-Dual-Screen"
media:
  - type: "video"
    url: "https://www.youtube.com/watch?v=Xvddg5oleVM"
tags:
  - dark cloud
  - ps2
  - jrpg
  - port
---

## Description
ChronicleTwo Dual Screen is a native Android build of [ChronicleTwo](https://github.com/TheMoonPeople/ChronicleTwo), the
Dark Chronicle (Dark Cloud 2) decompilation and PC port, made for the AYN Thor. It is not an emulator: the game runs
natively with Vulkan on the top screen, and the bottom screen becomes an always-on touch panel that never pauses play.

The bottom screen offers:

- **Items**: drag and drop between the bag and the active slots, tap to use, item help text.
- **Weapons**: Max's and Monica's two weapons each, with WHP, ABS, repair and build-up details.
- **Party**: switch between Max and Monica mid-dungeon (floor seals respected), Ridepod and monster forms.
- **Map**: a live 3D map of dungeon floors and towns, with doors, townspeople by name, and a Spheda course view.

The app ships no game data. On first start you pick your own Dark Chronicle (PAL) disc image and it is converted on
the Thor, once. Saves use the PC port's format and folder layout, so they move between the Thor and a PC.

## Setup guide
1. Copy your own `Dark Chronicle (PAL).iso` onto the Thor (for example into `Download`).
2. Download the latest APK from the [Releases page](https://github.com/SirTobyGirl/Chronicle2-Dual-Screen/releases) and install it.
3. Open **Dark Chronicle**, tap **Choose disc image** and pick the ISO. The conversion runs on the device and takes about 8 minutes; keep the app open. It needs about 11 GB of free space while it works.
4. When it finishes the game starts. Later updates download from GitHub and install themselves when you open the app, before you start playing.

## Known issues
- PAL release only for now; NTSC-U is planned.
- Work in progress: ChronicleTwo is itself an active decompilation, so expect rough edges.
