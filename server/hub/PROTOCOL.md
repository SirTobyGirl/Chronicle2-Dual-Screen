# The hub's messages (version 1)

A WebSocket at `/hub`; every message is one binary frame, little-endian. `GET /status` answers
`{"online": 3, "plazas": 1, "capacity": 8, "version": 1}` for the title screen.

| From the game | Bytes after the kind |
|---|---|
| 1 Hello, first and once | version u8, town u8, then a look; 16 more for someone with a key; in the waiting room then 2 more, the name they had there before |
| 2 Move, up to ten a second | a move |
| 3 Emote | number u8, below 16; one a second is passed on |
| 4 Look, when it changes | a look |
| 5 Mine, after a welcome | the walk numbers of this device, 4 bytes each, 30 at most |
| 6 Groups | nothing: asks for the list |
| 7 Go, to another group; one a second | its number u8, 0 for a new one |
| 9 Scene, in the waiting room instead of a move | a move, points u32, health u8, count u8 (16 at most), then 4 bytes for each enemy |
| 8 Score, in the waiting room; one a second | the device's number 8 bytes, points u32: a game just over, or 0 to ask |
| 10 Fell, first and only | version u8, dungeon u8, floor u8, chest u32, item u16, rare item u16 or 0; 16 more for someone with a key |
| 11 Chests, first and only | version u8, dungeon u8, floor u8, then 4 bytes for each chest already known, 30 at most |

| To the game | Bytes after the kind |
|---|---|
| 1 Welcome | id u8, name u8 u8, capacity u8, plaza u16, online u16, walk 4 bytes |
| 2 Join, or a changed look | id u8, name u8 u8, what u8 (0 a player, 1 a ghost), a look |
| 3 Leave | id u8 |
| 4 State, ten a second while anyone moves | count u8, then for each: id u8, a move |
| 5 Emote | id u8, number u8 |
| 6 Refused | why u8 (1 another version, 2 full), the hub's version u8 |
| 7 Groups | count u8, 30 at most, then for each: number u8, players u8 |
| 9 Scene, instead of a state | id u8, then a scene as above |
| 8 Scores | count u8, 10 at most, then for each: name u8 u8, flair u8, points u32; then this player's place u16 (0 none) and best u32 |
| 10 Fell | nothing: it was heard |
| 11 Chests | count u8, 2 at most, then for each: chest u32, item u16, rare item u16, name u8 u8 |

- **Town:** 1 Palm Brinks, 2 Jurak Mall, 3 Starlight Temple, 4 Luna Lab, 5 Gundorada Workshop, 7 Sindain with its station, each with its houses; 8 the Channel Entrance and 9 Palm Brinks on the night the story begins. Players and ghosts of one town
  are never in another. Another town is another connection.
- **The waiting room** is town 6, the install demo's (`docs/INSTALL_DEMO.md`): everything above, but each player is in a room of their own and sees the two next door
  (`DemoOthers.neighbours`: players in the order of their ids, as a ring). So a move comes with the fight round it, for the ghosts' too, and there are ghosts only
  while there are fewer than three players. An enemy is its number and mood (`number << 3 | mood`), x and z in twos from the middle (i8) and its turn (u8, 256 a full
  one). Its moves say map 900, and as
  motion what Monica does (`DemoRoom.Act`, 20 to 24 the hits of the combo), and in the flags a count that goes up each time she begins something.
- **A name that stays:** the game keeps the first name it gets there and asks for it again in the hello; it gets it unless somebody in the group has it now.
  In the towns names stay new each time.
- **Scores** (`scores.py`): the best of each player, the first 100 kept in the file `HUB_SCORES` names, with the made-up name they had then. Who is who goes by a
  random number each app makes for this alone, kept here only as a hash; someone with a name of their own by that. More points than the time since
  the connection allows are not taken; otherwise the game's word is. A change goes to everyone in the room.
- **Groups:** a plaza is a group of the town and numbered in it. A hello gets the fullest one with fewer than six players (`CROWD`), so that two
  places stay for those who Go there on purpose, and a new one when there is none. Go is answered with another welcome, and all joins again, or
  with the list when that group is full or gone. Players only are counted.
- **Chests** (`chests.py`): someone who falls in a dungeon leaves one, and others find it on that floor. No group and no hello: the game connects, asks one
  thing, and closes when it has the answer. The chest's number is the game's own, at random, so it can say which were its own or are opened. Kept in the file `HUB_CHESTS` names:
  the newest 30 of a floor for 14 days, ten a day from one address, with a made-up name of the hub's. **The game that finds one decides** whether
  the items may be in a chest at all, and whether it is the plain one or the rare one: the hub knows only that the numbers are small.
- **Look:** character u8 (0 Max, 1 Monica, 2 Flotsam, who wears none of the items), then u16 item numbers for armband, head, feet and clothes,
  then for the Ridepod they are in: arm, body, energy pack and legs, or four zeros on foot, then flair u8 (0 none,
  1 bug hunter, 2 thumbs up, 3 thumbs down, 4 diamond, 5 handy stick, 6 Dark Cloud; below 16): the game's word, checked by nobody.
- **Monica as a monster:** character 1 with the monster's number in the place of the Ridepod's arm and no legs, over what she wears. The hub needs to know nothing of
  it, and keeps it for the ghost. Games up to build 1409 see nobody riding and show her in her clothes; newer ones take only a monster of a badge.
- **Move:** map i16; x, y, z f32; turn u16 (65536 a full turn); motion u8 (0 stand, 1 walk, 2 run, 16 and on fishing; below 64); motion flags u8.
- **Name:** two numbers, each below 32, for the game's lists of describing words and nouns. Or 255 and the number of a name of someone's own
  (`kOwnNames`), shown in gold: the hub gives it only for that name's key, of which it knows just the SHA-256 (`HUB_OWN_NAMES`, in order,
  with spaces between). A wrong key is no error.
- **Kept characters:** Flotsam is only for name 1's key (`KEPT`). From anyone else the hub passes on Max in his usual clothes.
- Send a move at least every 20 seconds, even when standing still, or the hub lets the player go.

**Ghosts** (`ghosts.py`): a player's walk is recorded while they are here and kept when they leave, with the look and the made-up name
but nothing of whose it was: at least 20 seconds and 400 units, at most three minutes, with stands cut to two seconds. Ghosts have
all the places of a plaza that players leave empty, each sent as a join of a ghost, states and a leave; one goes when a player needs the place. Most are walks that pass near a player, begun a little before that.
In towns 8 and 9 (`WAVES`) they come as a wave: none until a player has moved, as a scene of the story would hide them, then one after another (`WAVE_NEXT`) until the plaza is full, all passing near that player. The welcome's walk
number is the new recording's. The game keeps its last 30 and says them as Mine, so that nobody meets their own ghost. Each player has
one walk a town: a new one takes the place of those the game said were Mine, and of any with the same name of someone's own; one too short
to keep leaves the last. The newest 50 of each town are
kept, in memory, or on the disk in the folder `HUB_WALKS` names (`HUB_KEEP_WALKS` for another number). `HUB_OWN_GHOSTS=1` shows players
their own too, to test alone.

**The game must check looks too.** The hub knows only that an item number is small. The game may load it only when it is an
item of that kind for that character.

## On a server

`sudo ./install.sh --caddy online.example.org` installs `chronicle-hub.service` on the loopback, with the walks in `/var/lib/chronicle-hub`, and adds the
site to Caddy, which gives TLS. The app is then built with `CHRONICLE_HUB_URL=wss://online.example.org/hub`. A `hub.env` beside the
script (never in git) sets `HUB_OWN_NAMES`. Run it again to update.

## How many play

`days.py` keeps totals a day in the file `HUB_DAYS` names: players, visits, the most at once, minutes, and visits by place. No names and no addresses; how a player is
counted once is at the top of it. Someone with a name of their own is not counted. On the server: `sudo python3 -B /opt/chronicle-hub/days.py`.

## Running it

`python3 hub.py` listens on `127.0.0.1:18080`. `HUB_HOST`, `HUB_PORT`, `HUB_MAX_PLAYERS` (200), `HUB_PER_ADDRESS` (4) and
`HUB_TRUST_PROXY=1` behind a reverse proxy change that. `python3 walker.py --players 7` brings pretend players.
Tests: `python3 -m unittest`.
