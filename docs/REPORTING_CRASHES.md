# FAQ: reporting a crash or a bug

Dark Chronicle DS is a work in progress, built on a decompilation that is itself in progress. Crashes and bugs will
happen, and a good report is the fastest way to get one fixed. This page explains how to send one.

## The quick way: let the app send it

After a crash, the next time you open the app it asks whether to send a report (from the first release after build
1283). Choose **Send**, and it shows a short code. If you post about the crash or open an issue, mention that code: it's
how the report is found.

Nothing is sent unless you say so. **See what's sent** opens every file in the report, exactly as it would go, before you
decide. A copy of each report you send stays on your Thor, in the app's `sent_reports` folder (the last ten). After a report
has gone you can choose **Always send after a crash**, and the message after each later one lets you turn that off again.

Build 1296 has an older version of this message, with the saves box ticked: untick it if you don't want to send your saves.

| Sent | Not sent |
|---|---|
| The crash report and the session's log, with folder paths removed | Your name, email or any account |
| Your game settings | Your disc image or game data |
| Your autosave and newest save, only if you tick the box | Your other saves and the photos in your album folder |
| The Thor's model, Android version, the app's build, and why Android says the app closed | |

A save can hold photos you took in the game and names you typed for things like fish or the Ridepod. Reports go to a server
run by this project, only the developer can read them, and they are deleted after 90 days. Your internet address is used to
limit how many reports one sender can make, and isn't stored with the report. To have one deleted sooner, open an issue with
its code.

## Where do I report it myself?

Open an issue on GitHub: https://github.com/SirTobyGirl/Chronicle2-Dual-Screen/issues/new/choose

Choose **Crash or bug report**. The form asks for the details below. You need a free GitHub account.

## What should a report include?

1. **What happened.** For example: "the game closed", "the screen froze", "the bottom screen went black", "the item
   did nothing".
2. **What you were doing just before.** For example: "skipped the cutscene after the boss", "tapped USE on a Fruit of
   Eden as Monica", "switched to the Ridepod in Underground Channel, floor 3".
3. **Whether it happens again.** Can you make it happen again by doing the same thing? Every time, sometimes, or only
   once?
4. **Your build number.** On the Thor: Android **Settings > Apps > Dark Chronicle**. The version is shown as, for example,
   `0.1-dual-1271`, and the number at the end is the build.
5. **The crash files and the log** (see below). These matter most: they say where in the game's code it went wrong.
6. **Optional:** a screenshot or a short screen recording, and anything you changed in the game's Options or the
   Settings tab (for example a custom GPU driver).

## Where are the crash files and the log?

The game keeps them in its own folder on the Thor's storage:

```
Android/data/org.themoonpeople.chronicletwo/files/
├── logs/                     one log per play session, e.g. darkchronicle-20261221-183005-a1b2.log
└── saves/crashes/            one folder per crash, e.g. 20261221-183005-a1b2/
    └── <session>/
        ├── report.txt        what went wrong and where
        ├── darkchronicle.log the session's log up to the crash
        └── config.json       your settings, with personal paths removed
```

- **After a crash:** attach the **whole newest folder** in `saves/crashes/`. Zip it first, because GitHub only accepts
  single files.
- **After a bug without a crash** (something wrong, but the game kept running): attach the **newest log** from `logs/`.
  If you've restarted the game since, attach the second-newest, from the session where it happened. The date and time
  are in the file name.

Neither folder holds your saves or any game data, so they're safe to share.

## How do I get the files off the Thor?

Android 13 hides the `Android/data` folder from most file manager apps, so the easiest way is through a PC:

1. Connect the Thor to a PC with a USB cable.
2. On the Thor, pull down the notifications, tap the USB notification and choose **File transfer**.
3. On the PC, open the Thor in the file browser and go to **Internal storage > Android > data >
   org.themoonpeople.chronicletwo > files**.
4. Copy the folder or log you need to the PC, zip it, and attach it to the issue.

Some file manager apps for Android can open `Android/data` on the Thor itself, usually with extra setup. Any of them
works if you already use one.

**For developers, with adb:**

```bash
adb pull /sdcard/Android/data/org.themoonpeople.chronicletwo/files/saves/crashes
adb pull /sdcard/Android/data/org.themoonpeople.chronicletwo/files/logs
```

## Is it a Dark Chronicle DS bug or a ChronicleTwo bug?

You don't need to work that out: report it here, and it will be passed on upstream to
[TheMoonPeople/ChronicleTwo](https://github.com/TheMoonPeople/ChronicleTwo) if it also happens in their PC version.
Please don't report problems with this Android port on their page.

## What should I never attach?

- **Your disc image** (`Dark Chronicle (PAL).iso`), or the converted game data (`data.zip`). They're copyrighted, and
  they aren't needed to fix a bug.
- **Your saves** in a public issue, unless asked for one. The app's own report sends them privately.

## The game crashed but there's no folder in `saves/crashes/`

A crash very early on, before the game had read its settings, may not leave a folder. Report it anyway, with:
- the newest log from `logs/`;
- what you saw on the screen;
- how far it got (the app's setup screen, the converting screen, the title screen).

## It's slow or stutters

That's worth reporting too. Each log has `perf` lines, which show where the game took too long. Mention where it
happens (the town or dungeon, the floor, a cutscene) and attach that session's log.
