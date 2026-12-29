"""python3 -m unittest, in this folder."""

import asyncio
import hashlib
import json
import math
import random
import struct
import tempfile
import unittest
import urllib.request

import chests
import ghosts
import hub
import days
import scores
import seed
from walker import LOOKS, Client


class ChestsTest(unittest.TestCase):
    def test_kept_on_the_disk_by_floor_and_by_day(self):
        with tempfile.TemporaryDirectory() as folder:
            path = f"{folder}/chests.json"
            shelf = chests.Chests(path)
            for number in range(1, 41):
                self.assertTrue(shelf.leave(str(number), number, 0, 1, 270, 0, b"\1\2"))
            shelf.leave("x", 99, 0, 2, 270, 0, b"\1\2")
            again = chests.Chests(path)
            self.assertEqual([r["id"] for r in again.rows], [*range(11, 41), 99])
            for row in again.rows:
                row["at"] -= chests.DAYS * 86400
            self.assertEqual(again.find(0, 1, set()), [])

    def test_a_damaged_file_is_put_aside(self):
        with tempfile.TemporaryDirectory() as folder:
            path = f"{folder}/chests.json"
            with open(path, "w") as out:
                out.write('[{"id": 1}]')
            self.assertEqual(chests.Chests(path).rows, [])


class HubTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.hub = hub.Hub(max_players=30, per_address=100)
        self.server = await hub.start(self.hub, "127.0.0.1", 0)
        self.port = self.server.sockets[0].getsockname()[1]
        self.clients = []

    async def asyncTearDown(self):
        for client in self.clients:
            client.close()
        self.server.ticker.cancel()
        self.server.close()
        await asyncio.sleep(0)

    async def connect(self, **headers) -> Client:
        client = await Client.connect(f"ws://127.0.0.1:{self.port}/hub", headers)
        self.clients.append(client)
        return client

    async def join(self, look=LOOKS[0], town: int = 1) -> tuple[Client, bytes]:
        client = await self.connect()
        client.hello(look, town=town)
        return client, await self.next(client)

    async def next(self, client: Client, kind: int | None = None) -> bytes:
        async with asyncio.timeout(3):
            while True:
                data = await client.receive()
                if kind is None or data[0] == kind:
                    return data

    async def gone(self, client: Client):
        with self.assertRaises((ConnectionError, asyncio.IncompleteReadError)):
            async with asyncio.timeout(3):
                while True:
                    await client.receive()

    async def ask(self, payload: bytes) -> bytes:
        client = await self.connect()
        client.send(payload)
        answer = await self.next(client)
        client.close()
        return answer

    @staticmethod
    def fell(number: int, dungeon: int = 1, floor: int = 3, item: int = 270, rare: int = 0, key: bytes = b"") -> bytes:
        return bytes([hub.C_FELL]) + hub.FELL.pack(hub.VERSION, dungeon, floor, number, item, rare) + key

    async def chests(self, dungeon: int = 1, floor: int = 3, known=()) -> list[tuple]:
        answer = await self.ask(bytes([hub.C_CHESTS]) + hub.FLOOR.pack(hub.VERSION, dungeon, floor) + b"".join(struct.pack("<I", k) for k in known))
        self.assertEqual(answer[0], hub.S_CHESTS)
        self.assertEqual(len(answer), 2 + answer[1] * hub.CHEST.size)
        return list(hub.CHEST.iter_unpack(answer[2:]))

    async def test_a_chest_is_left_and_found(self):
        self.assertEqual(await self.ask(self.fell(7, rare=40)), bytes([hub.S_FELL]))
        await self.ask(self.fell(7))  # the same again is one chest
        found = await self.chests()
        self.assertEqual([c[:3] for c in found], [(7, 270, 40)])
        self.assertIn(found[0][3], hub.NAMES)
        self.assertEqual(await self.chests(floor=4), [])
        self.assertEqual(await self.chests(known=[7]), [])

    async def test_two_chests_at_most_and_a_limit_a_day(self):
        for number in range(1, 15):
            await self.ask(self.fell(number))
        self.assertEqual(len(self.hub.chests.rows), chests.A_DAY)
        self.assertEqual(len(await self.chests(known=range(1, 4))), 2)

    async def test_a_chest_in_a_name_of_ones_own(self):
        key = b"k" * hub.KEY
        self.hub.own_names = [hashlib.sha256(key).hexdigest()]
        await self.ask(self.fell(9, key=key))
        self.assertEqual((await self.chests())[0][3], bytes([hub.OWN_NAME, 1]))

    async def test_strange_chests_end_the_connection(self):
        for bad in (self.fell(0), self.fell(1, item=0), self.fell(1, item=600), self.fell(1, dungeon=9), self.fell(1)[:-1], bytes([hub.C_CHESTS, hub.VERSION, 1])):
            client = await self.connect()
            client.send(bad)
            await self.gone(client)
        self.assertEqual(self.hub.chests.rows, [])

    async def test_two_players_meet_move_and_part(self):
        a, welcome = await self.join(LOOKS[0])
        self.assertEqual(welcome[:2], bytes([hub.S_WELCOME, 0]))
        a.move(1.0, 2.0, 3.0)
        await asyncio.sleep(0.05)
        b, welcome = await self.join(LOOKS[1])
        self.assertEqual(welcome[1], 1)
        card = await self.next(b)  # the one already there, with where they stand
        self.assertEqual((card[0], card[1], card[5:]), (hub.S_JOIN, 0, hub.LOOK.pack(*LOOKS[0])))
        state = await self.next(b)
        self.assertEqual(hub.MOVE.unpack(state[3:])[1:4], (1.0, 2.0, 3.0))
        self.assertEqual((await self.next(a, hub.S_JOIN))[5:], hub.LOOK.pack(*LOOKS[1]))
        b.move(-5.0, 0.0, 9.5, turn=math.pi, motion=2)
        state = await self.next(a, hub.S_STATE)
        self.assertEqual(state[:3], bytes([hub.S_STATE, 1, 1]))
        self.assertEqual(hub.MOVE.unpack(state[3:]), (10, -5.0, 0.0, 9.5, 32768, 2, 0))
        b.send(bytes([hub.C_EMOTE, 3]))
        self.assertEqual(await self.next(a, hub.S_EMOTE), bytes([hub.S_EMOTE, 1, 3]))
        b.close()
        self.assertEqual(await self.next(a, hub.S_LEAVE), bytes([hub.S_LEAVE, 1]))

    async def test_nobody_hears_themselves_and_standing_still_is_quiet(self):
        a, _ = await self.join()
        for _ in range(5):
            a.move(1.0, 0.0, 0.0)
        with self.assertRaises(TimeoutError):
            async with asyncio.timeout(0.4):
                await a.receive()

    async def test_groups_fill_to_a_crowd_and_friends_get_the_rest(self):
        players = [await self.join() for _ in range(hub.CROWD + 1)]
        self.assertEqual([len(p.players) for p in self.hub.groups(1)], [hub.CROWD, 1])
        self.assertEqual(len({w[2:4] for _, w in players[: hub.CROWD]}), hub.CROWD)  # no two names alike
        last = players[-1][0]
        last.send(bytes([hub.C_GROUPS]))
        self.assertEqual(await self.next(last, hub.S_GROUPS), bytes([hub.S_GROUPS, 2, 1, hub.CROWD, 2, 1]))
        last.send(bytes([hub.C_GO, 1]))  # to the crowd, on purpose
        self.assertEqual((await self.next(last, hub.S_WELCOME))[5:7], b"\1\0")
        self.assertEqual([len(p.players) for p in self.hub.groups(1)], [hub.CROWD + 1])
        cards = [await self.next(last, hub.S_JOIN) for _ in range(hub.CROWD)]
        self.assertEqual(len({c[1] for c in cards}), hub.CROWD)

    async def test_a_full_group_and_none_at_all_refuse(self):
        first = [await self.join() for _ in range(hub.CROWD)]
        for _ in range(hub.CAPACITY - hub.CROWD):
            client, _ = await self.join()
            client.send(bytes([hub.C_GO, 1]))
            await self.next(client, hub.S_WELCOME)
        client, _ = await self.join()
        for wish in (1, 9):
            client.send(bytes([hub.C_GO, wish]))
            self.assertEqual(await self.next(client, hub.S_GROUPS), bytes([hub.S_GROUPS, 2, 1, hub.CAPACITY, 2, 1]))
            await asyncio.sleep(1.05)
        first[0][0].send(bytes([hub.C_GO, 0]))  # a new one, away from the rest
        self.assertEqual((await self.next(first[0][0], hub.S_WELCOME))[5:7], b"\3\0")

    def a_score(self, points: int, device: bytes = b"12345678") -> bytes:
        return bytes([hub.C_SCORE]) + hub.SCORE.pack(device, points)

    async def test_scores_are_kept_told_and_doubted(self):
        a, welcome = await self.join(town=hub.ROOM)
        b, _ = await self.join(town=hub.ROOM)
        a.send(self.a_score(0))  # only asks
        self.assertEqual(await self.next(a, hub.S_SCORES), bytes([hub.S_SCORES, 0]) + bytes(6))
        await asyncio.sleep(1.05)
        a.send(self.a_score(1500))
        row = scores.ROW.pack(welcome[2:4], LOOKS[0][-1], 1500)
        self.assertEqual(await self.next(a, hub.S_SCORES), bytes([hub.S_SCORES, 1]) + row + struct.pack("<HI", 1, 1500))
        self.assertEqual(await self.next(b, hub.S_SCORES), bytes([hub.S_SCORES, 1]) + row + bytes(6))  # told too, without a place
        for points in (4_000_000_000, 1505, 900):  # impossible, no multiple of ten, less than before
            await asyncio.sleep(1.05)
            a.send(self.a_score(points))
            self.assertEqual((await self.next(a, hub.S_SCORES))[-4:], struct.pack("<I", 1500))
        b.send(self.a_score(10)[:-1])
        await self.gone(b)

    def a_scene(self, x: float = 1.0, enemies: int = 2) -> bytes:
        return hub.MOVE.pack(900, x, 0.0, 2.0, 0, 20, 7) + hub.FIGHT.pack(1200, 40, enemies) + bytes(range(4 * enemies))

    async def test_a_neighbours_fight_is_seen(self):
        a, _ = await self.join(town=hub.ROOM)
        b, _ = await self.join(town=hub.ROOM)
        a.send(bytes([hub.C_SCENE]) + self.a_scene())
        self.assertEqual(await self.next(b, hub.S_SCENE), bytes([hub.S_SCENE, 0]) + self.a_scene())
        c, _ = await self.join(town=hub.ROOM)  # and by who comes later
        self.assertEqual(await self.next(c, hub.S_SCENE), bytes([hub.S_SCENE, 0]) + self.a_scene())
        for wrong in (self.a_scene()[:-1], self.a_scene(enemies=17), self.a_scene(math.nan), b""):
            d, _ = await self.join(town=hub.ROOM)
            d.send(bytes([hub.C_SCENE]) + wrong)
            await self.gone(d)
        town, _ = await self.join(town=1)
        town.send(bytes([hub.C_SCENE]) + self.a_scene())
        await self.gone(town)

    async def test_ghosts_only_in_the_rooms_next_door(self):
        self.hurry()
        for n in range(6):
            walk = ghosts.Walk(bytes([n] * 4), b"\1\2", hub.LOOK.pack(*LOOKS[0]), [(i / 10, self.a_scene(i % 50, i % 5)) for i in range(400)])
            again = ghosts.Walk.unpack(walk.pack())
            self.assertEqual((again.steps, again.number), (walk.steps, walk.number))
            self.hub.shelves[hub.ROOM].add(walk)
        a, _ = await self.join(town=hub.ROOM)
        a.send(bytes([hub.C_SCENE]) + self.a_scene())  # ghosts are picked by where the players are
        await asyncio.sleep(1.2)
        plaza = self.hub.groups(hub.ROOM)[0]
        self.assertEqual(len(plaza.ghosts), 2)
        self.assertEqual((await self.next(a, hub.S_SCENE))[1] >= 6, True)
        for left in (1, 0, 0):
            await self.join(town=hub.ROOM)
            await asyncio.sleep(0.4)
            self.assertEqual(len(plaza.ghosts), left)
        b, _ = await self.join(town=hub.ROOM)  # and with all that the fights go on
        for x in range(5):
            a.send(bytes([hub.C_SCENE]) + self.a_scene(x + 10.0))
            while (scene := await self.next(b, hub.S_SCENE))[1] != 0 or hub.MOVE.unpack_from(scene, 2)[1] != x + 10.0:
                pass
        self.assertEqual(self.hub.stumbled, "")

    async def test_a_failing_group_does_not_stop_the_rest(self):
        a, _ = await self.join(town=1)
        b, _ = await self.join(town=1)
        c, _ = await self.join(town=2)
        self.hub.groups(2)[0].haunt = None  # cannot be called
        await asyncio.sleep(0.3)
        a.move(1, 2, 3)
        await self.next(b, hub.S_STATE)
        self.assertIn("NoneType", self.hub.stumbled)

    async def test_a_name_stays_in_the_waiting_room(self):
        async def join(wanted: bytes, town: int = hub.ROOM):
            client = await self.connect()
            client.send(bytes([hub.C_HELLO, hub.VERSION, town]) + hub.LOOK.pack(*LOOKS[0]) + wanted)
            return client, await self.next(client)
        a, welcome = await self.join(town=hub.ROOM)
        a.send(self.a_score(1500))
        await self.next(a, hub.S_SCORES)
        a.close()
        b, welcome = await join(b"\7\11")
        self.assertEqual(welcome[2:4], b"\7\11")
        b.send(self.a_score(0))  # the same device: the table calls them by the name they keep
        self.assertEqual((await self.next(b, hub.S_SCORES))[2:4], b"\7\11")
        _, welcome = await join(b"\7\11")
        self.assertNotEqual(welcome[2:4], b"\7\11")  # somebody has it
        for wrong, town in ((bytes([hub.OWN_NAME, 1]), hub.ROOM), (b"\7\40", hub.ROOM), (b"\7\11", 1)):
            client = await self.connect()
            client.send(bytes([hub.C_HELLO, hub.VERSION, town]) + hub.LOOK.pack(*LOOKS[0]) + wrong)
            await self.gone(client)

    async def test_scores_are_the_waiting_rooms_only(self):
        a, _ = await self.join(town=1)
        a.send(self.a_score(100))
        await self.gone(a)

    async def test_the_days_are_counted_without_anyones_address(self):
        path = self.enterContext(tempfile.TemporaryDirectory()) + "/days.json"
        self.hub.days = days.Days(path)
        self.hub.own_names = [hashlib.sha256(bytes(16)).hexdigest()]
        a, _ = await self.join()
        await self.join(town=hub.ROOM)
        own = await self.connect()
        own.hello(LOOKS[0], key=bytes(16))
        await self.next(own)
        a.close()
        await asyncio.sleep(0.1)
        with open(path) as kept:
            text = kept.read()
        (counts,) = json.loads(text).values()
        self.assertEqual((counts["players"], counts["visits"], counts["most"], counts["places"]), (1, 2, 2, {"1": 1, str(hub.ROOM): 1}))
        self.assertNotIn("127.0.0.1", text)
        again = days.Days(path)
        again.came("10.0.0.1", 1, 1)
        self.assertEqual(again.today()["visits"], 3)

    def test_the_score_table(self):
        with tempfile.TemporaryDirectory() as folder:
            path = f"{folder}/scores.json"
            table = scores.Scores(path)
            for n in range(scores.KEEP + 20):
                table.add(table.whose(bytes([n] * 8), 0), bytes([n % 32, 1]), 0, 10 * (n + 1))
            self.assertEqual(len(table.rows), scores.KEEP)
            me = table.whose(b"whatever", 1)
            self.assertTrue(table.add(me, bytes([hub.OWN_NAME, 1]), 4, 5000))
            self.assertFalse(table.add(table.whose(b"another.", 1), bytes([hub.OWN_NAME, 1]), 4, 4000))  # the same person's
            again = scores.Scores(path)
            self.assertEqual(again.pack(me), table.pack(me))
            self.assertEqual(again.pack(me)[0], scores.TOP)
            self.assertNotIn(b"whatever".hex(), open(path).read())
            with open(path, "w") as out:
                out.write("[{]")
            self.assertEqual(scores.Scores(path).rows, [])

    async def test_a_wave_meets_whoever_arrives_in_the_opening(self):
        town, place = hub.WAVES[0], 22
        for i in range(10):
            steps = [(t / 10, hub.MOVE.pack(place, t * 15.0, 0.0, i * 10.0, 0, 2, 0)) for t in range(400)]
            self.hub.shelves[town].add(ghosts.Walk(bytes([i, 0, 0, 1]), hub.NAMES[i], hub.LOOK.pack(*LOOKS[0]), steps))
        a, _ = await self.join(town=town)
        with self.assertRaises(TimeoutError):  # in a scene: nobody yet
            async with asyncio.timeout(1.0):
                await a.receive()
        a.move(3000.0, 0.0, 0.0, place=place)
        began = asyncio.get_running_loop().time()
        for _ in range(hub.CAPACITY - 1):
            self.assertEqual((await self.next(a, hub.S_JOIN))[4], hub.GHOST)
        self.assertLess(asyncio.get_running_loop().time() - began, hub.WAVE_NEXT[1] * (hub.CAPACITY - 1) + 1)
        await asyncio.sleep(0.3)  # the last one's first step
        plaza = self.hub.groups(town)[0]
        for ghost in plaza.ghosts.values():  # near, and on their way here
            self.assertLess(abs(hub.MOVE.unpack(ghost.move)[1] - 3000.0), 2500.0)
        self.assertEqual(plaza.wave_left, 0)
        b, _ = await self.join(town=town)  # takes a ghost's place, and the others stay
        b.move(3000.0, 0.0, 0.0, place=place)
        await asyncio.sleep(0.5)
        self.assertEqual((len(plaza.players), len(plaza.ghosts)), (2, hub.CAPACITY - 2))

    async def test_towns_are_apart(self):
        self.hurry()
        self.hub.shelves[1].add(self.a_walk())
        a, _ = await self.join(town=2)
        b, _ = await self.join(town=3)
        self.assertEqual(sorted(p.town for p in self.hub.plazas.values()), [2, 3])
        b.move(1, 0, 0)
        with self.assertRaises(TimeoutError):  # neither the other player nor another town's ghost
            async with asyncio.timeout(0.5):
                await a.receive()
        for town in (0, hub.TOWNS + 1):
            bad = await self.connect()
            bad.hello(town=town)
            await self.gone(bad)

    async def test_a_name_of_ones_own_needs_its_key(self):
        key = bytes(range(16))
        self.hub.own_names = [hub.hashlib.sha256(key).hexdigest()]
        names = []
        for given in (key, bytes(16), b""):
            client = await self.connect()
            client.send(bytes([hub.C_HELLO, hub.VERSION, 1]) + hub.LOOK.pack(*LOOKS[0]) + given)
            names.append((await self.next(client))[2:4])
        self.assertEqual(names[0], bytes([hub.OWN_NAME, 1]))
        self.assertTrue(all(name[0] < 32 for name in names[1:]))
        bad = await self.connect()
        bad.send(bytes([hub.C_HELLO, hub.VERSION, 1]) + hub.LOOK.pack(*LOOKS[0]) + b"short")
        await self.gone(bad)

    async def test_flotsam_is_kept_for_his_key(self):
        key, flotsam = bytes(range(16)), hub.LOOK.pack(2, *[0] * 8, 1)
        self.hub.own_names = [hub.hashlib.sha256(key).hexdigest()]
        watcher, _ = await self.join()
        for given, seen in ((key, 2), (bytes(16), 0), (b"", 0)):
            client = await self.connect()
            client.send(bytes([hub.C_HELLO, hub.VERSION, 1]) + flotsam + given)
            self.assertEqual((await self.next(watcher, hub.S_JOIN))[5], seen)
            client.send(bytes([hub.C_LOOK]) + hub.LOOK.pack(*LOOKS[0]))  # and by a change of looks
            self.assertEqual((await self.next(watcher, hub.S_JOIN))[5], LOOKS[0][0])
            client.send(bytes([hub.C_LOOK]) + flotsam)
            self.assertEqual((await self.next(watcher, hub.S_JOIN))[5], seen)

    async def test_an_empty_plaza_goes(self):
        a, _ = await self.join()
        a.close()
        await asyncio.sleep(0.1)
        self.assertEqual((self.hub.plazas, dict(self.hub.addresses)), ({}, {}))

    async def test_bad_messages_end_only_that_player(self):
        good, _ = await self.join()
        nan = hub.MOVE.pack(10, math.nan, 0, 0, 0, 0, 0)
        far = hub.MOVE.pack(10, 1e9, 0, 0, 0, 0, 0)
        for message in (b"", b"\x63", b"\x02", bytes([2]) + nan, bytes([2]) + far, bytes([2]) + hub.MOVE.pack(-1, 0, 0, 0, 0, 0, 0),
                        bytes([2]) + hub.MOVE.pack(10, 0, 0, 0, 0, 200, 0), bytes([3, 99]), bytes([4]) + hub.LOOK.pack(7, *[0] * 9)):
            with self.subTest(message):
                bad, _ = await self.join()
                bad.send(message)
                await self.gone(bad)
        bad, _ = await self.join()
        bad.send(b"hello", hub.OP_TEXT)
        await self.gone(bad)
        good.move(0, 0, 0)
        other, _ = await self.join()
        self.assertEqual((await self.next(other))[0], hub.S_JOIN)

    async def test_a_flood_is_cut_off(self):
        a, _ = await self.join()
        for n in range(200):
            a.move(float(n), 0, 0)
        await self.gone(a)

    async def test_refusals(self):
        old = await self.connect()
        old.hello(version=99)
        self.assertEqual(await self.next(old), bytes([hub.S_REFUSED, hub.REFUSED_VERSION, hub.VERSION]))
        self.hub.max_players = 0
        self.assertEqual((await self.join())[1][:2], bytes([hub.S_REFUSED, hub.REFUSED_FULL]))
        with self.assertRaises(ConnectionError):
            await self.connect(Origin="https://example.org")  # a web page
        self.hub.per_address = 0
        with self.assertRaises(ConnectionError):
            await self.connect()

    async def test_status_and_nothing_else(self):
        await self.join()
        fetch = lambda path: urllib.request.urlopen(f"http://127.0.0.1:{self.port}{path}", timeout=3).read()
        self.assertEqual(json.loads(await asyncio.to_thread(fetch, "/status")), {"online": 1, "plazas": 1, "capacity": 8, "version": 1})
        with self.assertRaises(urllib.error.HTTPError):
            await asyncio.to_thread(fetch, "/")

    async def test_the_silent_are_let_go(self):
        hub.SILENT_SECONDS, before = 0.3, hub.SILENT_SECONDS
        self.addCleanup(setattr, hub, "SILENT_SECONDS", before)
        a, _ = await self.join()
        await self.gone(a)

    @staticmethod
    def a_walk(number: bytes = b"walk", seconds: float = 25.0) -> ghosts.Walk:
        recorder = ghosts.Recorder()
        recorder.number = number
        for n in range(int(seconds * 10) + 1):
            recorder.add(100.0 + n / 10, hub.MOVE.pack(10, n * 5.0, 0, 0, 0, 2, 0))
        return recorder.finish(b"\1\2", hub.LOOK.pack(*LOOKS[0]))

    def hurry(self):
        for name, value in {"GHOST_FIRST": 0.1, "GHOST_NEXT": (0.1, 0.1)}.items():
            self.addCleanup(setattr, hub, name, getattr(hub, name))
            setattr(hub, name, value)

    async def test_a_new_walk_takes_the_place_of_the_players_last(self):
        shelf = hub.Shelf(self.enterContext(tempfile.TemporaryDirectory()))
        for number in (b"old1", b"old2", b"else"):
            shelf.add(self.a_walk(number))
        shelf.add(self.a_walk(b"new1"), {b"old1", b"old2", b"gone"})
        self.assertEqual([w.number for w in shelf.walks], [b"else", b"new1"])
        self.assertEqual({p.stem for p in shelf.folder.glob("*.walk")}, {b"else".hex(), b"new1".hex()})
        for number in (b"own1", b"own2"):
            walk = self.a_walk(number)
            walk.name = bytes([hub.OWN_NAME, 1])
            shelf.add(walk, set(), {walk.name})
        self.assertEqual([w.number for w in shelf.walks], [b"else", b"new1", b"own2"])

    async def test_most_ghosts_come_by_a_player(self):
        steps = [(i / 10, hub.MOVE.pack(10, i * 8.0, 0.0, 0.0, 0, 2, 0)) for i in range(1000)]  # in a line, 80 units a second
        walk = ghosts.Walk(b"line", b"\0\0", hub.LOOK.pack(*LOOKS[0]), steps)
        self.assertAlmostEqual(walk.passes(10, 4000.0, 0.0), 37.5, delta=1.0)  # 400 short of it at 45 seconds, 8 before that
        self.assertEqual(walk.passes(10, 100.0, 0.0), 0.0)
        self.assertIsNone(walk.passes(10, 4000.0, 900.0))
        self.assertIsNone(walk.passes(11, 4000.0, 0.0))
        self.assertIsNone(walk.passes(10, 8000.0, 0.0))  # too near its end
        shelf = hub.Shelf()
        shelf.add(walk)
        shelf.add(self.a_walk(b"else"))
        found = [shelf.pick(set(), set(), [(10, 4000.0, 0.0)]) for _ in range(300)]
        self.assertGreater(sum(w is walk and at > 30 for w, at in found), 180)
        self.assertGreater(sum(w is not walk for w, _ in found), 10)

    async def test_first_ghosts_from_one_long_take(self):
        folder = self.enterContext(tempfile.TemporaryDirectory())
        rides = (0, 0, 111, 117, 258, 145, 135, 165, 155, 0)
        take = hub.Take(folder, 1, hub.LOOK.pack(*LOOKS[2]))
        for i in range(6000):  # ten minutes, the last three in a Ridepod
            if i == 4200:
                take.look(hub.LOOK.pack(*rides))
            take.recorder.add(i / 10, hub.MOVE.pack(1, math.cos(i / 50) * 300, 0.0, math.sin(i / 50) * 300, 0, 2, 0))
        take.keep()
        walks = [w for _, w in seed.cut([str(p) for p in seed.Path(folder).glob("*.json")], 20, random.Random(1))]
        self.assertEqual(len(walks), 20)
        self.assertEqual((len({w.name for w in walks}), len({w.number for w in walks})), (20, 20))
        for walk in walks:
            again = ghosts.Walk.unpack(walk.pack())
            self.assertGreaterEqual(again.steps[-1][0], ghosts.SHORTEST)
            self.assertLessEqual(again.steps[-1][0], ghosts.LONGEST)
            self.assertLess(walk.name[0], hub.OWN_NAME)
            hub.check_look(walk.look)
            self.assertNotEqual(walk.look[0], 2)
        self.assertTrue(any(hub.LOOK.unpack(w.look)[8] for w in walks))

    async def test_one_ghost_of_a_known_name_at_a_time(self):
        self.hurry()
        for number in range(6):
            walk = self.a_walk(bytes([number]) * 4)
            walk.name = bytes([hub.OWN_NAME, 1])
            self.hub.shelves[1].add(walk)
        self.hub.shelves[1].add(self.a_walk(b"else"))
        a, _ = await self.join()
        cards = [await self.next(a, hub.S_JOIN) for _ in range(2)]
        self.assertEqual(sum(c[2] == hub.OWN_NAME for c in cards), 1)
        await asyncio.sleep(0.5)
        plaza = self.hub.plazas[1, 1]
        self.assertEqual(sum(g.walk.name[0] == hub.OWN_NAME for g in plaza.ghosts.values()), 1)
        player = next(iter(plaza.players.values()))
        player.name, player.own_name = bytes([hub.OWN_NAME, 1]), 1  # the one it is of
        await asyncio.sleep(0.5)
        self.assertEqual([g.walk.number for g in plaza.ghosts.values()], [b"else"])

    async def test_ghosts_fill_the_places_players_leave(self):
        self.hurry()
        for number in range(20):
            self.hub.shelves[1].add(self.a_walk(bytes([number]) * 4))
        a, _ = await self.join()
        ghosts_met = [await self.next(a, hub.S_JOIN) for _ in range(hub.CAPACITY - 1)]
        self.assertEqual({c[4] for c in ghosts_met}, {hub.GHOST})
        self.assertEqual(sorted(c[1] for c in ghosts_met), list(range(1, hub.CAPACITY)))
        plaza = self.hub.plazas[1, 1]
        b, welcome = await self.join()
        self.assertEqual((welcome[1], len(plaza.players), len(plaza.ghosts)), (1, 2, hub.CAPACITY - 2))
        self.assertEqual(await self.next(a, hub.S_LEAVE), bytes([hub.S_LEAVE, 1]))
        self.assertEqual((await self.next(a, hub.S_JOIN))[4], hub.PLAYER)
        cards = [await self.next(b, hub.S_JOIN) for _ in range(hub.CAPACITY - 1)]
        self.assertEqual(sorted(c[4] for c in cards), [hub.PLAYER] + [hub.GHOST] * (hub.CAPACITY - 2))
        self.assertEqual(self.hub.online(), 2)
        b.close()
        self.assertEqual((await self.next(a, hub.S_JOIN))[4], hub.GHOST)  # and one takes the place again

    async def test_nobody_meets_their_own_ghost(self):
        self.hurry()
        self.hub.shelves[1].add(self.a_walk(b"mine"))
        a, _ = await self.join()
        a.send(bytes([hub.C_MINE]) + b"abcd" + b"mine")
        with self.assertRaises(TimeoutError):
            async with asyncio.timeout(0.5):
                await a.receive()
        bad, _ = await self.join()
        bad.send(bytes([hub.C_MINE]) + b"abc")
        await self.gone(bad)

    async def test_a_walk_worth_showing_is_kept(self):
        self.addCleanup(setattr, ghosts, "SHORTEST", ghosts.SHORTEST)
        ghosts.SHORTEST = 0.2
        a, welcome = await self.join()
        for n in range(5):
            a.move(n * 150.0, 0, 0)
            await asyncio.sleep(0.1)
        idle, _ = await self.join()
        idle.move(0, 0, 0)
        await asyncio.sleep(0.1)
        a.close()
        idle.close()
        await asyncio.sleep(0.1)
        self.assertEqual([w.number for w in self.hub.shelves[1].walks], [welcome[9:13]])

    def test_pauses_are_cut_and_long_walks_end(self):
        recorder = ghosts.Recorder()
        place = lambda x: hub.MOVE.pack(10, x, 0, 0, 0, 0, 0)
        recorder.add(0.0, place(0))
        for n in range(20):
            recorder.add(n * 5.0, place(0))  # says so every five seconds while still
        recorder.add(100.0, place(5))
        self.assertEqual([at for at, _ in recorder.steps], [0.0, ghosts.PAUSE])
        self.assertLessEqual(self.a_walk(seconds=300).steps[-1][0], ghosts.LONGEST)

    def test_the_shelf_keeps_the_newest_on_the_disk(self):
        with tempfile.TemporaryDirectory() as folder:
            shelf = ghosts.Shelf(folder, keep=2)
            for number in (b"1111", b"2222", b"3333"):
                shelf.add(self.a_walk(number))
            (shelf.folder / "bad.walk").write_bytes(b"PBG2 nonsense")
            again = ghosts.Shelf(folder, keep=2)
            self.assertEqual({w.number for w in again.walks}, {b"2222", b"3333"})
            self.assertEqual([(round(a, 3), m) for a, m in again.walks[0].steps], [(round(a, 3), m) for a, m in self.a_walk().steps])


if __name__ == "__main__":
    unittest.main()
