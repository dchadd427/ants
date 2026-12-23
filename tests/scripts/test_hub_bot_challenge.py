import asyncio
import json
import unittest
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch

from hub import bot_challenge as challenge, config, http, shards
from hub.store.sqlite import Store


def duel(mid="one", won=True):
    return dict(id=mid, bot_challenge=True, bot_tier="Hard", human_won=won,
                result="decided", format="1v1", map="SMALL.LVL", mode="187", ended=200,
                seats=[dict(bot="Hard", winner=not won), dict(name="Alice", bot="", winner=won)])


class Challenges(unittest.TestCase):
    def setUp(self):
        self.store = Store(":memory:")
        self.addCleanup(self.store.close)
        challenge.remember_name(self.store, "private-account", "Alice", 100)

    def test_rating_streak_idempotence_and_forget(self):
        self.assertTrue(challenge.record(self.store, duel()))
        self.assertFalse(challenge.record(self.store, duel()))
        player = challenge.leaderboard(self.store)["players"][0]
        self.assertEqual(player, dict(name="Alice", bot_challenge_rating=1212, wins=1, losses=0, streak=1))
        self.assertTrue(challenge.record(self.store, duel("two", False)))
        player = challenge.leaderboard(self.store)["players"][0]
        self.assertEqual(player, dict(name="Alice", bot_challenge_rating=1200, wins=1, losses=1, streak=0))
        self.store.forget("private-account")
        self.assertEqual(challenge.leaderboard(self.store)["players"], [])

    def test_eligibility(self):
        for overrides in [dict(bot_challenge=False), dict(result="draw"), dict(result="cut"),
                          dict(format="ffa3"), dict(ended=1), dict(human_won=False), dict(bot_tier="Easy"),
                          dict(seats=[dict(bot="", name="Alice"), dict(bot="", name="Bob")])]:
            self.assertFalse(challenge.record(self.store, {**duel(), **overrides}))
        self.assertEqual(challenge.leaderboard(self.store), dict(players=[], bots=[]))

    def test_get_leaderboard(self):
        async def run_db(fn, store):
            return fn(store)
        hub = SimpleNamespace(store=self.store, run_db=run_db)
        challenge.record(self.store, duel())
        challenge.record(self.store, duel("two", False))
        response = asyncio.run(challenge.serve(hub, SimpleNamespace(method="GET")))
        self.assertNotIn(b"private-account", response)
        body = json.loads(response.split(b"\r\n\r\n")[1])
        self.assertEqual(body["bots"], [dict(bot_tier="Hard", map="SMALL.LVL", mode="187",
                                            wins=1, losses=1, win_rate=50)])
        with self.assertRaises(http.HttpError):
            asyncio.run(challenge.serve(hub, SimpleNamespace(method="POST")))

    def test_history_pagination(self):
        pages = [(200, dict(history=[duel("two")], count=2)), (200, dict(history=[duel()], count=2))]
        with patch.object(shards, "fetch_json", AsyncMock(side_effect=pages)) as fetch:
            rows = asyncio.run(challenge.collect(shards.DEFAULT_SINGLE_SHARD, 0))
            self.assertEqual(len(rows), 2)
            self.assertIn("bot_challenge=1", fetch.call_args.args[2])
            self.assertIn("offset=1", fetch.call_args.args[2])
