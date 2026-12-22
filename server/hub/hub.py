#!/usr/bin/env python3
"""The Palm Brinks hub: passes players' positions to the others in the same plaza. Python 3.11+, standard library only.

One port, meant for the loopback behind a web server that adds TLS: a WebSocket at /hub for the game and GET /status with how
many are online. Nothing is stored, and nothing a player sends is passed on unchecked: a message has a fixed size and every
field a range. There is no text at all; names are two numbers the game turns into words. PROTOCOL.md has the messages.
"""

from __future__ import annotations

import asyncio
import base64
import hashlib
import json
import math
import os
import random
import struct
import sys
import time
from collections import Counter

VERSION = 1
CAPACITY = 8  # players in one plaza
TICK = 0.1  # seconds between states
HELLO_SECONDS = 5  # to say who you are after connecting
SILENT_SECONDS = 20  # without a message, then the player is gone
RATE, BURST = 25.0, 50.0  # messages a second, and how many at once
MAX_UNSENT = 64 * 1024  # bytes waiting for a slow player before they are dropped
MAX_COORDINATE = 50_000.0
ADJECTIVES, NOUNS = 32, 32  # the game's word lists for names
NAMES = [bytes([a, n]) for a in range(ADJECTIVES) for n in range(NOUNS)]
MOTIONS, EMOTES = 64, 16

# From the game.
C_HELLO, C_MOVE, C_EMOTE, C_LOOK = 1, 2, 3, 4
# To the game.
S_WELCOME, S_JOIN, S_LEAVE, S_STATE, S_EMOTE, S_REFUSED = 1, 2, 3, 4, 5, 6
REFUSED_VERSION, REFUSED_FULL = 1, 2
PLAYER, GHOST = 0, 1  # what a join is of
TEST_GHOSTS = int(os.environ.get("HUB_TEST_GHOSTS", "0"))  # this many players of a plaza are shown as ghosts, to look at

LOOK = struct.Struct("<B8H")  # character; armband, head, feet and clothes; the Ridepod's arm, body, pack and legs: item numbers
HELLO = struct.Struct("<B")  # version, before a look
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
    character, *items = LOOK.unpack(data)
    if character > 1 or any(item > 2000 for item in items):
        raise Bad("look")
    return data


def check_move(data: bytes) -> bytes:
    if len(data) != MOVE.size:
        raise Bad("move")
    place, x, y, z, _, motion, _ = MOVE.unpack(data)
    if not 0 <= place < 1000 or not all(math.isfinite(v) and abs(v) < MAX_COORDINATE for v in (x, y, z)) or motion >= MOTIONS:
        raise Bad("move")
    return data


class Player:
    def __init__(self, writer: asyncio.StreamWriter, look: bytes):
        self.writer = writer
        self.look = look
        self.id = 0
        self.name = b"\0\0"
        self.move: bytes | None = None
        self.moved = False
        self.next_emote = 0.0

    def send(self, payload: bytes) -> None:
        transport = self.writer.transport
        if transport.is_closing():
            return
        if transport.get_write_buffer_size() > MAX_UNSENT:
            transport.abort()  # too slow to keep up
            return
        self.writer.write(frame(payload))

    def card(self) -> bytes:
        return bytes([S_JOIN, self.id]) + self.name + bytes([GHOST if self.id < TEST_GHOSTS else PLAYER]) + self.look


class Plaza:
    def __init__(self, number: int):
        self.number = number
        self.players: dict[int, Player] = {}

    def tell(self, payload: bytes, but: Player | None = None) -> None:
        for player in self.players.values():
            if player is not but:
                player.send(payload)

    def add(self, player: Player, online: int) -> None:
        player.id = next(i for i in range(CAPACITY) if i not in self.players)
        taken = {p.name for p in self.players.values()}
        player.name = random.choice([n for n in NAMES if n not in taken])
        player.send(bytes([S_WELCOME, player.id]) + player.name + struct.pack("<BHH", CAPACITY, self.number, online))
        for other in self.players.values():
            player.send(other.card())
            if other.move:
                player.send(bytes([S_STATE, 1, other.id]) + other.move)
        self.tell(player.card())
        self.players[player.id] = player

    def remove(self, player: Player) -> None:
        if self.players.get(player.id) is player:
            del self.players[player.id]
            self.tell(bytes([S_LEAVE, player.id]))

    def tick(self) -> None:
        moved = [p for p in self.players.values() if p.moved and p.move]
        if not moved:
            return
        for player in self.players.values():
            others = [p for p in moved if p is not player]
            if others:
                player.send(bytes([S_STATE, len(others)]) + b"".join(bytes([p.id]) + p.move for p in others))
        for player in moved:
            player.moved = False


class Hub:
    def __init__(self, max_players: int = 200, per_address: int = 4, trust_proxy: bool = False):
        self.max_players = max_players
        self.per_address = per_address
        self.trust_proxy = trust_proxy
        self.plazas: dict[int, Plaza] = {}
        self.addresses: Counter[str] = Counter()  # who is connected now, in memory only

    def online(self) -> int:
        return sum(len(p.players) for p in self.plazas.values())

    def join(self, player: Player) -> Plaza:
        """The fullest plaza with room, so that few players still meet; a new one when all are full."""
        open_ones = [p for p in self.plazas.values() if len(p.players) < CAPACITY]
        if open_ones:
            plaza = max(open_ones, key=lambda p: (len(p.players), -p.number))
        else:
            plaza = Plaza(next(n for n in range(1, len(self.plazas) + 2) if n not in self.plazas))
            self.plazas[plaza.number] = plaza
        plaza.add(player, self.online() + 1)
        return plaza

    async def ticks(self) -> None:
        while True:
            await asyncio.sleep(TICK)
            for plaza in list(self.plazas.values()):
                plaza.tick()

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
        plaza = player = None
        try:
            accept = base64.b64encode(hashlib.sha1(key.encode("latin-1") + GUID).digest()).decode()
            writer.write(f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n".encode())
            async with asyncio.timeout(HELLO_SECONDS):
                opcode, data = await read_frame(reader)
            if opcode != OP_BINARY or len(data) < 2 or data[0] != C_HELLO:
                raise Bad("hello")
            if data[1] != VERSION:
                return self.refuse(writer, REFUSED_VERSION)
            player = Player(writer, check_look(data[2:]))
            if self.online() >= self.max_players:
                return self.refuse(writer, REFUSED_FULL)
            plaza = self.join(player)
            await self.listen(reader, writer, plaza, player)
        finally:
            if plaza and player:
                plaza.remove(player)
                if not plaza.players:
                    self.plazas.pop(plaza.number, None)
            self.addresses[address] -= 1
            if self.addresses[address] <= 0:
                del self.addresses[address]

    @staticmethod
    def refuse(writer: asyncio.StreamWriter, why: int) -> None:
        writer.write(frame(bytes([S_REFUSED, why, VERSION])) + frame(b"", OP_CLOSE))

    @staticmethod
    async def listen(reader, writer, plaza: Plaza, player: Player) -> None:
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
            if kind == C_MOVE:
                move = check_move(rest)
                player.moved = player.moved or move != player.move
                player.move = move
            elif kind == C_EMOTE:
                if len(rest) != 1 or rest[0] >= EMOTES:
                    raise Bad("emote")
                if now >= player.next_emote:
                    player.next_emote = now + 1.0
                    plaza.tell(bytes([S_EMOTE, player.id, rest[0]]), but=player)
            elif kind == C_LOOK:
                look = check_look(rest)
                if look != player.look:
                    player.look = look
                    plaza.tell(player.card(), but=player)
            else:
                raise Bad("message")


async def start(hub: Hub, host: str, port: int) -> asyncio.Server:
    server = await asyncio.start_server(hub.serve, host, port, limit=8192)
    server.ticker = asyncio.create_task(hub.ticks())  # kept: a task nobody holds can be collected
    return server


async def main() -> None:
    env = os.environ.get
    hub = Hub(int(env("HUB_MAX_PLAYERS", "200")), int(env("HUB_PER_ADDRESS", "4")), env("HUB_TRUST_PROXY") == "1")
    server = await start(hub, env("HUB_HOST", "127.0.0.1"), int(env("HUB_PORT", "18080")))
    print("hub on http://{}:{}".format(*server.sockets[0].getsockname()), flush=True)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
