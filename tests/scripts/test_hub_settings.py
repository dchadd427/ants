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

from hub import config, limits, login, presence, server, settingsdoor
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
            "uiAudioVolume": 85,
            "master": 100,
            "scrollSpeed": 60,
            "hotkeys": {"select_all": "Ctrl+A", "unknown_act": "X"},
            "gameBinaryPath": "C:/evil.exe",
            "unknownField": 123,
        })
        self.assertFalse(replace)
        self.assertEqual(patch, {
            "theme": "meadow-morning",
            "lobbyViewMode": "list",
            "hideTutorialBanner": True,
            "uiAudioVolume": 85,
            "master": 100,
            "scrollSpeed": 60,
            "hotkeys": {"select_all": "Ctrl+A"},
        })

    def test_validate_patch_rejects_bad_types_and_ranges(self):
        bad_cases = [
            [],
            "nope",
            {"hideTutorialBanner": "true"},
            {"uiAudioVolume": 101},
            {"uiAudioVolume": -1},
            {"uiAudioVolume": True},
            {"scrollSpeed": 100},
            {"lobbyViewMode": "grid"},
            {"theme": "UPPERCASE!"},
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
            "unknownSecret": "dropme",
        }))
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {"theme": "meadow-morning", "hideTutorialBanner": True, "master": 75})

        # Desktop Bearer GET reads the exact same account's cloud preferences
        desktop_hdrs = {"Authorization": "Bearer " + self.desktop_token}
        status, data = await self._req("GET", "/hub/settings", desktop_hdrs)
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {"theme": "meadow-morning", "hideTutorialBanner": True, "master": 75})

        # Desktop Bearer partial PUT merges cleanly
        status, data = await self._req(
            "PUT",
            "/hub/settings",
            {**desktop_hdrs, "Content-Type": "application/json"},
            json.dumps({"uiAudioVolume": 90}),
        )
        self.assertEqual(status, 200)
        self.assertEqual(data["settings"], {
            "theme": "meadow-morning",
            "hideTutorialBanner": True,
            "master": 75,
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
            "uiAudioVolume": 90,
        })

        # Oversized body -> 413
        status, _ = await self._req("PUT", "/hub/settings", web_hdrs, '{"theme":"' + ("a" * 5000) + '"}')
        self.assertEqual(status, 413)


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

    def test_hub_welcome_payload_reports_monotonic_uptime(self):
        now = [1000.0]
        with tempfile.TemporaryDirectory() as tmp:
            st = SqliteStore(os.path.join(tmp, "hub.db"), clock=lambda: 1_700_000_000.0)
            try:
                cfg = _make_cfg()
                hub_inst = server.Hub(cfg, st, login.DiscordLogin(cfg), Log(None), limits.Limits(), clock=lambda: now[0])

                class _FakePeer:
                    identity = None

                self.assertEqual(hub_inst._welcome_payload(_FakePeer())["uptime"], 0)
                now[0] = 1047.8
                self.assertEqual(hub_inst._welcome_payload(_FakePeer())["uptime"], 47)
            finally:
                st.close()


if __name__ == "__main__":
    unittest.main()
