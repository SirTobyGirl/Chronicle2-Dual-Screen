"""Chests that fallen adventurers leave in the dungeons: numbers, a made-up name and a day. Nothing of whose they were.

The number of a chest is the game's own, made at random, so a game knows its own chests and those it has opened, and says them when it asks.
"""

from __future__ import annotations

import hashlib
import json
import os
import random
import sys
import time
from pathlib import Path

KEEP = 30  # the newest of each floor
DAYS = 14
A_DAY = 10  # from one connection's address: more are not kept
SENT = 2  # a floor gets this many at most
DUNGEONS, FLOORS, ITEMS = 8, 64, 512  # numbers below these; whether an item may be in a chest is for the game that finds it to say


class Chests:
    def __init__(self, path: str = ""):
        self.path = Path(path) if path else None
        self.rows: list[dict] = []  # id, dungeon, floor, item, rare, name (hex), at (seconds); the oldest first
        self.day, self.key, self.left = 0, b"", {}  # how many each address left today, as a hash with a key of the day, in memory only
        if self.path and self.path.exists():
            try:
                self.rows = [self.checked(row) for row in json.loads(self.path.read_text())]
            except (OSError, ValueError, KeyError, TypeError) as error:
                print(f"the chests could not be read: {error}", file=sys.stderr, flush=True)
                self.path.replace(self.path.with_suffix(".damaged"))

    @staticmethod
    def allowed(dungeon: int, floor: int, item: int, rare: int) -> bool:
        return 0 <= dungeon < DUNGEONS and 0 <= floor < FLOORS and 0 < item < ITEMS and 0 <= rare < ITEMS

    @staticmethod
    def checked(row: dict) -> dict:
        if not Chests.allowed(row["dungeon"], row["floor"], row["item"], row["rare"]) or not 0 < row["id"] < 2**32 or len(bytes.fromhex(row["name"])) != 2 or row["at"] < 0:
            raise ValueError("a strange chest")
        return row

    def leave(self, address: str, number: int, dungeon: int, floor: int, item: int, rare: int, name: bytes) -> bool:
        now = time.time()
        if any(row["id"] == number for row in self.rows):
            return False  # said again after a lost answer
        if int(now // 86400) != self.day:
            self.day, self.key, self.left = int(now // 86400), os.urandom(16), {}
        who = hashlib.blake2b(address.encode(), key=self.key, digest_size=12).digest()
        if self.left.get(who, 0) >= A_DAY:
            return False
        self.left[who] = self.left.get(who, 0) + 1
        self.rows.append({"id": number, "dungeon": dungeon, "floor": floor, "item": item, "rare": rare, "name": name.hex(), "at": int(now)})
        here = [row for row in self.rows if (row["dungeon"], row["floor"]) == (dungeon, floor)]
        gone = {row["id"] for row in here[:-KEEP]}
        self.rows = [row for row in self.rows if row["id"] not in gone and now - row["at"] < DAYS * 86400]
        self.keep()
        return True

    def find(self, dungeon: int, floor: int, known: set[int]) -> list[dict]:
        oldest = time.time() - DAYS * 86400
        here = [row for row in self.rows if (row["dungeon"], row["floor"]) == (dungeon, floor) and row["id"] not in known and row["at"] > oldest]
        return random.sample(here, min(SENT, len(here)))

    def keep(self) -> None:
        if self.path:
            try:
                part = self.path.with_suffix(".part")
                part.write_text(json.dumps(self.rows))
                part.replace(self.path)
            except OSError as error:
                print(f"the chests were not kept: {error}", file=sys.stderr, flush=True)
