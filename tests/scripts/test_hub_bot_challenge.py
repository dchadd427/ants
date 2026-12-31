import asyncio
import json
import unittest
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch

from hub import bot_challenge as challenge, config, http, shards
from hub.store.sqlite import Store


def duel(mid="one", won=True):
    return dict(id=mid, bot_challenge=True, bot_tier="Hard", human_won=won,
                result="decided", format="1v1", map="TREASURE.LVL", mode="187", ended=200,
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

    def test_previous_duels_keep_their_format(self):
        self.store.db.execute("ALTER TABLE challenge_matches DROP COLUMN match_format")
        self.store.db.execute("INSERT INTO challenge_matches VALUES ('old', 'Hard', 'TREASURE.LVL', '187', 1, 100)")
        self.assertEqual(challenge.leaderboard(self.store)["bots"][0]["format"], "1v1")

    def test_coop_atomic_and_solo_weighting(self):
        def team(mid, coop, won=True):
            humans = ["Alice", "Bob"] if coop else ["Alice"]
            seats = [dict(seat=i, name=name, winner=won) for i, name in enumerate(humans)]
            seats.extend(dict(seat=i, bot="Hard", winner=not won) for i in (2, 3))
            return dict(duel(mid, won), format="2v2" if coop else "1v2", seats=seats,
                        rows=[dict(seats=list(range(len(humans)))), dict(seats=[2, 3])], map="ISLANDS.LVL")
        coop = team("pair", True)
        self.assertFalse(challenge.record(self.store, coop))
        challenge.remember_name(self.store, "private-account", "Bob", 100)
        self.assertFalse(challenge.record(self.store, coop))
        challenge.remember_name(self.store, "second", "Bob", 100)
        self.assertFalse(challenge.record(self.store, dict(coop, rows=[dict(seats=[0, 2]), dict(seats=[1, 3])])))
        self.assertTrue(challenge.record(self.store, coop))
        self.assertFalse(challenge.record(self.store, coop))
        self.assertEqual([p["bot_challenge_rating"] for p in challenge.leaderboard(self.store)["players"]], [1212]*2)
        self.assertTrue(challenge.record(self.store, team("loss", True, False)))
        self.assertEqual([p["bot_challenge_rating"] for p in challenge.leaderboard(self.store)["players"]], [1200]*2)
        self.assertTrue(challenge.record(self.store, team("solo", False)))
        self.assertEqual(challenge.leaderboard(self.store)["players"][0]["bot_challenge_rating"], 1217)
        self.assertTrue(challenge.record(self.store, team("solo-loss", False, False)))
        self.assertEqual(challenge.leaderboard(self.store)["players"][0]["bot_challenge_rating"], 1209)
        self.assertTrue(challenge.record(self.store, dict(duel("duel", False), map="ISLANDS.LVL")))
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["players"][0]["bot_challenge_rating"], 1200)
        self.assertEqual([(b["format"], b["wins"], b["losses"]) for b in board["bots"]],
                         [("1v1", 1, 0), ("1v2", 1, 1), ("2v2", 1, 1)])
        brackets = board["brackets"]
        self.assertEqual([p["name"] for p in brackets["2v2|all"]], ["Alice", "Bob"])
        self.assertEqual(brackets["2v2|all"][0], dict(name="Alice", bot_challenge_rating=1200, wins=1, losses=1, streak=0))
        self.assertEqual(brackets["1v2|all"], [dict(name="Alice", bot_challenge_rating=1209, wins=1, losses=1, streak=0)])
        self.assertEqual(brackets["1v1|ISLANDS.LVL"], [dict(name="Alice", bot_challenge_rating=1188, wins=0, losses=1, streak=0)])
        self.assertEqual(brackets["all|ISLANDS.LVL"][0]["name"], "Bob")
        self.assertNotIn("all|TREASURE.LVL", brackets)

    def test_2v2_with_hard_bot_teammate_rates_human_and_rejects_invalid(self):
        def bot_ally_match(mid, won=True, ally_tier="Hard", rows=None, fmt="2v2", flip_ally_win=False):
            ally_win = (not won) if flip_ally_win else won
            seats = [
                dict(seat=0, name="Alice", bot="", winner=won),
                dict(seat=3, name="Bot (Hard)", bot=ally_tier, winner=ally_win),
                dict(seat=1, name="Bot (Hard)", bot="Hard", winner=not won),
                dict(seat=2, name="Bot (Hard)", bot="Hard", winner=not won),
            ]
            return dict(
                duel(mid, won),
                format=fmt,
                map="TREASURE.LVL",
                seats=seats,
                rows=rows if rows is not None else [dict(seats=[0, 3]), dict(seats=[1, 2])],
            )

        # Reject invalid setups: Medium ally, 3v1 rows, wrong format, mismatched ally winner
        self.assertFalse(challenge.record(self.store, bot_ally_match("bad-tier", ally_tier="Medium")))
        self.assertFalse(challenge.record(self.store, bot_ally_match("bad-3v1", rows=[dict(seats=[0]), dict(seats=[1, 2, 3])])))
        self.assertFalse(challenge.record(self.store, bot_ally_match("bad-fmt", fmt="1v3")))
        self.assertFalse(challenge.record(self.store, bot_ally_match("bad-win", flip_ally_win=True)))

        # Valid 1 Human + 1 Hard Bot vs 2 Hard Bots win & loss update only the human player under 2v2
        self.assertTrue(challenge.record(self.store, bot_ally_match("ally-win", True)))
        self.assertFalse(challenge.record(self.store, bot_ally_match("ally-win", True)))
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["players"], [dict(name="Alice", bot_challenge_rating=1212, wins=1, losses=0, streak=1)])
        self.assertEqual(board["brackets"]["2v2|TREASURE.LVL"],
                         [dict(name="Alice", bot_challenge_rating=1212, wins=1, losses=0, streak=1)])
        self.assertEqual([(b["format"], b["wins"], b["losses"]) for b in board["bots"]], [("2v2", 0, 1)])

        self.assertTrue(challenge.record(self.store, bot_ally_match("ally-loss", False)))
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["players"], [dict(name="Alice", bot_challenge_rating=1200, wins=1, losses=1, streak=0)])
        self.assertEqual([(b["format"], b["wins"], b["losses"]) for b in board["bots"]], [("2v2", 1, 1)])

    def test_187_and_human_quit_forfeit_counts_as_rated_loss(self):
        def cut_187(mid, turns=600, seconds=30, quitter=0, left=True, human_won=False):
            seats = [
                dict(seat=0, name="Alice", bot="", left=left, winner=human_won),
                dict(seat=1, name="Bot (Hard)", bot="Hard", left=False, winner=not human_won),
            ]
            return dict(
                id=mid, bot_challenge=True, bot_tier="Hard", human_won=human_won,
                result="cut", quitter=quitter, turns=turns, seconds=seconds,
                format="1v1", map="TREASURE.LVL", mode="187", ended=250, seats=seats,
            )

        # Reject early disconnect (<10s / <200 turns), server-crash cut (no quitter/left), and bot-quit win
        self.assertFalse(challenge.record(self.store, cut_187("too-short", turns=120, seconds=6)))
        self.assertFalse(challenge.record(self.store, cut_187("crash-cut", quitter=None, left=False)))
        self.assertFalse(challenge.record(self.store, cut_187("bot-quit", quitter=1, left=False, human_won=True)))

        # Human rage-quit in 187 after >=10s counts as a rated loss and resets streak
        self.assertTrue(challenge.record(self.store, duel("win-187", True)))
        self.assertTrue(challenge.record(self.store, cut_187("rage-quit-187")))
        self.assertFalse(challenge.record(self.store, cut_187("rage-quit-187")))
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["players"], [dict(name="Alice", bot_challenge_rating=1200, wins=1, losses=1, streak=0)])
        self.assertEqual(board["bots"], [dict(bot_tier="Hard", map="TREASURE.LVL", mode="187", format="1v1",
                                              wins=1, losses=1, win_rate=50.0)])

        # Human quit in 2v2 with Hard Bot teammate also counts as a rated loss
        ally_forfeit = dict(
            id="ally-forfeit", bot_challenge=True, bot_tier="Hard", human_won=False,
            result="cut", quitter=0, turns=900, seconds=45,
            format="2v2", map="ISLANDS.LVL", mode="187", ended=260,
            seats=[
                dict(seat=0, name="Alice", bot="", left=True, winner=False),
                dict(seat=3, name="Bot (Hard)", bot="Hard", left=False, winner=False),
                dict(seat=1, name="Bot (Hard)", bot="Hard", left=False, winner=True),
                dict(seat=2, name="Bot (Hard)", bot="Hard", left=False, winner=True),
            ],
            rows=[dict(seats=[1, 2]), dict(seats=[0, 3])],
        )
        self.assertTrue(challenge.record(self.store, ally_forfeit))
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["players"][0]["losses"], 2)
        self.assertEqual(board["brackets"]["2v2|ISLANDS.LVL"][0]["losses"], 1)

    def test_previous_players_migrate_splits_column(self):
        self.store.db.execute("ALTER TABLE challenge_players DROP COLUMN splits_json")
        self.store.db.execute("INSERT INTO challenge_players VALUES ('legacy', 'LegacyHero', 1248, 4, 1, 2)")
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["players"][0], dict(name="LegacyHero", bot_challenge_rating=1248, wins=4, losses=1, streak=2))
        self.assertNotIn("brackets", board)
        self.assertTrue(challenge.record(self.store, duel()))
        board = challenge.leaderboard(self.store)
        self.assertEqual(board["brackets"]["1v1|TREASURE.LVL"],
                         [dict(name="Alice", bot_challenge_rating=1212, wins=1, losses=0, streak=1)])

    def test_forget_clears_bracket_standings_and_never_leaks_account(self):
        self.assertTrue(challenge.record(self.store, duel()))
        board = challenge.leaderboard(self.store)
        self.assertIn("1v1|all", board["brackets"])
        self.assertNotIn("private-account", json.dumps(board))
        self.store.forget("private-account")
        self.assertEqual(challenge.leaderboard(self.store)["players"], [])
        self.assertNotIn("brackets", challenge.leaderboard(self.store))

    def test_eligibility(self):
        for overrides in [dict(map="SMALL.LVL"), dict(bot_challenge=False), dict(result="draw"), dict(result="cut"),
                          dict(format="ffa3"), dict(ended=1), dict(human_won=False), dict(bot_tier="Easy"),
                          dict(seats=[dict(bot="", name="Alice"), dict(bot="", name="Bob")])]:
            self.assertFalse(challenge.record(self.store, {**duel(), **overrides}))
        self.assertEqual(challenge.leaderboard(self.store), dict(players=[], bots=[]))

    def test_get_leaderboard(self):
        async def run_db(fn, *args):
            return fn(*args)
        hub = SimpleNamespace(store=self.store, run_db=run_db)
        challenge.record(self.store, duel())
        challenge.record(self.store, duel("two", False))
        response = asyncio.run(challenge.serve(hub, SimpleNamespace(method="GET")))
        self.assertNotIn(b"private-account", response)
        body = json.loads(response.split(b"\r\n\r\n")[1])
        self.assertEqual(body["bots"], [dict(bot_tier="Hard", map="TREASURE.LVL", mode="187", format="1v1",
                                            wins=1, losses=1, win_rate=50)])
        with self.assertRaises(http.HttpError):
            asyncio.run(challenge.serve(hub, SimpleNamespace(method="POST")))

    def test_leaderboard_includes_public_pic_without_exposing_account_or_ref(self):
        async def run_db(fn, *args):
            return fn(*args)
        challenge.remember_name(self.store, "second-account", "Bob", 100)
        self.assertTrue(challenge.record(self.store, duel("pic-win", True)))
        bob_duel = dict(duel("bob-win", True), seats=[dict(bot="Hard", winner=False), dict(name="Bob", bot="", winner=True)])
        self.assertTrue(challenge.record(self.store, bob_duel))
        ref_map = {"private-account": "aaaa1111bbbb2222", "second-account": "cccc3333dddd4444"}
        pic_token = "0123456789abcdef0123456789abcdef"
        pictures = SimpleNamespace(
            seen=1,
            cache={"aaaa1111bbbb2222": pic_token, "cccc3333dddd4444": "fedcba9876543210fedcba9876543210"},
            marks={"cccc3333dddd4444": "off"},
        )
        chat = SimpleNamespace(pictures=pictures, ref=lambda acct: ref_map[acct])
        hub = SimpleNamespace(store=self.store, run_db=run_db, chat=chat)
        response = asyncio.run(challenge.serve(hub, SimpleNamespace(method="GET")))
        raw = response.decode("utf-8")
        for secret in ("private-account", "second-account", "aaaa1111bbbb2222", "cccc3333dddd4444", "fedcba9876543210"):
            self.assertNotIn(secret, raw)
        body = json.loads(raw.split("\r\n\r\n")[1])
        by_name = {p["name"]: p for p in body["players"]}
        self.assertEqual(by_name["Alice"].get("pic"), pic_token)
        self.assertNotIn("pic", by_name["Bob"])
        bracket_by_name = {p["name"]: p for p in body["brackets"]["1v1|TREASURE.LVL"]}
        self.assertEqual(bracket_by_name["Alice"].get("pic"), pic_token)
        self.assertNotIn("pic", bracket_by_name["Bob"])

    def test_history_pagination(self):
        pages = [(200, dict(history=[duel("two")], count=2)), (200, dict(history=[duel()], count=2))]
        with patch.object(shards, "fetch_json", AsyncMock(side_effect=pages)) as fetch:
            rows = asyncio.run(challenge.collect(shards.DEFAULT_SINGLE_SHARD, 0))
            self.assertEqual(len(rows), 2)
            self.assertIn("bot_challenge=1", fetch.call_args.args[2])
            self.assertNotIn("result=decided", fetch.call_args.args[2])
            self.assertIn("offset=1", fetch.call_args.args[2])

    def test_leaderboard_display_name_syncs_on_remember_name_and_nick_update(self):
        # Lazy storage: sync_player_name must not create challenge tables on a fresh DB.
        fresh = Store(":memory:")
        self.addCleanup(fresh.close)
        challenge.sync_player_name(fresh, "acct-1", "[ANT] MapleHero")
        self.assertIsNone(
            fresh.db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='challenge_players'").fetchone()
        )

        # Existing leaderboard row updates immediately when remember_name or sync_player_name runs.
        challenge.remember_name(self.store, "acct-1", "maple_user", 100)
        m1 = dict(duel("m-old-name", True), seats=[dict(bot="Hard", winner=False), dict(name="maple_user", bot="", winner=True)])
        self.assertTrue(challenge.record(self.store, m1))
        self.assertEqual(challenge.leaderboard(self.store)["players"][0]["name"], "maple_user")

        challenge.sync_player_name(self.store, "acct-1", "[ANT] MapleHero")
        self.assertEqual(challenge.leaderboard(self.store)["players"][0]["name"], "[ANT] MapleHero")

        challenge.remember_name(self.store, "acct-1", "MapleHero", 150)
        self.assertEqual(challenge.leaderboard(self.store)["players"][0]["name"], "MapleHero")

        # Delayed replay under old login name keeps the account's active nickname instead of reverting.
        self.assertIsNone(self.store.nick_put("acct-1", "MapleHero", "maplehero", "maplehero", 160, "ANT", 9999))
        m2 = dict(duel("m-delayed", True), ended=250, seats=[dict(bot="Hard", winner=False), dict(name="maple_user", bot="", winner=True)])
        self.assertTrue(challenge.record(self.store, m2))
        player = challenge.leaderboard(self.store)["players"][0]
        self.assertEqual((player["name"], player["wins"]), ("[ANT] MapleHero", 2))
