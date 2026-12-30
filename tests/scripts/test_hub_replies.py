#!/usr/bin/env python3
"""Tests for server-authoritative global chat replyTo quotes across SQLite, MariaDB, and live /hub/ws."""
import asyncio
import io
import json
import os
import sqlite3
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import fake_mariadb  # noqa: E402
import hub_client as hc  # noqa: E402
import hub_rig  # noqa: E402
from test_hub_core import ALICE, BOB, MOD, FakePeer, World  # noqa: E402
from hub import chat as chatmod, config, images as imagesmod, limits as limitmod, log as logmod, session as sessionmod, store as storemod  # noqa: E402
from hub.store import base, mariadb, mariadb_conn  # noqa: E402


def _wait_for(client, pred, timeout=10.0):
    deadline = time.monotonic() + timeout
    while True:
        left = deadline - time.monotonic()
        if left <= 0:
            raise AssertionError("timed out waiting for matching hub WS frame")
        msg = client.recv_json(timeout=left)
        if msg is not None and pred(msg):
            return msg


class TestSqliteChatReplies(unittest.TestCase):
    """Synchronous SQLite Chat & Store tests for replyTo broadcast, anti-spoofing, deletion, and migration."""

    def test_valid_reply_broadcast_reload_and_anti_spoofing(self):
        w = World()
        self.addCleanup(w.close)
        alice = w.join(ALICE)
        bob = w.join(BOB)
        reader = w.join(None)

        w.say(alice, "First message from Alice!")
        target_line = alice.kinds("line")[-1]
        target_id = target_line["id"]

        for p in (alice, bob, reader):
            p.sent.clear()

        # Bob replies while attempting to spoof author and text -> hub uses authoritative store row
        w.chat.on_text(
            bob,
            json.dumps({
                "t": "say",
                "text": "Replying to you!",
                "replyTo": {
                    "id": target_id,
                    "author": "SYSTEM_ADMIN_SPOOF",
                    "text": "<script>alert(1)</script> fake quote",
                },
            }),
        )
        self.assertEqual(bob.strikes, 0)
        expected_reply = {"id": target_id, "author": "alice", "text": "First message from Alice!"}
        for p in (alice, bob, reader):
            got = p.kinds("line")[-1]
            self.assertEqual(got["text"], "Replying to you!")
            self.assertEqual(got.get("replyTo"), expected_reply)

        # Newcomer welcome history includes authoritative replyTo
        late_welcome = w.chat.welcome(w.join(None))
        self.assertEqual(len(late_welcome["history"]), 2)
        self.assertNotIn("replyTo", late_welcome["history"][0])
        self.assertEqual(late_welcome["history"][1].get("replyTo"), expected_reply)

        # Reloading Chat from SQLite store preserves replyTo in welcome.history
        reloaded = chatmod.Chat(w.store, w.roles, w.limits, w.clock, True)
        reloaded_welcome = reloaded.welcome(FakePeer(None))
        self.assertEqual(reloaded_welcome["history"][1].get("replyTo"), expected_reply)

    def test_long_snippet_clamping_and_image_only_target(self):
        img_dir = tempfile.TemporaryDirectory()
        self.addCleanup(img_dir.cleanup)
        w = World()
        self.addCleanup(w.close)
        cfg = config.load({
            "ANTS_HUB_PUBLIC_URL": "https://chat.example.org",
            "ANTS_HUB_IMAGE_DIR": img_dir.name,
            "ANTS_HUB_IMAGE_CONVERTER_URL": "http://127.0.0.1:1",
        })
        w.roles.images.add(ALICE.account_id)
        w.chat.images = imagesmod.Images(
            cfg, w.limits, w.store, w.roles, w.clock, w.wall, logmod.Log(io.StringIO()), w.chat.ref, lambda a: False, w.chat.key_of
        )
        w.chat.images.sync()

        alice = w.join(ALICE)
        bob = w.join(BOB)

        # 1. Long target message (> 140 chars) is clamped cleanly to <= 140 chars with ellipsis
        long_text = "word " * 50  # 250 chars
        w.say(alice, long_text.strip())
        long_id = alice.kinds("line")[-1]["id"]
        w.clock.now += 2

        w.chat.on_text(bob, json.dumps({"t": "say", "text": "long quote test", "replyTo": {"id": long_id}}))
        long_reply = bob.kinds("line")[-1]["replyTo"]
        self.assertEqual(long_reply["id"], long_id)
        self.assertEqual(long_reply["author"], "alice")
        self.assertLessEqual(len(long_reply["text"]), base.REPLY_SNIPPET_MAX)
        self.assertTrue(long_reply["text"].endswith("\u2026"))

        # 2. Image-only target message produces "[image]" snippet; image + caption uses caption
        img_only_name = "a" * 32
        img_cap_name = "b" * 32
        w.store.add_image("1001", img_only_name, base.Image(img_only_name, "png", 100, 80, 50, 40, False), 1024)
        w.store.add_image("1001", img_cap_name, base.Image(img_cap_name, "jpg", 100, 80, 50, 40, False), 1024)

        w.clock.now += 2
        w.chat.on_text(alice, json.dumps({"t": "say", "text": "", "img": img_only_name}))
        img_only_id = alice.kinds("line")[-1]["id"]

        w.clock.now += 2
        w.chat.on_text(alice, json.dumps({"t": "say", "text": "Look at this anthill", "img": img_cap_name}))
        img_cap_id = alice.kinds("line")[-1]["id"]

        w.clock.now += 2
        w.chat.on_text(bob, json.dumps({"t": "say", "text": "nice screenshot!", "replyTo": {"id": img_only_id}}))
        self.assertEqual(
            bob.kinds("line")[-1]["replyTo"],
            {"id": img_only_id, "author": "alice", "text": "[image]"},
        )

        w.clock.now += 2
        w.chat.on_text(bob, json.dumps({"t": "say", "text": "great caption!", "replyTo": {"id": img_cap_id}}))
        self.assertEqual(
            bob.kinds("line")[-1]["replyTo"],
            {"id": img_cap_id, "author": "alice", "text": "Look at this anthill"},
        )

        # Persists across Chat reload too
        reloaded = chatmod.Chat(w.store, w.roles, w.limits, w.clock, True)
        by_text = {h["text"]: h.get("replyTo") for h in reloaded.welcome(FakePeer(None))["history"]}
        self.assertEqual(by_text["nice screenshot!"], {"id": img_only_id, "author": "alice", "text": "[image]"})
        self.assertEqual(by_text["great caption!"], {"id": img_cap_id, "author": "alice", "text": "Look at this anthill"})

    def test_missing_deleted_system_expired_and_malformed_reply_targets_omitted_safely(self):
        w = World()
        self.addCleanup(w.close)
        alice = w.join(ALICE)
        bob = w.join(BOB)
        mod = w.join(MOD)

        # Create a line and delete it before replying
        w.say(alice, "to be deleted before reply")
        pre_deleted_id = alice.kinds("line")[-1]["id"]
        w.chat.on_text(mod, json.dumps({"t": "del", "id": pre_deleted_id}))

        # Create a system announcement line
        sys_entry = w.store.add_line("", "system", "someone was kicked.", False)
        w.chat.ring.append(sys_entry)

        # Create an old line and advance wall clock past 7-day retention
        w.say(alice, "very old target")
        expired_id = alice.kinds("line")[-1]["id"]
        w.wall.now += 8 * 86400

        bad_inputs = [
            {"id": 999999, "author": "Ghost", "text": "missing"},
            {"id": pre_deleted_id, "author": "alice", "text": "deleted"},
            {"id": sys_entry.id, "author": "system", "text": "sys"},
            {"id": expired_id, "author": "alice", "text": "expired"},
            None,
            "not-a-dict",
            42,
            [1],
            {},
            {"author": "alice", "text": "no id"},
            {"id": None},
            {"id": True},
            {"id": False},
            {"id": 0},
            {"id": -7},
            {"id": 2 ** 62},
            {"id": "1"},
            {"id": 1.5},
        ]
        for idx, raw_reply in enumerate(bad_inputs):
            w.clock.now += 2
            bob.sent.clear()
            payload = {"t": "say", "text": "msg %d" % idx, "replyTo": raw_reply}
            w.chat.on_text(bob, json.dumps(payload))
            self.assertEqual(bob.codes(), [], raw_reply)
            self.assertEqual(bob.strikes, 0, raw_reply)
            broadcast_line = bob.kinds("line")[-1]
            self.assertEqual(broadcast_line["text"], "msg %d" % idx)
            self.assertNotIn("replyTo", broadcast_line, raw_reply)

    def test_deleting_or_forgetting_referenced_target_never_leaks_in_welcome_history(self):
        w = World()
        self.addCleanup(w.close)
        alice = w.join(ALICE)
        bob = w.join(BOB)
        mod = w.join(MOD)

        w.say(alice, "sensitive message 1")
        target1 = alice.kinds("line")[-1]["id"]
        w.clock.now += 2
        w.say(alice, "account message 2")
        target2 = alice.kinds("line")[-1]["id"]

        w.clock.now += 2
        w.chat.on_text(bob, json.dumps({"t": "say", "text": "reply to 1", "replyTo": {"id": target1}}))
        w.clock.now += 2
        w.chat.on_text(bob, json.dumps({"t": "say", "text": "reply to 2", "replyTo": {"id": target2}}))

        # Before deletion, both replies carry replyTo in welcome.history
        hist_before = {h["text"]: h for h in w.chat.welcome(FakePeer(None))["history"]}
        self.assertIn("replyTo", hist_before["reply to 1"])
        self.assertIn("replyTo", hist_before["reply to 2"])

        # Moderator deletes target1 -> welcome.history immediately omits replyTo on "reply to 1"
        w.chat.on_text(mod, json.dumps({"t": "del", "id": target1}))
        hist_after_del = {h["text"]: h for h in w.chat.welcome(FakePeer(None))["history"]}
        self.assertNotIn("replyTo", hist_after_del["reply to 1"])
        self.assertNotIn("sensitive message 1", json.dumps(hist_after_del))
        self.assertIn("replyTo", hist_after_del["reply to 2"])

        # Reloaded Chat from SQLite store also omits replyTo on "reply to 1"
        reloaded1 = chatmod.Chat(w.store, w.roles, w.limits, w.clock, True)
        hist_reload1 = {h["text"]: h for h in reloaded1.welcome(FakePeer(None))["history"]}
        self.assertNotIn("replyTo", hist_reload1["reply to 1"])
        self.assertIn("replyTo", hist_reload1["reply to 2"])

        # Alice forgets her account -> target2 is removed and "reply to 2" loses its replyTo quote
        forgotten_ids = w.store.forget("1001", w.chat.deleted_seq)
        w.chat.drop_lines(forgotten_ids)
        hist_after_forget = {h["text"]: h for h in w.chat.welcome(FakePeer(None))["history"]}
        self.assertNotIn("replyTo", hist_after_forget["reply to 2"])
        self.assertNotIn("account message 2", json.dumps(hist_after_forget))

        reloaded2 = chatmod.Chat(w.store, w.roles, w.limits, w.clock, True)
        hist_reload2 = {h["text"]: h for h in reloaded2.welcome(FakePeer(None))["history"]}
        self.assertNotIn("replyTo", hist_reload2["reply to 2"])

    def test_legacy_sqlite_v4_additive_migration_preserves_existing_lines(self):
        with tempfile.TemporaryDirectory() as tmp:
            db_path = os.path.join(tmp, "legacy_v4.sqlite")
            conn = sqlite3.connect(db_path)
            try:
                conn.executescript("""
                    CREATE TABLE lines (
                        id INTEGER PRIMARY KEY AUTOINCREMENT,
                        at INTEGER NOT NULL,
                        account TEXT NOT NULL,
                        name TEXT NOT NULL,
                        text TEXT NOT NULL,
                        mod INTEGER NOT NULL DEFAULT 0,
                        deleted INTEGER NOT NULL DEFAULT 0,
                        del_seq INTEGER NOT NULL DEFAULT 0,
                        del_by TEXT
                    );
                    INSERT INTO lines (id, at, account, name, text, mod) VALUES (7, 1800000000, '1001', 'alice', 'pre-migration hello', 0);
                    CREATE TABLE mutes (account TEXT PRIMARY KEY, until INTEGER NOT NULL, at INTEGER NOT NULL, by TEXT NOT NULL, name TEXT NOT NULL);
                    CREATE TABLE bans (account TEXT PRIMARY KEY, at INTEGER NOT NULL, by TEXT NOT NULL, name TEXT NOT NULL);
                    CREATE TABLE meta (k TEXT PRIMARY KEY, v INTEGER NOT NULL);
                    INSERT INTO meta (k, v) VALUES ('del_seq', 0);
                    CREATE TABLE sessions (id TEXT PRIMARY KEY, account TEXT NOT NULL, name TEXT NOT NULL, created INTEGER NOT NULL, expires INTEGER NOT NULL);
                    CREATE TABLE secrets (k TEXT PRIMARY KEY, v BLOB NOT NULL);
                    CREATE TABLE modlog (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, actor TEXT NOT NULL, action TEXT NOT NULL, target TEXT NOT NULL, detail TEXT NOT NULL DEFAULT '');
                    PRAGMA user_version = 4;
                """)
                conn.commit()
            finally:
                conn.close()

            st = storemod.Store(db_path, clock=lambda: 1_800_000_010.0)
            try:
                cols = {r[1] for r in st.db.execute("PRAGMA table_info(lines)")}
                self.assertIn("reply_to", cols)
                reply_line = st.add_line("1002", "bob", "welcome back!", 0, reply_to=7)
                self.assertIsNotNone(reply_line.reply)
                self.assertEqual(
                    (reply_line.reply.id, reply_line.reply.author, reply_line.reply.text),
                    (7, "alice", "pre-migration hello"),
                )
                recent = st.recent_lines(10)
                self.assertEqual(len(recent), 2)
                self.assertIsNone(recent[0].reply)
                self.assertEqual(recent[1].reply.text, "pre-migration hello")
            finally:
                st.close()


class TestMariaDbAsyncChatReplies(unittest.TestCase):
    """MariaDbStore + AsyncStoreAdapter tests for async say replyTo, deletion scrubbing, and additive DDL migration."""

    def test_mariadb_legacy_schema_migration_async_reply_and_deletion_scrub(self):
        now = [1_800_000_000.0]
        clock = lambda: now[0]
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(
            host="127.0.0.1", port=3306, user="u", password="p", database="ants_hub", tls="off", pool_size=4,
        )

        # Simulate an existing production MariaDB `lines` table created BEFORE `reply_to` existed
        pre_conn = srv.connect(cfg)
        try:
            cur = pre_conn.cursor()
            cur.execute("""
                CREATE TABLE `lines` (
                    `id` BIGINT NOT NULL AUTO_INCREMENT,
                    `at` BIGINT NOT NULL,
                    `account` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL,
                    `name` VARCHAR(128) NOT NULL,
                    `text` MEDIUMTEXT NOT NULL,
                    `mod` TINYINT NOT NULL DEFAULT 0,
                    `deleted` TINYINT NOT NULL DEFAULT 0,
                    `del_seq` BIGINT NOT NULL DEFAULT 0,
                    `del_by` VARCHAR(64) NULL DEFAULT NULL,
                    `tag` VARCHAR(32) NOT NULL DEFAULT '',
                    PRIMARY KEY (`id`)
                ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin
            """)
            cur.execute(
                "INSERT INTO `lines` (`id`, `at`, `account`, `name`, `text`, `mod`, `tag`) VALUES (%s, %s, %s, %s, %s, %s, %s)",
                (1, int(now[0]), "1001", "alice", "existing prod line", 0, ""),
            )
            pre_conn.commit()
            cur.close()
        finally:
            pre_conn.close()

        # Opening MariaDbStore upgrades `lines` idempotently via ALTER TABLE ADD COLUMN `reply_to`
        st = mariadb.MariaDbStore(cfg, clock=clock, connect_fn=srv.connect)
        self.addCleanup(st.close)
        self.assertGreaterEqual(len(srv.sql_matching(r"ALTER\s+TABLE\s+`lines`\s+ADD\s+COLUMN\s+`reply_to`")), 1)

        # Second open is a clean no-op (zero duplicate ALTER TABLE)
        alter_count = len(srv.sql_matching(r"ALTER\s+TABLE\s+`lines`\s+ADD\s+COLUMN\s+`reply_to`"))
        st2 = mariadb.MariaDbStore(cfg, clock=clock, connect_fn=srv.connect)
        st2.close()
        self.assertEqual(len(srv.sql_matching(r"ALTER\s+TABLE\s+`lines`\s+ADD\s+COLUMN\s+`reply_to`")), alter_count)

        adapter = storemod.AsyncStoreAdapter(st, max_workers=2)
        self.addCleanup(adapter.close)
        roles = hub_rig.FakeRoles(roles={"9001": "admin", "1001": "none", "1002": "none"})
        chat = chatmod.Chat(st, roles, limitmod.Limits(), clock, True)
        chat.run_db = adapter.run

        alice_p = FakePeer(ALICE)
        bob_p = FakePeer(BOB)
        admin_p = FakePeer(sessionmod.Identity("9001", "admin_one", False))
        for p in (alice_p, bob_p, admin_p):
            chat.peers.add(p)

        async def scenario():
            # Bob replies to pre-existing line #1 with spoofed client metadata
            now[0] += 2
            await chat.on_text_async(
                bob_p,
                json.dumps({
                    "t": "say",
                    "text": "hello prod!",
                    "replyTo": {"id": 1, "author": "FAKE", "text": "FAKE"},
                }),
                adapter.run,
            )
            got = alice_p.kinds("line")[-1]
            self.assertEqual(got["text"], "hello prod!")
            self.assertEqual(got.get("replyTo"), {"id": 1, "author": "alice", "text": "existing prod line"})

            # Non-existent id over async path omits replyTo cleanly
            now[0] += 2
            await chat.on_text_async(
                bob_p,
                json.dumps({"t": "say", "text": "bad target", "replyTo": {"id": 9999}}),
                adapter.run,
            )
            self.assertNotIn("replyTo", alice_p.kinds("line")[-1])

            # Deleting line #1 scrubs replyTo from in-memory welcome AND MariaDB recent_lines
            await chat.on_text_async(admin_p, json.dumps({"t": "del", "id": 1}), adapter.run)

        asyncio.run(scenario())

        welcome_after = chat.welcome(FakePeer(None))
        by_text = {h["text"]: h for h in welcome_after["history"]}
        self.assertNotIn("replyTo", by_text["hello prod!"])
        self.assertNotIn("existing prod line", json.dumps(welcome_after["history"]))

        reloaded = chatmod.Chat(st, roles, limitmod.Limits(), clock, True)
        reloaded_by_text = {h["text"]: h for h in reloaded.welcome(FakePeer(None))["history"]}
        self.assertNotIn("replyTo", reloaded_by_text["hello prod!"])


class TestLiveSocketChatReplies(unittest.TestCase):
    """Real TCP/WebSocket round-trip test through hub_rig.Rig for replyTo."""

    def test_live_ws_reply_round_trip_and_welcome_history(self):
        with hub_rig.Rig() as rig:
            c1 = hc.Client(rig.port, login="1001:alice", timeout=10.0)
            c2 = hc.Client(rig.port, login="1002:bob", timeout=10.0)
            c3 = None
            try:
                self.assertTrue(c1.ok and c2.ok)
                c1.recv_json()
                c2.recv_json()

                c1.say("Anyone up for 2v2 Treasure?")
                first = _wait_for(c2, lambda m: m.get("t") == "line" and m.get("text") == "Anyone up for 2v2 Treasure?")
                _wait_for(c1, lambda m: m.get("t") == "line" and m.get("id") == first["id"])

                c2.send(
                    hc.frame(
                        1,
                        json.dumps({
                            "t": "say",
                            "text": "Count me in!",
                            "replyTo": {"id": first["id"], "author": "SpoofedName", "text": "SpoofedText"},
                        }).encode("utf-8"),
                    )
                )
                reply_frame = _wait_for(c1, lambda m: m.get("t") == "line" and m.get("text") == "Count me in!")
                self.assertEqual(
                    reply_frame.get("replyTo"),
                    {"id": first["id"], "author": "alice", "text": "Anyone up for 2v2 Treasure?"},
                )

                c3 = hc.Client(rig.port, login=None, timeout=10.0)
                welcome = c3.recv_json()
                reply_hist = next(h for h in welcome["history"] if h["text"] == "Count me in!")
                self.assertEqual(
                    reply_hist.get("replyTo"),
                    {"id": first["id"], "author": "alice", "text": "Anyone up for 2v2 Treasure?"},
                )
            finally:
                for c in (c1, c2, c3):
                    if c is not None:
                        c.close()


if __name__ == "__main__":
    unittest.main()
