# ChronicleTwo Dual Screen

**Dark Chronicle (Dark Cloud 2), running natively on the AYN Thor:** the game on the top screen, and a live touch
menu on the bottom screen that never pauses play.

This is an Android build of [ChronicleTwo](https://github.com/TheMoonPeople/ChronicleTwo), the decompilation and native
port of the PlayStation 2 game. It is not an emulator: the game runs as a native Android app with Vulkan.

**Trailer:** [watch it on YouTube](https://youtu.be/Xvddg5oleVM).

## What you need

- An AYN Thor.
- Your own copy of **Dark Chronicle** (PAL) or **Dark Cloud 2** (US) as an `.iso` file. No game data comes with the app.
- About 11 GB of free space while the game data is set up (about 4 GB once it is done).

No PC is needed: everything is set up on the Thor.

## Installing

1. Copy your disc image (`.iso`) onto the Thor, for example into `Download`.
2. Download the latest APK from the [Releases page](https://github.com/SirTobyGirl/Chronicle2-Dual-Screen/releases)
   and install it.
3. Open **Dark Chronicle** and choose which face buttons your Thor has (white, black or coloured), so the game's
   button prompts match them.
4. Tap **Choose disc image** and pick the ISO. The game data is converted on the Thor, once, in about ten minutes, with something to play meanwhile.
   It carries on if you open another app or turn the screen off.
5. The game starts. New versions download from GitHub and install themselves when you open the app, before you start
   playing.

## The bottom screen

In towns, on the title screen and in cutscenes, the bottom screen continues the top screen's picture. In play, a bar
along its foot holds the three active-item buttons and six tabs; a tab opens its page over the bottom screen, and
tapping it again (it reads **HIDE**) closes it.

| Tab | What it does |
|---|---|
| **Items** | The bag as a grid: drag items between the bag and the three active slots, tap to use, read each item's help text, throw items away. |
| **Map** | A live 3D map of the dungeon floor or town you are in, with doors and the townspeople by name; pinch to zoom, drag to turn. In dungeons it tracks the floor's medal conditions; during Spheda it shows the course with the ball, the pin and the aimed shot. |
| **Weapons** | Max's and Monica's two weapons each, with WHP, ABS and stats. Fuse synthspheres, Spectrumize items, and see what a Build Up needs. |
| **Party** | Both characters' HP and weapons. Switch between Max and Monica in a dungeon (floor seals respected), and enter the Ridepod or a monster form. |
| **Inventions** | The ideas you can photograph in the current area, ticked once your idea book holds them, with hints. |
| **Settings** | The Thor's own settings (below). |

Everything you do on the bottom screen goes through the game's own rules, at a safe point in its loop, so a tap never
breaks the game's state. Touching the bottom screen never takes the controller away from the game.

## Online play

In Palm Brinks, Jurak Mall, Starlight Temple, Luna Lab and Gundorada Workshop you see other players walking about, eight to a group.
There is nothing to sign up for.

- **Chat** is a list of set phrases, so nobody can type anything unwanted. Your name is made up for you, such as "Brave Wrench".
- **Meeting a friend:** tap **HERE** on the bottom screen, or **Settings > Online Settings > Change Group**, and pick the same group.
- **Ghosts:** the grey, see-through figures are recorded walks, some of players who were here before and some put in to start the towns off.
  Your own latest walk in each town may be shown to others, with your made-up name and clothes.
- **Who is online:** tap the group you are in for its players, their made-up names and where they are.
- **Partners:** on the Party tab in town, add up to three people you meet. In a dungeon, call one to fight beside you. It is a copy that your game moves; the
  player goes on with their own game.
- **Chests of the fallen:** fall in a dungeon and a chest with an item like one of yours is left on that floor for others; you lose nothing. You may find
  other people's, and some were put in to start things off.
- **Ridepod:** once the story has given you one, take it out in these towns with its button on the bottom screen, online or not.
- **What is shared:** where you walk, how your character looks, the phrases you pick and the mark beside your name, only while you are in
  one of these towns. In a dungeon, only which floor's chests to look for and, if you fall, an item or two and your made-up name. Not your saves, your real name or anything about your accounts. As with any online service, the server sees your internet
  address while you are connected; it is not kept with the walks.
- **The Waiting Room:** what you play while the game installs, and later from **Extras > Replay Install Demo** on the title menu. Your neighbours' fights
  show through the glass walls, live or as ghosts, and there is a high score table. It asks before it connects the first time. The server keeps your best score
  there with your made-up name, and a scrambled random number so that you have one line in the table.
- **Turning it off:** it starts switched on. Use **Online Features** on the title menu, or **Settings > Online Settings**.

## Made for the Thor

- **Button prompts** in Nintendo layout (A on the right, B at the bottom), drawn in your Thor's colours: white, black,
  or coloured (A red, B yellow, X blue, Y green).
- **Power modes:** Standard (60 FPS at full resolution, cool and quiet, how it starts), High (up to 120 FPS, warmer) or Saver (30 FPS at the
  PS2's resolution, for the longest battery life). They set the frame rate and resolution, so those rows are locked in the game's own options.
- **Top screen info:** off, a frame-rate counter, or frame rate with battery level and the time.
- **Saves that move with you:** saves use the PC port's format and folder layout. On any save screen, pick "Cloud save"
  to keep a save in a folder you choose (Google Drive, Syncthing...), so the same save plays on the Thor and on a PC. Your other
  saves stay on the device.
- **PlayStation 2 saves:** at the end of the Continue screen, choose "PlayStation 2 save" and pick a memory card (`.ps2`), a `.psu` or a `.max` from a PS2 or an
  emulator. Its saves are added to your list, and none of yours is replaced.
- **Stick lights** show who you are playing, and warn of low health or a weapon about to break. **Settings > Stick Lights** changes or stops it.
- **Updates** from this page's releases: at start the app says when one exists and what it contains, and you choose to install or skip it. You can switch the check off in Settings.
- **Turnip graphics driver:** the app carries [Mesa](https://www.mesa3d.org/)'s free, open-source driver (MIT licence) and offers it at the first
  start, for a steadier frame rate. Change it in **Settings > Graphics Driver**. Another Turnip package put in the app's `drivers` folder can be
  picked there too.

## Status

This is a work in progress, built on a decompilation that is itself in progress, so expect rough edges.

- PAL and US discs work; the Japanese one does not. The US version is in English only, and a few words the game takes from the app keep
  their British spelling.
- Ridepod information and controls are not built yet. The plan is to show them on the bottom screen while Max is in the Ridepod.
- After a crash, the app offers to send a report the next time you open it. Nothing is sent without your say-so:
  [what it sends](docs/REPORTING_CRASHES.md#the-quick-way-let-the-app-send-it).
- Found a crash or a bug? [Report it here](https://github.com/SirTobyGirl/Chronicle2-Dual-Screen/issues/new/choose).
  The [crash reporting FAQ](docs/REPORTING_CRASHES.md) shows where the crash files and logs are, and how to get them
  off the Thor.

## Building from source

The APK is built on Linux with the Android NDK; `port/android/build-android.sh profile` builds it and
`port/android/release-apk.sh` publishes a release. [docs/ANDROID_THOR.md](docs/ANDROID_THOR.md) is the development log:
how each part works, the game structures it reads, and what has been tested on the Thor. The rest of the tree is
ChronicleTwo's: see its [README](https://github.com/TheMoonPeople/ChronicleTwo) for the decompilation, the PC port and
the other builds.

## Credits

- [TheMoonPeople/ChronicleTwo](https://github.com/TheMoonPeople/ChronicleTwo): the decompilation and native port this
  build is made from, and its Kazarov engine.
- [Chronicle-Dual-Screen](https://github.com/SirTobyGirl/Chronicle-Dual-Screen): the Dark Cloud dual-screen build for the
  Thor that this one follows.

Dark Chronicle and Dark Cloud are the property of their owners. This project contains no game data; you need your own
copy of the game.
