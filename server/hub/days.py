"""How many played each day: totals in one small file, and nothing about anyone.

To count a player once a day, a hash of their address with a random key is remembered, in memory only and with a new key each day. So a
restart of the hub counts those who come back that day again: the players of such a day are at most that many.
"""

from __future__ import annotations

import hashlib
import json
import os
import sys
import time
from pathlib import Path

KEEP = 400  # days


class Days:
    def __init__(self, path: str = ""):
        self.path = Path(path) if path else None
        self.days: dict[str, dict] = {}
        self.day, self.key, self.seen = "", b"", set()
        if self.path and self.path.exists():
            try:
                self.days = {str(day): dict(counts) for day, counts in json.loads(self.path.read_text()).items()}
            except (OSError, ValueError, TypeError, AttributeError) as error:
                print(f"the daily counts could not be read: {error}", file=sys.stderr, flush=True)
                self.path.replace(self.path.with_suffix(".damaged"))

    def today(self) -> dict:
        day = time.strftime("%Y-%m-%d", time.gmtime())
        if day != self.day:
            self.day, self.key, self.seen = day, os.urandom(16), set()
        return self.days.setdefault(day, {"players": 0, "visits": 0, "most": 0, "minutes": 0, "places": {}})

    def came(self, address: str, place: int, online: int) -> None:
        counts = self.today()
        who = hashlib.blake2b(address.encode(), key=self.key, digest_size=12).digest()
        if who not in self.seen:
            self.seen.add(who)
            counts["players"] += 1
        counts["visits"] += 1
        counts["most"] = max(counts["most"], online)
        counts["places"][str(place)] = counts["places"].get(str(place), 0) + 1
        self.keep()

    def went(self, seconds: float) -> None:
        counts = self.today()
        counts["minutes"] = round(counts["minutes"] + seconds / 60, 1)
        self.keep()

    def keep(self) -> None:
        for old in sorted(self.days)[:-KEEP]:
            del self.days[old]
        if not self.path:
            return
        try:
            part = self.path.with_suffix(".part")
            part.write_text(json.dumps(self.days, indent=1))
            part.replace(self.path)
        except OSError as error:
            print(f"the daily counts were not kept: {error}", file=sys.stderr, flush=True)


def main() -> None:
    """Prints them: python3 days.py [FILE]"""
    places = ["", "Palm Brinks", "Jurak Mall", "Starlight Temple", "Luna Lab", "Gundorada Workshop", "Waiting Room", "Sindain", "Channel Entrance", "Circus Night"]
    for day, c in sorted(Days(sys.argv[1] if len(sys.argv) > 1 else "/var/lib/chronicle-hub/days.json").days.items()):
        where = ", ".join(f"{places[int(p)]} {n}" for p, n in sorted(c["places"].items()))
        print(f"{day}: {c['players']} players, {c['visits']} visits, {c['most']} at once, {c['minutes']:.0f} minutes ({where})")


if __name__ == "__main__":
    main()
