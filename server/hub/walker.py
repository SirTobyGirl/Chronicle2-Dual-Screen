#!/usr/bin/env python3
"""Pretend players for the hub, to test with nobody else around.

    python3 walker.py                       one Monica walking a circle on this PC's hub
    python3 walker.py --players 7 --at 0 0 -157 --radius 80 --url wss://hub.example.org/hub
"""

from __future__ import annotations

import argparse
import asyncio
import base64
import math
import os
import random
import ssl
import struct
from urllib.parse import urlsplit

import hub

STAND, WALK, RUN = 0, 1, 2  # motion numbers (PROTOCOL.md)
ON_FOOT = (0, 0, 0, 0)
MONSTERS = [(1, 91, 123, 129, 263, monster, 0, 0, 0, 0) for monster in (52, 1, 150, 224, 44, 176, 220)]
FLOTSAM = (2, *[0] * 8, 1)
LOOKS = [
    (1, 91, 123, 129, 263, *ON_FOOT, 0),
    (0, 0, 111, 117, 258, 145, 135, 165, 155, 0),  # the first Ridepod, on legs
    (0, 0, 113, 119, 260, *ON_FOOT, 0),
    (0, 0, 112, 118, 259, 148, 137, 167, 156, 0),  # one on tracks
    (1, 91, 124, 130, 264, *ON_FOOT, 0),
    (0, 0, 111, 117, 258, 152, 140, 168, 163, 0),
    (0, 0, 113, 119, 260, *ON_FOOT, 0),
]


class Client:
    """The game's side of the connection."""

    def __init__(self, reader, writer):
        self.reader, self.writer = reader, writer

    @classmethod
    async def connect(cls, url: str, headers: dict[str, str] | None = None) -> "Client":
        parts = urlsplit(url)
        secure = parts.scheme == "wss"
        reader, writer = await asyncio.open_connection(parts.hostname, parts.port or (443 if secure else 80), ssl=ssl.create_default_context() if secure else None)
        key = base64.b64encode(os.urandom(16)).decode()
        extra = "".join(f"{k}: {v}\r\n" for k, v in (headers or {}).items())
        writer.write(
            f"GET {parts.path} HTTP/1.1\r\nHost: {parts.hostname}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n{extra}\r\n".encode()
        )
        head = await reader.readuntil(b"\r\n\r\n")
        if b" 101 " not in head.split(b"\r\n")[0]:
            writer.close()
            raise ConnectionError(head.split(b"\r\n")[0].decode())
        return cls(reader, writer)

    def send(self, payload: bytes, opcode: int = hub.OP_BINARY) -> None:
        if self.writer.transport.is_closing():
            raise ConnectionError("the hub is gone")
        mask = os.urandom(4)
        self.writer.write(struct.pack("!BB", 0x80 | opcode, 0x80 | len(payload)) + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(payload)))

    def hello(self, look=LOOKS[0], version: int = hub.VERSION, town: int = 1, key: bytes = b"") -> None:
        self.send(bytes([hub.C_HELLO, version, town]) + hub.LOOK.pack(*look) + key)

    def move(self, x: float, y: float, z: float, turn: float = 0.0, motion: int = STAND, place: int = 10) -> None:
        self.send(bytes([hub.C_MOVE]) + hub.MOVE.pack(place, x, y, z, int(turn / (2 * math.pi) * 65536) & 0xFFFF, motion, 0))

    async def receive(self) -> bytes:
        while True:
            first, size = await self.reader.readexactly(2)
            if size == 126:
                size = struct.unpack("!H", await self.reader.readexactly(2))[0]
            data = await self.reader.readexactly(size)
            if first & 0x0F == hub.OP_BINARY:
                return data
            if first & 0x0F == hub.OP_CLOSE:
                raise ConnectionError("closed")

    def close(self) -> None:
        self.writer.close()


async def walk(args, number: int) -> None:
    client = await Client.connect(args.url)
    looks = MONSTERS if args.monsters else LOOKS
    client.hello(FLOTSAM if args.flotsam and number == 0 else (*looks[2 if args.fish and number == 0 else number % len(looks)][:-1], number % 4), town=args.town,
                 key=bytes.fromhex(open(args.key_file).read()) if args.key_file and number == 0 else b"")

    async def listen():
        while True:
            data = await client.receive()
            if args.talk and data[0] != hub.S_STATE:
                print(f"walker {number}: {data.hex(' ')}", flush=True)

    listener = asyncio.create_task(listen())
    x0, y0, z0 = args.at
    speed = 5.0 * 30 * (1.6 if looks[number % len(looks)][-2] else 1.0)  # the town's running speed, units a second
    angle = 2 * math.pi * number / args.players
    if args.fish and number == 0:
        for motion, seconds in [(16, 2), (17, 2), (22, 1.5), (23, 5), (24, 1), (25, 1), (27, 2), (28, 2), (31, 1.5), (32, 2), (33, 4), (0, 3)] * 9:
            for _ in range(int(seconds * 10)):
                client.move(x0, y0, z0, 0.0, motion, args.map)
                await asyncio.sleep(0.1)
        return
    try:
        ends = asyncio.get_running_loop().time() + (args.seconds or math.inf)
        while not listener.done() and asyncio.get_running_loop().time() < ends:
            for _ in range(60):  # six seconds of running, then a rest
                angle += speed / args.radius / 10
                client.move(x0 + args.radius * math.sin(angle), y0, z0 + args.radius * math.cos(angle), angle + math.pi / 2, RUN, args.map)
                await asyncio.sleep(0.1)
            client.send(bytes([hub.C_EMOTE, random.randrange(12)]))
            for _ in range(20):
                client.move(x0 + args.radius * math.sin(angle), y0, z0 + args.radius * math.cos(angle), angle + math.pi / 2, STAND, args.map)
                await asyncio.sleep(0.1)
        if listener.done():
            listener.result()
    finally:
        listener.cancel()
        client.close()


async def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--url", default="ws://127.0.0.1:18080/hub")
    parser.add_argument("--players", type=int, default=1)
    parser.add_argument("--town", type=int, default=1, help="its number for the hub; --map is the game's")
    parser.add_argument("--map", type=int, default=10)
    parser.add_argument("--at", type=float, nargs=3, default=(0.0, 0.0, -157.5))
    parser.add_argument("--radius", type=float, default=80.0)
    parser.add_argument("--seconds", type=float, default=0.0, help="leave after this long, and so become ghosts")
    parser.add_argument("--flotsam", action="store_true", help="the first one is Flotsam")
    parser.add_argument("--monsters", action="store_true", help="all are Monica as a monster")
    parser.add_argument("--key-file", help="a file with the first one's online_key")
    parser.add_argument("--fish", action="store_true", help="the first one fishes where it stands")
    parser.add_argument("--talk", action="store_true", help="print what the hub says")
    args = parser.parse_args()
    await asyncio.gather(*(walk(args, n) for n in range(args.players)))


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
