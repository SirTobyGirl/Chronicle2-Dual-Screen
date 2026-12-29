#!/usr/bin/env python3
"""The towns' hub: passes players' positions to the others in the same plaza. Python 3.11+, standard library only.

One port, meant for the loopback behind a web server that adds TLS: a WebSocket at /hub for the game and GET /status with how
many are online. Only walks are stored, without whose they were (ghosts.py), and nothing a player sends is passed on unchecked: a message has a fixed size and every
field a range. There is no text at all; names are two numbers the game turns into words. PROTOCOL.md has the messages.
"""

from __future__ import annotations

import asyncio
import base64
import hashlib
import hmac
import json
import math
import os
import random
import struct
import sys
import time
from collections import Counter, deque

from chests import Chests
from days import Days
from ghosts import KEEP, Recorder, Shelf, Walk
from scores import FASTEST, HEAD_START, Scores

VERSION = 1
CAPACITY = 8  # players and ghosts in one plaza
CROWD = 6  # players a plaza gets by itself: the other places are for those who pick it, to meet a friend
TICK = 0.1  # seconds between states
HELLO_SECONDS = 5  # to say who you are after connecting
SILENT_SECONDS = 20  # without a message, then the player is gone
RATE, BURST = 25.0, 50.0  # messages a second, and how many at once
MAX_UNSENT = 64 * 1024  # bytes waiting for a slow player before they are dropped
MAX_COORDINATE = 50_000.0
ADJECTIVES, NOUNS = 32, 32  # the game's word lists for names
NAMES = [bytes([a, n]) for a in range(ADJECTIVES) for n in range(NOUNS)]
MOTIONS, EMOTES = 64, 16
TOWNS = 9  # numbered from 1; players and walks of one are never in another
ROOM = 6  # this one is none of the story's: the install demo's waiting room, which has scores

# From the game.
C_HELLO, C_MOVE, C_EMOTE, C_LOOK, C_MINE, C_GROUPS, C_GO, C_SCORE, C_SCENE, C_FELL, C_CHESTS = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
# To the game.
S_WELCOME, S_JOIN, S_LEAVE, S_STATE, S_EMOTE, S_REFUSED, S_GROUPS, S_SCORES, S_SCENE, S_FELL, S_CHESTS = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
REFUSED_VERSION, REFUSED_FULL = 1, 2
PLAYER, GHOST = 0, 1  # what a join is of
KEY = 16  # bytes after the look in the hello of someone with a name of their own
OWN_NAME = 255  # in place of a name's first number; the second is whose
KEPT = {2: {1}}  # characters only some may be, by the numbers of their own names: Flotsam is SirTobyGirl's
GHOST_FIRST = 2.0  # seconds after the first player before the first ghost
GHOST_NEXT = 1.0, 4.0  # and between two, at random
WAVES = 8, 9  # the opening's places: everyone goes the same way there, so ghosts set off beside whoever arrives, one after another
WAVE_NEXT = 0.4, 1.0  # seconds between two of a wave

LOOK = struct.Struct("<B8HB")  # character; armband, head, feet and clothes; the Ridepod's arm, body, pack and legs: item numbers; flair
HELLO = struct.Struct("<BB")  # version and town, before a look
FELL = struct.Struct("<BBBIHH")  # version, dungeon, floor; the chest's number, its plain item and its rare one or 0; then perhaps a key
FLOOR = struct.Struct("<BBB")  # version, dungeon, floor; then 4 bytes for each chest known already
CHEST = struct.Struct("<IHH2s")  # number, plain item, rare item, name
SCORE = struct.Struct("<8sI")  # the device's own random number, points
FIGHT = struct.Struct("<IBB")  # after a move, in the waiting room: points, health, how many enemies; then ENEMY bytes for each
ENEMY, ENEMIES = 4, 16
NEIGHBOURS = 2  # rooms next to one's own
MOVE = struct.Struct("<h3fHBB")  # map, position, turn, motion, motion flags

GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
OP_TEXT, OP_BINARY, OP_CLOSE, OP_PING, OP_PONG = 1, 2, 8, 9, 10


class Bad(Exception):
    """The other side does not speak the protocol: the connection ends."""


def frame(payload: bytes, opcode: int = OP_BINARY) -> bytes:
    if len(payload) < 126:
        return struct.pack("!BB", 0x80 | opcode, len(payload)) + payload
    return struct.pack("!BBH", 0x80 | opcode, 126, len(payload)) + payload


async def read_frame(reader: asyncio.StreamReader) -> tuple[int, bytes]:
    """One client frame. Every message of the protocol fits the shortest kind: whole, masked and under 126 bytes."""
    first, second = await reader.readexactly(2)
    if not first & 0x80 or first & 0x70 or not second & 0x80 or second & 0x7F > 125:
        raise Bad("frame")
    mask = await reader.readexactly(4)
    data = await reader.readexactly(second & 0x7F)
    return first & 0x0F, bytes(b ^ mask[i & 3] for i, b in enumerate(data))


def check_look(data: bytes) -> bytes:
    if len(data) != LOOK.size:
        raise Bad("look")
    character, *items, flair = LOOK.unpack(data)
    if character > 2 or any(item > 2000 for item in items) or flair > 15:
        raise Bad("look")
    return data


def allowed_look(look: bytes, own_name: int) -> bytes:
    """Someone who may not be a kept character is Max in his usual clothes to the others."""
    keepers = KEPT.get(look[0])
    return look if keepers is None or own_name in keepers else bytes(LOOK.size - 1) + look[-1:]


def check_move(data: bytes) -> bytes:
    if len(data) != MOVE.size:
        raise Bad("move")
    place, x, y, z, _, motion, _ = MOVE.unpack(data)
    if not 0 <= place < 1000 or not all(math.isfinite(v) and abs(v) < MAX_COORDINATE for v in (x, y, z)) or motion >= MOTIONS:
        raise Bad("move")
    return data


def check_scene(data: bytes) -> bytes:
    """A move and the fight around it: the enemies are the game's to read, each four bytes that cannot be wrong."""
    check_move(data[: MOVE.size])
    if len(data) < MOVE.size + FIGHT.size:
        raise Bad("scene")
    count = FIGHT.unpack_from(data, MOVE.size)[2]
    if count > ENEMIES or len(data) != MOVE.size + FIGHT.size + count * ENEMY:
        raise Bad("scene")
    return data


class Player:
    def __init__(self, writer: asyncio.StreamWriter, look: bytes):
        self.writer = writer
        self.look = look
        self.id = 0
        self.name = b"\0\0"
        self.move: bytes | None = None
        self.moved = False
        self.wave_due = True  # until they first walk about
        self.next_emote = self.next_go = self.next_score = 0.0
        self.came = time.monotonic()
        self.wanted = b""  # the name they had in the waiting room before
        self.who = ""  # in the scores, once the game has said
        self.plaza: Plaza | None = None
        self.recorder = Recorder()
        self.own_name = 0  # its number, for whoever has its key
        self.take: Take | None = None
        self.mine: set[bytes] = set()  # the numbers of their own walks, never shown to them

    def send(self, payload: bytes) -> None:
        transport = self.writer.transport
        if transport.is_closing():
            return
        if transport.get_write_buffer_size() > MAX_UNSENT:
            transport.abort()  # too slow to keep up
            return
        self.writer.write(frame(payload))

    def card(self) -> bytes:
        return bytes([S_JOIN, self.id]) + self.name + bytes([PLAYER]) + self.look


class Ghost:
    """A walk being shown."""

    def __init__(self, number: int, walk: Walk, now: float):
        self.id, self.walk, self.began, self.at = number, walk, now, 0
        self.move: bytes | None = None  # the last one sent

    def card(self) -> bytes:
        return bytes([S_JOIN, self.id]) + self.walk.name + bytes([GHOST]) + self.walk.look

    def advance(self, now: float) -> bytes | None:
        """The place reached since the last time, if it is a new one."""
        before = self.at
        while self.at < len(self.walk.steps) and self.walk.steps[self.at][0] <= now - self.began:
            self.at += 1
        if self.at == before:
            return None
        self.move = self.walk.steps[self.at - 1][1]
        return self.move

    def done(self, now: float) -> bool:
        return self.at == len(self.walk.steps) and now - self.began > self.walk.steps[-1][0] + 1.0


class Take:
    """All of a visit by someone with a name of their own, for seed.py to cut the first ghosts from."""

    def __init__(self, folder: str, town: int, look: bytes):
        self.folder, self.town = folder, town
        self.recorder = Recorder(3600.0)
        self.looks = [(0.0, look)]

    def look(self, look: bytes) -> None:
        self.looks.append((self.recorder.steps[-1][0] if self.recorder.steps else 0.0, look))

    def keep(self) -> None:
        if len(self.recorder.steps) < 100:
            return
        fields = {"town": self.town, "looks": [(at, l.hex()) for at, l in self.looks], "steps": [(round(at, 3), m.hex()) for at, m in self.recorder.steps]}
        try:
            os.makedirs(self.folder, exist_ok=True)
            with open(os.path.join(self.folder, f"{int(time.time())}-{self.town}.json"), "w") as out:
                json.dump(fields, out)
        except OSError as error:
            print(f"a take was not kept: {error}", file=sys.stderr, flush=True)


class Plaza:
    """A group of a town, by its number there. Ghosts have the places players leave empty, their numbers from the top."""

    def __init__(self, number: int, town: int = 1):
        self.number, self.town = number, town
        self.players: dict[int, Player] = {}
        self.ghosts: dict[int, Ghost] = {}
        self.shown: deque[bytes] = deque(maxlen=CAPACITY * 2)  # lately
        self.next_ghost = 0.0  # when; 0 before the first
        self.wave: Player | None = None  # who it is for
        self.wave_left = 0  # ghosts still to come in it

    def tell(self, payload: bytes, but: Player | None = None) -> None:
        for player in self.players.values():
            if player is not but:
                player.send(payload)

    def add(self, player: Player, online: int) -> None:
        player.id = next(i for i in range(CAPACITY) if i not in self.players)
        if player.id in self.ghosts:
            self.dismiss(player.id)
        elif len(self.players) + len(self.ghosts) >= CAPACITY:
            self.dismiss(min(self.ghosts))
        taken = {p.name for p in self.players.values()}
        if player.own_name:
            player.name = bytes([OWN_NAME, player.own_name])
        elif player.wanted and player.wanted not in taken:
            player.name = player.wanted
        else:
            player.name = random.choice([n for n in NAMES if n not in taken])
        player.send(bytes([S_WELCOME, player.id]) + player.name + struct.pack("<BHH", CAPACITY, self.number, online) + player.recorder.number)
        for other in (*self.players.values(), *self.ghosts.values()):
            player.send(other.card())
            if other.move:
                player.send(self.place(other.id, other.move))
        self.tell(player.card())
        self.players[player.id] = player
        player.moved = player.move is not None  # those here have not seen where

    def place(self, number: int, move: bytes) -> bytes:
        return (bytes([S_SCENE, number]) if self.town == ROOM else bytes([S_STATE, 1, number])) + move

    def room_for_ghosts(self) -> int:
        """In a town every place left empty; in the waiting room only the rooms next to someone's that no player has."""
        return max(0, NEIGHBOURS + 1 - len(self.players)) if self.town == ROOM else CAPACITY - len(self.players)

    def remove(self, player: Player) -> None:
        if self.players.get(player.id) is player:
            del self.players[player.id]
            self.tell(bytes([S_LEAVE, player.id]))

    def known(self) -> set[bytes]:
        """The names of someone's own that are here: nobody is seen beside their own ghost, nor two of theirs."""
        names = {p.name for p in self.players.values()} | {g.walk.name for g in self.ghosts.values()}
        return {n for n in names if n[0] == OWN_NAME}

    def dismiss(self, number: int) -> None:
        del self.ghosts[number]
        self.tell(bytes([S_LEAVE, number]))

    def haunt(self, shelf: Shelf, now: float) -> None:
        if not self.players:
            return
        mine = set().union(*(p.mine for p in self.players.values()))
        own = {p.name for p in self.players.values() if p.own_name}
        for ghost in list(self.ghosts.values()):
            if ghost.done(now) or ghost.walk.number in mine or ghost.walk.name in own:
                self.dismiss(ghost.id)
            elif move := ghost.advance(now):
                self.tell(self.place(ghost.id, move))
        while len(self.ghosts) > self.room_for_ghosts():
            self.dismiss(min(self.ghosts))
        if self.town in WAVES:
            if not any(p.move for p in self.players.values()):
                return  # still in a scene: a wave would pass unseen
            self.begin_wave(now)
        if not self.next_ghost:
            self.next_ghost = now + GHOST_FIRST
        if len(self.ghosts) < self.room_for_ghosts() and now >= self.next_ghost:
            self.next_ghost = now + random.uniform(*(WAVE_NEXT if self.wave_left else GHOST_NEXT))
            here = {g.walk.number for g in self.ghosts.values()}
            known = self.known()
            twice = {w.number for w in shelf.walks if w.name in known}
            near = [self.wave] if self.wave_left and self.wave.move else self.players.values()
            beside = [(m[0], m[1], m[3]) for p in near if p.move and (m := MOVE.unpack_from(p.move))]
            found = shelf.pick(here | mine | twice, set(self.shown), beside, always=self.wave_left > 0)
            self.wave_left = max(0, self.wave_left - 1)
            if found:
                walk, begin = found
                ghost = Ghost(next(n for n in range(CAPACITY - 1, -1, -1) if n not in self.ghosts and n not in self.players), walk, now - begin)
                self.ghosts[ghost.id] = ghost
                self.shown.append(walk.number)
                self.tell(ghost.card())

    def begin_wave(self, now: float) -> None:
        """For whoever has just arrived, once they can walk about. The ghosts already there stay."""
        for player in self.players.values():
            if player.move and player.wave_due:
                player.wave_due = False
                self.wave, self.wave_left = player, self.room_for_ghosts() - len(self.ghosts)
                self.next_ghost = now

    def tick(self) -> None:
        moved = [p for p in self.players.values() if p.moved and p.move]
        if not moved:
            return
        for player in self.players.values():
            others = [p for p in moved if p is not player]
            if self.town == ROOM:
                for other in others:
                    player.send(self.place(other.id, other.move))
            elif others:
                player.send(bytes([S_STATE, len(others)]) + b"".join(bytes([p.id]) + p.move for p in others))
        for player in moved:
            player.moved = False


class Hub:
    def __init__(self, max_players: int = 200, per_address: int = 4, trust_proxy: bool = False, walks: str = "", keep_walks: int = KEEP, own_ghosts: bool = False, own_names: str = "", takes: str = "", scores: str = "", days: str = "", chests: str = ""):
        self.max_players = max_players
        self.per_address = per_address
        self.takes = takes
        self.stumbled = ""  # the last failure of a group
        self.scores = Scores(scores)
        self.days = Days(days)
        self.chests = Chests(chests)
        self.trust_proxy = trust_proxy
        self.shelves = {town: Shelf(os.path.join(walks, str(town)) if walks else "", keep_walks) for town in range(1, TOWNS + 1)}
        self.own_names = own_names.split()  # the SHA-256 of each key, in the order of the game's kOwnNames
        self.own_ghosts = own_ghosts  # to test alone: players meet their own ghosts too
        self.plazas: dict[tuple[int, int], Plaza] = {}  # by town and number
        self.addresses: Counter[str] = Counter()  # who is connected now, in memory only

    def whose(self, key: bytes) -> int:
        """The number of the name this key is for; 0 for none, and a wrong key is only a player like the rest."""
        digest = hashlib.sha256(key).hexdigest()
        return next((n for n, known in enumerate(self.own_names, 1) if key and hmac.compare_digest(digest, known)), 0)

    def online(self) -> int:
        return sum(len(p.players) for p in self.plazas.values())

    def groups(self, town: int) -> list[Plaza]:
        return sorted((p for p in self.plazas.values() if p.town == town), key=lambda p: p.number)

    def open(self, town: int) -> Plaza:
        number = next(n for n in range(1, len(self.plazas) + 2) if (town, n) not in self.plazas)
        return self.plazas.setdefault((town, number), Plaza(number, town))

    def join(self, player: Player, town: int) -> None:
        """The town's fullest group that is no crowd yet, so that few players still meet; a new one when there is none."""
        quiet = [p for p in self.groups(town) if len(p.players) < CROWD]
        player.plaza = max(quiet, key=lambda p: (len(p.players), -p.number)) if quiet else self.open(town)
        player.plaza.add(player, self.online() + 1)

    def leave(self, player: Player) -> None:
        plaza, player.plaza = player.plaza, None
        if plaza:
            plaza.remove(player)
            if not plaza.players:
                self.plazas.pop((plaza.town, plaza.number), None)

    def list_groups(self, player: Player) -> None:
        groups = self.groups(player.plaza.town)[:30]
        player.send(bytes([S_GROUPS, len(groups)]) + b"".join(bytes([min(p.number, 255), len(p.players)]) for p in groups))

    def go(self, player: Player, number: int) -> None:
        """To another group of the town, or with 0 to a new one. The list instead, when it is full or gone by now."""
        here = player.plaza
        there = self.plazas.get((here.town, number)) if number else None
        if number and (there is None or there is here or len(there.players) >= CAPACITY) or not number and len(here.players) == 1:
            return self.list_groups(player)
        there = there or self.open(here.town)
        self.leave(player)
        player.plaza = there
        there.add(player, self.online() + 1)

    def score(self, player: Player, device: bytes, points: int, now: float) -> None:
        """Points of a game just over, or 0 to ask for the list. What nobody can have reached in the time is only answered."""
        player.who = self.scores.whose(device, player.own_name)
        changed = player.name == player.wanted and self.scores.rename(player.who, player.name)
        if points and points % 10 == 0 and points <= HEAD_START + FASTEST * (now - player.came):
            changed = self.scores.add(player.who, player.name, player.look[-1], points) or changed
        for other in [p for plaza in self.groups(ROOM) for p in plaza.players.values()] if changed else [player]:
            other.send(bytes([S_SCORES]) + self.scores.pack(other.who))

    async def ticks(self) -> None:
        while True:
            await asyncio.sleep(TICK)
            for plaza in list(self.plazas.values()):
                try:
                    plaza.tick()
                    plaza.haunt(self.shelves[plaza.town], time.monotonic())
                except Exception as error:  # one group must not stop the others, nor itself for good
                    if self.stumbled != repr(error):  # once, not ten times a second
                        self.stumbled = repr(error)
                        print(f"a group failed: {error!r}", file=sys.stderr, flush=True)

    # ---- connections ----

    async def serve(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        address = ""
        try:
            async with asyncio.timeout(HELLO_SECONDS):
                method, path, headers = await self.read_request(reader)
            if self.trust_proxy:
                address = headers.get("x-forwarded-for", "").rpartition(",")[2].strip()[:64]
            address = address or writer.get_extra_info("peername")[0]
            if path == "/status" and method == "GET":
                self.answer(writer, "200 OK", {"online": self.online(), "plazas": len(self.plazas), "capacity": CAPACITY, "version": VERSION})
            elif path == "/hub" and method == "GET":
                await self.play(reader, writer, headers, address)
            else:
                self.answer(writer, "404 Not Found", {"error": "nothing here"})
        except (Bad, TimeoutError, ConnectionError, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
            pass  # gone, too slow, or not the game
        except Exception as error:  # one player must not end the hub for the rest
            print(f"failed: {error!r}", file=sys.stderr, flush=True)
        finally:
            writer.close()

    @staticmethod
    async def read_request(reader: asyncio.StreamReader) -> tuple[str, str, dict[str, str]]:
        head = (await reader.readuntil(b"\r\n\r\n")).decode("latin-1")
        first, *lines = head.split("\r\n")
        parts = first.split(" ")
        if len(parts) != 3:
            raise Bad("request")
        headers = {}
        for line in lines:
            name, colon, value = line.partition(":")
            if colon:
                headers[name.strip().lower()] = value.strip()
        return parts[0], parts[1], headers

    @staticmethod
    def answer(writer: asyncio.StreamWriter, status: str, fields: dict) -> None:
        body = json.dumps(fields).encode()
        writer.write(
            f"HTTP/1.1 {status}\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n".encode() + body
        )

    async def play(self, reader, writer, headers: dict[str, str], address: str) -> None:
        key = headers.get("sec-websocket-key", "")
        # A browser always names the page it comes from; the game has none. So a web page cannot use its visitors.
        if headers.get("upgrade", "").lower() != "websocket" or headers.get("sec-websocket-version") != "13" or not key or "origin" in headers:
            self.answer(writer, "400 Bad Request", {"error": "not the game"})
            return
        if self.addresses[address] >= self.per_address:
            self.answer(writer, "429 Too Many Requests", {"error": "too many connections"})
            return
        self.addresses[address] += 1
        player = None
        try:
            accept = base64.b64encode(hashlib.sha1(key.encode("latin-1") + GUID).digest()).decode()
            writer.write(f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n".encode())
            async with asyncio.timeout(HELLO_SECONDS):
                opcode, data = await read_frame(reader)
            if opcode == OP_BINARY and len(data) > 1 and data[0] in (C_FELL, C_CHESTS):
                return await self.dungeon(reader, writer, data[0], data[1:], address)
            if opcode != OP_BINARY or len(data) < 2 or data[0] != C_HELLO:
                raise Bad("hello")
            if data[1] != VERSION:
                return self.refuse(writer, REFUSED_VERSION)
            if len(data) < 3 or not 1 <= data[2] <= TOWNS:
                raise Bad("town")
            town = data[2]
            look, key, wanted = data[3 : 3 + LOOK.size], data[3 + LOOK.size :], b""
            if town == ROOM and len(key) in (2, KEY + 2):
                key, wanted = key[:-2], key[-2:]
                if wanted not in NAMES:
                    raise Bad("name")
            if len(key) not in (0, KEY):
                raise Bad("key")
            own_name = self.whose(key)
            player = Player(writer, allowed_look(check_look(look), own_name))
            player.own_name = own_name
            player.wanted = wanted
            if self.online() >= self.max_players:
                return self.refuse(writer, REFUSED_FULL)
            if self.takes and player.own_name:
                player.take = Take(self.takes, town, player.look)
            self.join(player, town)
            if not player.own_name:  # the maker of it all is not counted
                self.days.came(address, town, self.online())
            await self.listen(reader, writer, player)
        finally:
            if player:
                if player.plaza and not player.own_name:
                    self.days.went(time.monotonic() - player.came)
                self.leave(player)
                if player.take:
                    player.take.keep()
                if walk := player.recorder.finish(player.name, player.look):
                    self.shelves[town].add(walk, player.mine, {walk.name} if player.own_name else set())
            self.addresses[address] -= 1
            if self.addresses[address] <= 0:
                del self.addresses[address]

    async def dungeon(self, reader, writer, kind: int, data: bytes, address: str) -> None:
        """From a dungeon: one question in place of a hello, and one answer. The game ends the connection when it has it."""
        if data[0] != VERSION:
            return self.refuse(writer, REFUSED_VERSION)
        if kind == C_FELL:
            if len(data) not in (FELL.size, FELL.size + KEY):
                raise Bad("chest")
            _, dungeon, floor, number, item, rare = FELL.unpack_from(data)
            if not number or not self.chests.allowed(dungeon, floor, item, rare):
                raise Bad("chest")
            own_name = self.whose(data[FELL.size :])
            name = bytes([OWN_NAME, own_name]) if own_name else random.choice(NAMES)
            self.chests.leave(address, number, dungeon, floor, item, rare, name)
            answer = bytes([S_FELL])
        else:
            if len(data) < FLOOR.size or (len(data) - FLOOR.size) % 4:
                raise Bad("chests")
            _, dungeon, floor = FLOOR.unpack_from(data)
            known = {number for (number,) in struct.iter_unpack("<I", data[FLOOR.size :])}
            found = self.chests.find(dungeon, floor, known)
            answer = bytes([S_CHESTS, len(found)]) + b"".join(CHEST.pack(c["id"], c["item"], c["rare"], bytes.fromhex(c["name"])) for c in found)
        writer.write(frame(answer))
        async with asyncio.timeout(HELLO_SECONDS):
            await reader.read(1)  # its goodbye: closing first could take the answer from it

    @staticmethod
    def refuse(writer: asyncio.StreamWriter, why: int) -> None:
        writer.write(frame(bytes([S_REFUSED, why, VERSION])) + frame(b"", OP_CLOSE))

    async def listen(self, reader, writer, player: Player) -> None:
        allowance, last = BURST, time.monotonic()
        while True:
            async with asyncio.timeout(SILENT_SECONDS):
                opcode, data = await read_frame(reader)
            now = time.monotonic()
            allowance, last = min(BURST, allowance + (now - last) * RATE), now
            allowance -= 1
            if allowance < 0:
                raise Bad("too many messages")
            if opcode == OP_CLOSE:
                writer.write(frame(b"", OP_CLOSE))
                return
            if opcode == OP_PING:
                writer.write(frame(data, OP_PONG))
                continue
            if opcode == OP_PONG:
                continue
            if opcode != OP_BINARY or not data:
                raise Bad("message")
            kind, rest = data[0], data[1:]
            if kind == (C_SCENE if player.plaza.town == ROOM else C_MOVE):
                move = check_scene(rest) if kind == C_SCENE else check_move(rest)
                player.moved = player.moved or move != player.move
                player.move = move
                player.recorder.add(now, move)
                if player.take:
                    player.take.recorder.add(now, move)
            elif kind == C_EMOTE:
                if len(rest) != 1 or rest[0] >= EMOTES:
                    raise Bad("emote")
                if now >= player.next_emote:
                    player.next_emote = now + 1.0
                    player.plaza.tell(bytes([S_EMOTE, player.id, rest[0]]), but=player)
            elif kind == C_MINE:
                if len(rest) % 4:
                    raise Bad("mine")
                if not self.own_ghosts:
                    player.mine = {rest[i : i + 4] for i in range(0, len(rest), 4)}
            elif kind == C_GROUPS:
                self.list_groups(player)
            elif kind == C_GO:
                if len(rest) != 1:
                    raise Bad("group")
                if now >= player.next_go:
                    player.next_go = now + 1.0
                    self.go(player, rest[0])
            elif kind == C_SCORE and player.plaza.town == ROOM:
                if len(rest) != SCORE.size:
                    raise Bad("score")
                if now >= player.next_score:
                    player.next_score = now + 1.0
                    self.score(player, *SCORE.unpack(rest), now)
            elif kind == C_LOOK:
                look = allowed_look(check_look(rest), player.own_name)
                if look != player.look:
                    player.look = look
                    if player.take:
                        player.take.look(look)
                    player.plaza.tell(player.card(), but=player)
            else:
                raise Bad("message")


async def start(hub: Hub, host: str, port: int) -> asyncio.Server:
    server = await asyncio.start_server(hub.serve, host, port, limit=8192)
    server.ticker = asyncio.create_task(hub.ticks())  # kept: a task nobody holds can be collected
    return server


async def main() -> None:
    env = os.environ.get
    hub = Hub(int(env("HUB_MAX_PLAYERS", "200")), int(env("HUB_PER_ADDRESS", "4")), env("HUB_TRUST_PROXY") == "1",
              env("HUB_WALKS", ""), int(env("HUB_KEEP_WALKS", str(KEEP))), env("HUB_OWN_GHOSTS") == "1", env("HUB_OWN_NAMES", ""), env("HUB_TAKES", ""), env("HUB_SCORES", ""), env("HUB_DAYS", ""), env("HUB_CHESTS", ""))
    server = await start(hub, env("HUB_HOST", "127.0.0.1"), int(env("HUB_PORT", "18080")))
    print("hub on http://{}:{}".format(*server.sockets[0].getsockname()), flush=True)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
