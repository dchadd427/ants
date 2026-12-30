"""Tests for authenticated cloud-synced user preferences (`GET`/`PUT /hub/settings`)
and hub presence `slot` support (Issues #97 and #113).
"""
import asyncio
import hashlib
import http.client
import json
import os
import tempfile
import unittest

from hub import config, limits, login, presence, server, session, settingsdoor
from hub.log import Log
from hub.store import MariaDbStore, Store as SqliteStore
from tests.scripts import fake_mariadb


def _make_cfg(origin="https://play.playants.org"):
    return config.Config(
        origin=origin,
        login_client_id="1234567890",
        login_client_secret="secret-value",
    )


class SettingsValidationTests(unittest.TestCase):
    def test_validate_patch_enforces_allowlist_and_bounds(self):
        patch, replace = settingsdoor.validate_patch({
            "theme": "meadow-morning",
            "lobbyViewMode": "list",
            "hideTutorialBanner": True,
            "autoPlayPotg": False,
            "uiAudioVolume": 85,
            "lobbySoundPack": "retro",
            "master": 100,
            "scrollSpeed": 60,
            "inputDevice": "device:Xbox Wireless Controller",
            "hotkeys": {"select_all": "Ctrl+A", "jump_alert": "Space", "unknown_act": "X"},
            "gameBinaryPath": "C:/evil.exe",
            "unknownField": 123,
        })
        self.assertFalse(replace)
        self.assertEqual(patch, {
            "theme": "meadow-morning",
            "lobbyViewMode": "list",
            "hideTutorialBanner": True,
            "autoPlayPotg": False,
            "uiAudioVolume": 85,
            "lobbySoundPack": "retro",
            "master": 100,
            "scrollSpeed": 60,
            "inputDevice": "device:Xbox Wireless Controller",
            "hotkeys": {"select_all": "Ctrl+A", "jump_alert": "Space"},
        })

    def test_validate_patch_rejects_bad_types_and_ranges(self):
        bad_cases = [
            [],
            "nope",
            {"hideTutorialBanner": "true"},
            {"autoPlayPotg": "false"},
            {"lobbySoundPack": "unknown"},
            {"uiAudioVolume": 101},
            {"uiAudioVolume": -1},
            {"uiAudioVolume": True},
            {"scrollSpeed": 100},
            {"lobbyViewMode": "grid"},
            {"theme": "UPPERCASE!"},
            {"inputDevice": ""},
            {"inputDevice": "gamepad"},
            {"inputDevice": "device:"},
            {"inputDevice": "device:   "},
            {"inputDevice": "device:bad\nname"},
            {"inputDevice": "device:" + ("x" * 129)},
            {"inputDevice": 123},
            {"hotkeys": ["Ctrl+A"]},
            {"hotkeys": {"select_all": "a" * 40}},
            {"replace": "yes"},
            {"replace": True, "settings": "bad"},
            {"replace": True, "settings": None},
            {"settings": ["not", "a", "dict"]},
            {"settings": 123},
        ]
        for case in bad_cases:
            with self.subTest(case=case):
                patch, _ = settingsdoor.validate_patch(case)
                self.assertIsNone(patch)

    def test_validate_patch_accepts_all_13_canonical_hotkeys_and_future_unknown_keys(self):
        all_13 = {
            "select_all": "Ctrl+A",
            "home_hill": "Ctrl+H",
            "next_ant": "Ctrl+N",
            "prev_ant": "Ctrl+P",
            "stop": "Ctrl+S",
            "health_marks": "Ctrl+L",
            "quick_ping": "G",
            "open_settings": "Ctrl+O",
            "quit_dialog": "Ctrl+Q",
            "vote_wait": "F2",
            "vote_continue": "F3",
            "jump_alert": "Space",
            "screenshot": "F12",
        }
        patch, replace = settingsdoor.validate_patch({"hotkeys": all_13})
        self.assertFalse(replace)
        self.assertEqual(patch, {"hotkeys": all_13})

        # Extra unknown/future hotkey keys (up to MAX_HOTKEY_KEYS) are ignored cleanly rather than 400
        with_future = dict(all_13)
        for i in range(10):
            with_future["future_action_%d" % i] = "Shift+F%d" % ((i % 9) + 1)
        patch2, _ = settingsdoor.validate_patch({"hotkeys": with_future})
        self.assertEqual(patch2, {"hotkeys": all_13})

        # Exceeding MAX_HOTKEY_KEYS (64) is rejected
        too_many = {"future_%d" % i: "A" for i in range(settingsdoor.MAX_HOTKEY_KEYS + 1)}
        patch3, _ = settingsdoor.validate_patch({"hotkeys": too_many})
        self.assertIsNone(patch3)


class SettingsStoreTests(unittest.TestCase):
    def test_sqlite_roundtrip_and_forget(self):
        now = [1_700_000_000.0]
        with tempfile.TemporaryDirectory() as tmp:
            st = SqliteStore(os.path.join(tmp, "hub.db"), clock=lambda: now[0])
            try:
                self.assertIsNone(st.user_settings("1001"))
                updated = st.save_user_settings("1001", '{"hideTutorialBanner":true}')
                self.assertEqual(updated, 1_700_000_000)
                self.assertEqual(st.user_settings("1001"), ('{"hideTutorialBanner":true}', 1_700_000_000))
                now[0] += 60
                updated2 = st.save_user_settings("1001", '{"hideTutorialBanner":true,"master":80}')
                self.assertEqual(updated2, 1_700_000_060)
                self.assertEqual(st.user_settings("1001")[1], 1_700_000_060)
                st.forget("1001")
                self.assertIsNone(st.user_settings("1001"))
            finally:
                st.close()

    def test_mariadb_roundtrip_and_forget(self):
        srv = fake_mariadb.FakeMariaDbServer()
        now = [1_700_000_000.0]
        st = MariaDbStore(
            "mariadb://u:p@127.0.0.1:3306/ants_hub",
            clock=lambda: now[0],
            connect_fn=srv.connect,
        )
        try:
            self.assertIsNone(st.user_settings("2001"))
            updated = st.save_user_settings("2001", '{"theme":"colony-obsidian"}')
            self.assertEqual(updated, 1_700_000_000)
            self.assertEqual(st.user_settings("2001"), ('{"theme":"colony-obsidian"}', 1_700_000_000))
            st.forget("2001")
            self.assertIsNone(st.user_settings("2001"))
        finally:
            st.close()


class SettingsHttpDoorTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.store = SqliteStore(os.path.join(self.tmp.name, "hub.db"), clock=lambda: 1_700_000_000.0)
        self.addCleanup(self.store.close)
        self.cfg = _make_cfg()
        self.sessions = login.DiscordLogin(self.cfg)
        self.hub = server.Hub(self.cfg, self.store, self.sessions, Log(None), limits.Limits())
        self.port = await self.hub.start("127.0.0.1", 0)
        self.addAsyncCleanup(self.hub.stop)
        self.web_token = "a" * 32
        self.desktop_token = "b" * 32
        self.store.add_session(hashlib.sha256(self.web_token.encode()).hexdigest(), "710200300400", "alice", 3600, 10, 100, kind="web")
        self.store.add_session(hashlib.sha256(self.desktop_token.encode()).hexdigest(), "710200300400", "alice", 3600, 10, 100, kind="desktop")

    async def asyncTearDown(self):
        pass

    async def _req(self, method, path, headers=None, body=None):
        def _send():
            conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
            try:
                conn.request(method, path, body=body, headers=headers or {})
                resp = conn.getresponse()
                raw = resp.read().decode("utf-8")
                return resp.status, json.loads(raw)
            finally:
                conn.close()
        return await asyncio.to_thread(_send)

    async def test_web_cookie_and_desktop_bearer_sync(self):
        # Unauthenticated -> 401
        status, _ = await self._req("GET", "/hub/settings", {
            "Origin": self.cfg.origin, "Sec-Fetch-Site": "same-origin",
        })
        self.assertEqual(status, 401)

        # Cross-site browser request -> 403
        status, _ = await self._req("PUT", "/hub/settings", {
            "Origin": "https://evil.example",
            "Sec-Fetch-Site": "cross-site",
            "Cookie": "__Host-ants_hub=" + self.web_token,
            "Content-Type": "application/json",
        }, json.dumps({"hideTutorialBanner": True}))
        self.assertEqual(status, 403)

        # Method not allowed -> 405, query string -> 404
        status, _ = await self._req("POST", "/hub/settings", {
            "Origin": self.cfg.origin, "Sec-Fetch-Site": "same-origin",
        })
        self.assertEqual(status, 405)
        status, _ = await self._req("GET", "/hub/settings?x=1", {
            "Origin": self.cfg.origin, "Sec-Fetch-Site": "same-origin",
        })
        self.assertEqual(status, 404)

        # Web cookie PUT persists preferences
        web_hdrs = {
            "Origin": self.cfg.origin,
            "Sec-Fetch-Site": "same-origin",
            "Cookie": "__Host-ants_hub=" + self.web_token,
            "Content-Type": "application/json",
        }
        status, data = await self._req("PUT", "/hub/settings", web_hdrs, json.dumps({
            "theme": "meadow-morning",
            "hideTutorialBanner": True,
            "master": 75,
            "inputDevice": "kbm",
            "unknownSecret": "dropme",
        }))
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {"theme": "meadow-morning", "hideTutorialBanner": True, "master": 75, "inputDevice": "kbm"})

        # Desktop Bearer GET reads the exact same account's cloud preferences
        desktop_hdrs = {"Authorization": "Bearer " + self.desktop_token}
        status, data = await self._req("GET", "/hub/settings", desktop_hdrs)
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {"theme": "meadow-morning", "hideTutorialBanner": True, "master": 75, "inputDevice": "kbm"})

        # Desktop Bearer partial PUT merges cleanly
        status, data = await self._req(
            "PUT",
            "/hub/settings",
            {**desktop_hdrs, "Content-Type": "application/json"},
            json.dumps({"uiAudioVolume": 90, "inputDevice": "auto"}),
        )
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {
            "theme": "meadow-morning",
            "hideTutorialBanner": True,
            "master": 75,
            "inputDevice": "auto",
            "uiAudioVolume": 90,
        })

        # Malformed non-dict `settings` with `replace: true` returns 400 and does NOT wipe saved settings
        status, _ = await self._req("PUT", "/hub/settings", web_hdrs, json.dumps({"replace": True, "settings": "bad"}))
        self.assertEqual(status, 400)
        status, data = await self._req("GET", "/hub/settings", desktop_hdrs)
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {
            "theme": "meadow-morning",
            "hideTutorialBanner": True,
            "master": 75,
            "inputDevice": "auto",
            "uiAudioVolume": 90,
        })

        # Oversized body -> 413
        status, _ = await self._req("PUT", "/hub/settings", web_hdrs, '{"theme":"' + ("a" * 5000) + '"}')
        self.assertEqual(status, 413)

    async def test_put_settings_accepts_full_13_hotkeys_including_screenshot_and_unknown_keys(self):
        web_hdrs = {
            "Origin": self.cfg.origin,
            "Sec-Fetch-Site": "same-origin",
            "Cookie": "__Host-ants_hub=" + self.web_token,
            "Content-Type": "application/json",
        }
        all_13 = {
            "select_all": "Ctrl+A",
            "home_hill": "Ctrl+H",
            "next_ant": "Ctrl+N",
            "prev_ant": "Ctrl+P",
            "stop": "Ctrl+S",
            "health_marks": "Ctrl+L",
            "quick_ping": "G",
            "open_settings": "Ctrl+O",
            "quit_dialog": "Ctrl+Q",
            "vote_wait": "F2",
            "vote_continue": "F3",
            "jump_alert": "Space",
            "screenshot": "F12",
        }
        payload_with_extra = dict(all_13, future_hotkey_1="Alt+Z", future_hotkey_2="Shift+K")
        status, data = await self._req("PUT", "/hub/settings", web_hdrs, json.dumps({
            "theme": "meadow-morning",
            "hotkeys": payload_with_extra,
        }))
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"]["hotkeys"], all_13)

        # Roundtrip GET confirms "screenshot": "F12" persisted
        status, fetched = await self._req("GET", "/hub/settings", {
            "Origin": self.cfg.origin,
            "Sec-Fetch-Site": "same-origin",
            "Cookie": "__Host-ants_hub=" + self.web_token,
        })
        self.assertEqual(status, 200)
        self.assertEqual(fetched["settings"]["hotkeys"]["screenshot"], "F12")
        self.assertEqual(fetched["settings"]["hotkeys"], all_13)

        # > MAX_HOTKEY_KEYS returns 400
        too_many = {"k%d" % i: "A" for i in range(settingsdoor.MAX_HOTKEY_KEYS + 1)}
        status, err = await self._req("PUT", "/hub/settings", web_hdrs, json.dumps({"hotkeys": too_many}))
        self.assertEqual(status, 400)
        self.assertEqual(err, {"error": "settings"})


class PresenceSlotTests(unittest.TestCase):
    def test_public_play_and_wait_carry_slot_while_private_and_bare_strip_it(self):
        w_play = presence.parse_here({"t": "here", "at": "play", "pub": True, "map": "TREASURE.LVL", "slot": 7}, 1)
        self.assertEqual(w_play.slot, 7)
        row_play = presence.row_of(1, "Alice", False, w_play)
        self.assertEqual(row_play["slot"], 7)

        w_wait = presence.parse_here({"t": "here", "at": "wait", "pub": True, "map": "ISLANDS.LVL", "slot": 12, "n": 2, "of": 4, "code": "room-12"}, 2)
        self.assertEqual(w_wait.slot, 12)
        self.assertEqual(presence.row_of(2, "Bob", False, w_wait)["slot"], 12)

        # Private, solo, look, and muted/young (bare) never expose slot
        w_priv = presence.parse_here({"t": "here", "at": "play", "pub": False, "slot": 7}, 3)
        self.assertIsNone(w_priv.slot)
        self.assertNotIn("slot", presence.row_of(3, "Eve", False, w_priv))

        w_bare = presence.bare(w_play)
        self.assertIsNone(w_bare.slot)
        self.assertNotIn("slot", presence.row_of(4, "Muted", False, w_bare))

        # Invalid slot values are rejected
        for bad_slot in (0, -1, 1000, True, "7"):
            self.assertIsNone(presence.parse_here({"t": "here", "at": "play", "pub": True, "slot": bad_slot}, 5))

    def test_hub_welcome_payload_reports_monotonic_uptime_and_grace(self):
        now = [1000.0]
        with tempfile.TemporaryDirectory() as tmp:
            st = SqliteStore(os.path.join(tmp, "hub.db"), clock=lambda: 1_700_000_000.0)
            try:
                cfg = _make_cfg()
                hub_inst = server.Hub(cfg, st, login.DiscordLogin(cfg), Log(None), limits.Limits(), clock=lambda: now[0])

                class _FakePeer:
                    identity = None

                w0 = hub_inst._welcome_payload(_FakePeer())
                self.assertEqual(w0["uptime"], 0)
                self.assertEqual(w0["join_leave_grace"], 60)
                self.assertTrue(hub_inst.join_leave_grace_active())

                now[0] = 1047.8
                w1 = hub_inst._welcome_payload(_FakePeer())
                self.assertEqual(w1["uptime"], 47)
                self.assertEqual(w1["join_leave_grace"], 60)
                self.assertTrue(hub_inst.join_leave_grace_active())

                now[0] = 1060.0
                self.assertFalse(hub_inst.join_leave_grace_active())
            finally:
                st.close()

    def test_join_leave_grace_config_env_parsing(self):
        self.assertEqual(config.load({}).join_leave_grace_seconds, 60)
        self.assertEqual(config.load({"HUB_JOIN_LEAVE_GRACE_SECONDS": ""}).join_leave_grace_seconds, 60)
        self.assertEqual(config.load({"HUB_JOIN_LEAVE_GRACE_SECONDS": "0"}).join_leave_grace_seconds, 0)
        self.assertEqual(config.load({"HUB_JOIN_LEAVE_GRACE_SECONDS": "120"}).join_leave_grace_seconds, 120)
        self.assertEqual(config.load({"HUB_JOIN_LEAVE_GRACE_SECONDS": "3600"}).join_leave_grace_seconds, 3600)
        # Fallback alias works when primary is unset; primary (including "0") wins when both are set
        self.assertEqual(config.load({"ANTS_HUB_JOIN_LEAVE_GRACE_SECONDS": "90"}).join_leave_grace_seconds, 90)
        self.assertEqual(
            config.load({"HUB_JOIN_LEAVE_GRACE_SECONDS": "0", "ANTS_HUB_JOIN_LEAVE_GRACE_SECONDS": "90"}).join_leave_grace_seconds,
            0,
        )
        for bad in ("-1", "3601", "abc", "12.5"):
            with self.assertRaises(config.ConfigError, msg=bad) as caught:
                config.load({"HUB_JOIN_LEAVE_GRACE_SECONDS": bad})
            self.assertIn("HUB_JOIN_LEAVE_GRACE_SECONDS", str(caught.exception))

    def test_presence_suppresses_join_leave_notices_during_startup_grace_without_delaying_updates(self):
        now = [500.0]
        with tempfile.TemporaryDirectory() as tmp:
            st = SqliteStore(os.path.join(tmp, "hub.db"), clock=lambda: 1_700_000_000.0)
            try:
                cfg = _make_cfg()
                cfg.join_leave_grace_seconds = 60
                lim = limits.Limits(away_seconds=0.0, who_seconds=2.0)
                hub_inst = server.Hub(cfg, st, login.DiscordLogin(cfg), Log(None), lim, clock=lambda: now[0])

                class _FakePeer:
                    def __init__(self, ident):
                        self.identity = ident
                        self.closed = False
                        self.sent = []
                        self.charges = 0

                    def send_text(self, data):
                        self.sent.append(json.loads(data.decode("utf-8")))

                    def charge(self):
                        self.charges += 1

                alice = _FakePeer(session.Identity("1001", "Alice", False))
                bob = _FakePeer(session.Identity("1002", "Bob", False))
                carol = _FakePeer(session.Identity("1003", "Carol", False))
                dave = _FakePeer(session.Identity("1004", "Dave", False))

                # t=0s (inside 60s grace): Alice connects and watches presence -> snapshot has quiet=True + live rows
                hub_inst.chat.peers.add(alice)
                hub_inst.chat.presence.on_who(alice)
                snap0 = alice.sent[-1]
                self.assertEqual(snap0["t"], "who")
                self.assertTrue(snap0["full"])
                self.assertTrue(snap0.get("quiet"))
                self.assertEqual(snap0["n"], 1)
                self.assertEqual([r["name"] for r in snap0["rows"]], ["Alice"])

                # t=10s (still inside grace): Bob reconnects -> live diff updates immediately AND carries quiet=True
                now[0] = 510.0
                hub_inst.chat.peers.add(bob)
                hub_inst.chat.presence.flush(now[0])
                diff_join = alice.sent[-1]
                self.assertFalse(diff_join["full"])
                self.assertTrue(diff_join.get("quiet"))
                self.assertEqual(diff_join["n"], 2)
                self.assertEqual([r["name"] for r in diff_join["rows"]], ["Bob"])

                # t=20s (still inside grace): Bob leaves -> gone list updates immediately AND carries quiet=True
                now[0] = 520.0
                bob.closed = True
                hub_inst.chat.peers.discard(bob)
                hub_inst.chat.presence.flush(now[0])
                diff_leave = alice.sent[-1]
                self.assertTrue(diff_leave.get("quiet"))
                self.assertEqual(diff_leave["n"], 1)
                self.assertEqual(len(diff_leave["gone"]), 1)

                # t=60s (grace expired): cached snapshot must NOT carry stale quiet=True for a late watcher
                now[0] = 560.0
                hub_inst.chat.peers.add(carol)
                hub_inst.chat.presence.on_who(carol)
                snap_after = carol.sent[-1]
                self.assertTrue(snap_after["full"])
                self.assertNotIn("quiet", snap_after)

                # t=65s (after grace): Dave joins -> diff omits quiet so clients emit normal join announcement
                now[0] = 565.0
                hub_inst.chat.peers.add(dave)
                hub_inst.chat.presence.flush(now[0])
                diff_after = alice.sent[-1]
                self.assertNotIn("quiet", diff_after)
                self.assertEqual(diff_after["n"], 3)
                self.assertIn("Dave", [r["name"] for r in diff_after["rows"]])
            finally:
                st.close()

    def test_presence_grace_disabled_when_zero(self):
        now = [500.0]
        with tempfile.TemporaryDirectory() as tmp:
            st = SqliteStore(os.path.join(tmp, "hub.db"), clock=lambda: 1_700_000_000.0)
            try:
                cfg = _make_cfg()
                cfg.join_leave_grace_seconds = 0
                hub_inst = server.Hub(cfg, st, login.DiscordLogin(cfg), Log(None), limits.Limits(away_seconds=0.0), clock=lambda: now[0])

                class _FakePeer:
                    def __init__(self, ident):
                        self.identity = ident
                        self.closed = False
                        self.sent = []

                    def send_text(self, data):
                        self.sent.append(json.loads(data.decode("utf-8")))

                alice = _FakePeer(session.Identity("1001", "Alice", False))
                hub_inst.chat.peers.add(alice)
                self.assertFalse(hub_inst.join_leave_grace_active())
                self.assertEqual(hub_inst._welcome_payload(alice)["join_leave_grace"], 0)
                hub_inst.chat.presence.on_who(alice)
                self.assertNotIn("quiet", alice.sent[-1])
            finally:
                st.close()


if __name__ == "__main__":
    unittest.main()
