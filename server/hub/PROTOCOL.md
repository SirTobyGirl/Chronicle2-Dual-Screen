# The hub's messages (version 1)

A WebSocket at `/hub`; every message is one binary frame, little-endian. `GET /status` answers
`{"online": 3, "plazas": 1, "capacity": 8, "version": 1}` for the title screen.

| From the game | Bytes after the kind |
|---|---|
| 1 Hello, first and once | version u8, then a look |
| 2 Move, up to ten a second | a move |
| 3 Emote | number u8, below 16; one a second is passed on |
| 4 Look, when it changes | a look |

| To the game | Bytes after the kind |
|---|---|
| 1 Welcome | id u8, name u8 u8, capacity u8, plaza u16, online u16 |
| 2 Join, or a changed look | id u8, name u8 u8, what u8 (0 a player, 1 a ghost), a look |
| 3 Leave | id u8 |
| 4 State, ten a second while anyone moves | count u8, then for each: id u8, a move |
| 5 Emote | id u8, number u8 |
| 6 Refused | why u8 (1 another version, 2 full), the hub's version u8 |

- **Look:** character u8 (0 Max, 1 Monica), then u16 item numbers for armband, head, feet and clothes,
  then for the Ridepod they are in: arm, body, energy pack and legs, or four zeros on foot.
- **Move:** map i16; x, y, z f32; turn u16 (65536 a full turn); motion u8 (0 stand, 1 walk, 2 run; below 64); motion flags u8.
- **Name:** two numbers, each below 32, for the game's lists of describing words and nouns.
- Send a move at least every 20 seconds, even when standing still, or the hub lets the player go.

**The game must check looks too.** The hub knows only that an item number is small. The game may load it only when it is an
item of that kind for that character.

## Running it

`python3 hub.py` listens on `127.0.0.1:18080`. `HUB_HOST`, `HUB_PORT`, `HUB_MAX_PLAYERS` (200), `HUB_PER_ADDRESS` (4) and
`HUB_TRUST_PROXY=1` behind a reverse proxy change that; `HUB_TEST_GHOSTS=3` shows a plaza's first three as ghosts. `python3 walker.py --players 7` brings pretend players.
Tests: `python3 -m unittest`.
