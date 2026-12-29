"""Walks of players who have left, kept to be shown to someone who finds the town empty. No address or account is in them."""

from __future__ import annotations

import os
import random
import struct
import sys
from pathlib import Path

KEEP = 50  # the newest walks
LONGEST = 180.0  # seconds of one walk
PAUSE = 2.0  # a longer stand becomes this
SHORTEST = 20.0  # seconds, and
NEAREST = 400.0  # units walked: less is not worth showing
NEAR = 400.0  # units: a walk that comes this close to a player is seen
AHEAD = 8.0  # seconds before that it begins
STEP_JUMP = 200.0  # further between two moves is a door or a trick, not walking
MAGIC, LONG = b"PBG2", b"PBG3"  # LONG: moves of any length, from the waiting room
HEAD = struct.Struct("<4s4s2s18sH")  # magic, number, name, look, steps
STEP = struct.Struct("<H18s")  # milliseconds since the last one, a move
LONG_STEP = struct.Struct("<HB")  # milliseconds, the move's length, and then the move
PLACE = struct.Struct("<h3f")  # how a move begins


class Walk:
    def __init__(self, number: bytes, name: bytes, look: bytes, steps: list[tuple[float, bytes]]):
        self.number, self.name, self.look = number, name, look
        self.steps = steps  # when, in seconds from the start, and the move
        self.places = [(at, *PLACE.unpack_from(move)) for at, move in steps[::5]]

    def passes(self, map_no: int, x: float, z: float) -> float | None:
        """When to begin so as to come by this place soon, from some way off; None when it never does."""
        latest = self.steps[-1][0] - SHORTEST
        for at, there, a, _, c in self.places:
            if at > latest:
                break
            if there == map_no and (a - x) ** 2 + (c - z) ** 2 < NEAR**2:
                return max(at - AHEAD, 0.0)
        return None

    def pack(self) -> bytes:
        long = any(len(move) != 18 for _, move in self.steps)
        out, last = [HEAD.pack(LONG if long else MAGIC, self.number, self.name, self.look, len(self.steps))], 0
        for at, move in self.steps:
            now = round(at * 1000)
            wait = min(now - last, 65535)
            out.append(LONG_STEP.pack(wait, len(move)) + move if long else STEP.pack(wait, move))
            last = now
        return b"".join(out)

    @classmethod
    def unpack(cls, data: bytes) -> "Walk":
        magic, number, name, look, count = HEAD.unpack_from(data)
        if magic == LONG:
            steps, now, at = [], 0, HEAD.size
            for _ in range(count):
                wait, size = LONG_STEP.unpack_from(data, at)
                at += LONG_STEP.size + size
                now += wait
                steps.append((now / 1000, data[at - size : at]))
            if not steps or at != len(data) or min(len(m) for _, m in steps) < 18:
                raise ValueError("not a walk")
            return cls(number, name, look, steps)
        if magic != MAGIC or not count or len(data) != HEAD.size + count * STEP.size:
            raise ValueError("not a walk")
        steps, now = [], 0
        for wait, move in STEP.iter_unpack(data[HEAD.size :]):
            now += wait
            steps.append((now / 1000, move))
        return cls(number, name, look, steps)


class Recorder:
    """One player's walk while it happens."""

    def __init__(self, longest: float = LONGEST) -> None:
        self.longest = longest
        self.number = os.urandom(4)
        self.steps: list[tuple[float, bytes]] = []
        self.last = 0.0
        self.walked = 0.0

    def add(self, now: float, move: bytes) -> None:
        if not self.steps:
            self.steps.append((0.0, move))
        else:
            at, before = self.steps[-1]
            at += min(now - self.last, PAUSE)
            if move == before or at > self.longest:
                return  # the clock stands still too: a stand counts when it ends
            place, *a = PLACE.unpack_from(before)
            other, *b = PLACE.unpack_from(move)
            step = sum((p - q) ** 2 for p, q in zip(a, b)) ** 0.5
            if place == other and step < STEP_JUMP:
                self.walked += step
            self.steps.append((at, move))
        self.last = now

    def finish(self, name: bytes, look: bytes) -> Walk | None:
        if not self.steps or self.steps[-1][0] < SHORTEST or self.walked < NEAREST:
            return None
        return Walk(self.number, name, look, self.steps)


class Shelf:
    """The newest walks, in memory and, with a folder, on the disk too."""

    def __init__(self, folder: str = "", keep: int = KEEP):
        self.folder = Path(folder) if folder else None
        self.keep = keep
        self.walks: list[Walk] = []  # the oldest first
        if self.folder:
            self.folder.mkdir(parents=True, exist_ok=True)
            for path in sorted(self.folder.glob("*.walk"), key=lambda p: p.stat().st_mtime):
                try:
                    self.walks.append(Walk.unpack(path.read_bytes()))
                except (OSError, ValueError, struct.error):
                    print(f"left out a damaged walk: {path.name}", file=sys.stderr, flush=True)
            self.trim()

    def path(self, walk: Walk) -> Path:
        return self.folder / f"{walk.number.hex()}.walk"

    def drop(self, walk: Walk) -> None:
        self.walks.remove(walk)
        if self.folder:
            self.path(walk).unlink(missing_ok=True)

    def add(self, walk: Walk, instead: set[bytes] = frozenset(), names: set[bytes] = frozenset()) -> None:
        """Keeps a walk in place of its player's earlier ones: those with these numbers, or with a name of their own."""
        for old in [w for w in self.walks if w.number in instead or w.name in names]:
            self.drop(old)
        self.walks.append(walk)
        if self.folder:
            try:
                part = self.path(walk).with_suffix(".part")
                part.write_bytes(walk.pack())
                part.replace(self.path(walk))
            except OSError as error:
                print(f"a walk was not kept: {error}", file=sys.stderr, flush=True)
        self.trim()

    def trim(self) -> None:
        while len(self.walks) > self.keep:
            self.drop(self.walks[0])

    def pick(self, never: set[bytes], rather_not: set[bytes], beside: list[tuple[int, float, float]] = (), always: bool = False) -> tuple[Walk, float] | None:
        """A walk and where in it to begin. Most come by one of these places: a town is large, and seems empty with everyone elsewhere."""
        allowed = [w for w in self.walks if w.number not in never]
        fresh = [w for w in allowed if w.number not in rather_not]
        if beside and (always or random.random() < 0.75):
            place = random.choice(beside)
            for walks in (fresh, allowed):
                if near := [(w, at) for w in walks if (at := w.passes(*place)) is not None]:
                    return random.choice(near)
        return (random.choice(fresh or allowed), 0.0) if allowed else None
