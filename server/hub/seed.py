#!/usr/bin/env python3
"""Cuts long takes (HUB_TAKES) into the first ghosts of a town, each with a made-up name and clothes: so that nobody finds it empty
before players have come. They are ordinary walks, and give way to newer ones as those do.

    python3 seed.py --count 20 --out /var/lib/chronicle-hub TAKE.json ...

The hub reads its walks when it starts.
"""

from __future__ import annotations

import argparse
import json
import os
import random
from pathlib import Path

import hub
from ghosts import NEAREST, PLACE, SHORTEST, STEP_JUMP, Walk

LENGTH = 50.0, 130.0  # seconds of one ghost
FISHING = 16  # the first of the motions that only Max has
MAX = (0, (0,), (111, 112, 113), (117, 118, 119), (258, 259, 260))
MONICA = (1, (91,), (123, 124), (129, 130), (263, 264))
RIDEPODS = [(145, 135, 165, 155), (148, 137, 167, 156), (152, 140, 168, 163)]


def stretches(take: dict) -> list[tuple[bool, list[tuple[float, bytes]]]]:
    """The take in parts, on foot and riding: the two go at different speeds."""
    looks = [(at, bool(hub.LOOK.unpack(bytes.fromhex(look))[8])) for at, look in take["looks"]]
    parts: list[tuple[bool, list]] = []
    for at, move in take["steps"]:
        riding = [r for t, r in looks if t <= at][-1]
        if not parts or parts[-1][0] != riding:
            parts.append((riding, []))
        parts[-1][1].append((at, bytes.fromhex(move)))
    return parts


def walked(steps: list[tuple[float, bytes]]) -> float:
    total, last = 0.0, None
    for _, move in steps:
        place, *at = PLACE.unpack_from(move)
        if last and last[0] == place:
            step = sum((p - q) ** 2 for p, q in zip(last[1], at)) ** 0.5
            total += step if step < STEP_JUMP else 0.0
        last = place, at
    return total


def dressed(riding: bool, fishing: bool, dice: random.Random) -> bytes:
    chara, *wear = MAX if riding or fishing or dice.random() < 0.55 else MONICA
    return hub.LOOK.pack(chara, *(dice.choice(items) for items in wear), *(dice.choice(RIDEPODS) if riding else (0, 0, 0, 0)), 0)


def cut(paths: list[str], count: int, dice: random.Random) -> list[tuple[int, Walk]]:
    """Each walk with its town. One after another through the takes; again from other places when they are too short for all."""
    parts = []
    for path in paths:
        take = json.loads(Path(path).read_text())
        parts += [(take["town"], riding, steps) for riding, steps in stretches(take) if steps[-1][0] - steps[0][0] >= SHORTEST]
    names = dice.sample(hub.NAMES, count)
    walks: list[tuple[int, Walk]] = []
    for turn in range(40):
        for town, riding, steps in parts:
            at = steps[0][0] + (dice.uniform(0.0, LENGTH[0]) if turn else 0.0)
            while at < steps[-1][0] and len(walks) < count:
                end = at + dice.uniform(*LENGTH)
                piece = [(t - at, move) for t, move in steps if at <= t < end]
                at = end
                if not piece or piece[-1][0] - piece[0][0] < SHORTEST or walked(piece) < NEAREST:
                    continue
                piece = [(t - piece[0][0], move) for t, move in piece]
                fishing = any(hub.MOVE.unpack(move)[5] >= FISHING for _, move in piece)
                walks.append((town, Walk(os.urandom(4), names[len(walks)], dressed(riding, fishing, dice), piece)))
    return walks


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("takes", nargs="+")
    parser.add_argument("--count", type=int, default=20)
    parser.add_argument("--out", required=True, help="the hub's HUB_WALKS")
    args = parser.parse_args()
    for town, walk in cut(args.takes, args.count, random.Random()):
        folder = Path(args.out) / str(town)
        folder.mkdir(parents=True, exist_ok=True)
        (folder / f"{walk.number.hex()}.walk").write_bytes(walk.pack())
        print(f"town {town}: {walk.steps[-1][0]:.0f} s, {len(walk.steps)} steps, look {hub.LOOK.unpack(walk.look)}")


if __name__ == "__main__":
    main()
