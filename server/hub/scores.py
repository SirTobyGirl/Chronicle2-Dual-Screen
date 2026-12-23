"""The waiting room's high scores: one a player, the best first. No address or account is in them."""

from __future__ import annotations

import hashlib
import json
import struct
import sys
from pathlib import Path

KEEP = 100
TOP = 10  # how many are sent
FASTEST = 2000.0  # points a second, more than the room's enemies can give (they come at two a second, for 800 at most)
HEAD_START = 2000.0  # and this for a game begun before the connection was there
ROW = struct.Struct("<2sBI")  # name, flair, score


class Scores:
    def __init__(self, path: str = ""):
        self.path = Path(path) if path else None
        self.rows: list[dict] = []  # who (a hash), name (hex), flair, score
        if self.path and self.path.exists():
            try:
                rows = json.loads(self.path.read_text())
                self.rows = [r for r in rows if len(bytes.fromhex(r["name"])) == 2 and 0 <= r["flair"] < 16 and 0 < r["score"] < 2**32 and isinstance(r["who"], str)]
            except (OSError, ValueError, KeyError, TypeError) as error:
                print(f"the scores could not be read: {error}", file=sys.stderr, flush=True)
                self.path.replace(self.path.with_suffix(".damaged"))

    @staticmethod
    def whose(device: bytes, own_name: int) -> str:
        """A device's own random number is not kept as it is; a name of someone's own is the same on all of theirs."""
        return f"own {own_name}" if own_name else hashlib.sha256(b"waiting room" + device).hexdigest()[:24]

    def add(self, who: str, name: bytes, flair: int, score: int) -> bool:
        """Whether the ones sent have changed."""
        before = self.rows[:TOP]
        old = next((r for r in self.rows if r["who"] == who), None)
        if old and old["score"] >= score:
            return False
        rows = [r for r in self.rows if r is not old]
        rows.append({"who": who, "name": name.hex(), "flair": flair, "score": score})
        rows.sort(key=lambda r: -r["score"])  # of two alike the earlier stays before
        self.rows = rows[:KEEP]
        self.keep()
        return self.rows[:TOP] != before

    def keep(self) -> None:
        if self.path:
            try:
                part = self.path.with_suffix(".part")
                part.write_text(json.dumps(self.rows))
                part.replace(self.path)
            except OSError as error:
                print(f"the scores were not kept: {error}", file=sys.stderr, flush=True)

    def rename(self, who: str, name: bytes) -> bool:
        """The name a player goes by now, for a score from before the game kept it. Whether there was something to change."""
        row = next((r for r in self.rows if r["who"] == who and r["name"] != name.hex()), None)
        if row:
            row["name"] = name.hex()
            self.keep()
        return bool(row)

    def pack(self, who: str) -> bytes:
        top = self.rows[:TOP]
        place = next((n for n, r in enumerate(self.rows, 1) if r["who"] == who), 0)
        mine = self.rows[place - 1]["score"] if place else 0
        return bytes([len(top)]) + b"".join(ROW.pack(bytes.fromhex(r["name"]), r["flair"], r["score"]) for r in top) + struct.pack("<HI", place, mine)
