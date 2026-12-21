"""python3 -m unittest, in this folder."""

import asyncio
import json
import math
import unittest
import urllib.request

import hub
from walker import LOOKS, Client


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

    async def join(self, look=LOOKS[0]) -> tuple[Client, bytes]:
        client = await self.connect()
        client.hello(look)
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

    async def test_two_players_meet_move_and_part(self):
        a, welcome = await self.join(LOOKS[0])
        self.assertEqual(welcome[:2], bytes([hub.S_WELCOME, 0]))
        a.move(1.0, 2.0, 3.0)
        await asyncio.sleep(0.05)
        b, welcome = await self.join(LOOKS[1])
        self.assertEqual(welcome[1], 1)
        card = await self.next(b)  # the one already there, with where they stand
        self.assertEqual((card[0], card[1], card[4:]), (hub.S_JOIN, 0, hub.LOOK.pack(*LOOKS[0])))
        state = await self.next(b)
        self.assertEqual(hub.MOVE.unpack(state[3:])[1:4], (1.0, 2.0, 3.0))
        self.assertEqual((await self.next(a, hub.S_JOIN))[4:], hub.LOOK.pack(*LOOKS[1]))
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

    async def test_a_full_plaza_opens_another_and_the_fullest_fills_first(self):
        players = [await self.join() for _ in range(hub.CAPACITY + 1)]
        self.assertEqual(sorted(len(p.players) for p in self.hub.plazas.values()), [1, hub.CAPACITY])
        self.assertEqual(len({w[2:4] for _, w in players[: hub.CAPACITY]}), hub.CAPACITY)  # no two names alike
        players[0][0].close()
        await asyncio.sleep(0.1)
        await self.join()
        self.assertEqual(self.hub.plazas[1].players.keys(), set(range(hub.CAPACITY)))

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
                        bytes([2]) + hub.MOVE.pack(10, 0, 0, 0, 0, 200, 0), bytes([3, 99]), bytes([4]) + hub.LOOK.pack(7, 0, 0, 0, 0)):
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


if __name__ == "__main__":
    unittest.main()
