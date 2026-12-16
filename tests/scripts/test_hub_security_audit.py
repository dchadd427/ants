#!/usr/bin/env python3
"""Red-team security audit regression tests for Issue #62.

Verifies fail-closed behavior across:
  - hub/login.py same_origin when cfg.origin is empty
  - hub/aidoor.py key_door empty-origin rejection and async secret warmup
  - hub/admindoor.py fail-closed behavior when admin secrets/owner/bot token are unset or sample,
    and rejection of non-web (desktop Bearer) sessions at admin doors
  - tools/serve_web.py path confinement (Windows drive-relative paths, traversal, symlinks)
"""
import asyncio
import json
import os
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, REPO)
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(REPO, "tools"))

import hub_client as hc  # noqa: E402
import hub_rig  # noqa: E402
import serve_web  # noqa: E402
from hub import login as loginmod  # noqa: E402

SECRET = "audit-gate-key-7f3a91c2e4b08d56-k"
SAMPLE_SECRET = "canary-gate-key-5d8f0c1e7a9b4263-q"
OWNER = "9200000000000001"
PLAIN = "9200000000000002"


class FakeReq:
    def __init__(self, method="GET", path="/", headers=None):
        self.method = method
        self.path = path
        self.headers = {k.lower(): v for k, v in (headers or {}).items()}

    def split(self):
        path, _, query = self.path.partition("?")
        return path, query


class LoginSameOriginFailClosed(unittest.TestCase):
    def _door_with_origin(self, origin):
        door = object.__new__(loginmod.DiscordLogin)
        door.cfg = type("Cfg", (), {"origin": origin})()
        return door

    def test_empty_cfg_origin_rejects_empty_and_missing_origin(self):
        door = self._door_with_origin("")
        self.assertFalse(door.same_origin(FakeReq("POST", headers={"origin": "", "sec-fetch-site": "same-origin"}), True))
        self.assertFalse(door.same_origin(FakeReq("GET", headers={"origin": "", "sec-fetch-site": "same-origin"}), False))
        self.assertFalse(door.same_origin(FakeReq("GET", headers={"sec-fetch-site": "same-origin"}), False))

    def test_valid_cfg_origin_enforces_exact_match_and_fetch_site(self):
        door = self._door_with_origin("https://play.playants.org")
        self.assertTrue(door.same_origin(FakeReq("POST", headers={"origin": "https://play.playants.org", "sec-fetch-site": "same-origin"}), True))
        self.assertFalse(door.same_origin(FakeReq("POST", headers={"origin": "https://evil.example", "sec-fetch-site": "same-origin"}), True))
        self.assertFalse(door.same_origin(FakeReq("POST", headers={"origin": "", "sec-fetch-site": "same-origin"}), True))
        self.assertFalse(door.same_origin(FakeReq("POST", headers={"origin": "https://play.playants.org", "sec-fetch-site": "cross-site"}), True))
        self.assertTrue(door.same_origin(FakeReq("GET", headers={"sec-fetch-site": "same-origin"}), False))
        self.assertFalse(door.same_origin(FakeReq("GET", headers={"origin": "", "sec-fetch-site": "same-origin"}), False))


class AiDoorSecurityAudit(unittest.TestCase):
    def test_key_door_rejects_empty_origin_when_cfg_origin_empty(self):
        with hub_rig.Rig(env={}) as rig:
            rig.hub.cfg.origin = ""
            req = FakeReq("POST", "/hub/ai/v1/call", headers={"origin": "", "content-type": "application/json"})

            async def run():
                return await rig.hub.ai.key_door(req, None, "198.51.100.1", "/hub/ai/v1/call", 2, lambda: None)

            raw = asyncio.run_coroutine_threadsafe(run(), rig.loop).result(5)
            self.assertIn(b"403 ", raw.splitlines()[0])
            body = json.loads(raw.split(b"\r\n\r\n", 1)[1].decode("utf-8"))
            self.assertEqual(body["error"], "origin")

    def test_ai_page_calls_ensure_secret_async_before_csrf_token(self):
        with hub_rig.Rig(env={"ANTS_HUB_AI_KEYS": "on"}) as rig:
            rig.call(rig.store.set_profile, PLAIN, "pat.plain", "", 1000)
            called = []
            orig_ensure = rig.hub.ensure_secret_async

            async def spy_ensure():
                called.append(True)
                await orig_ensure()

            rig.hub.ensure_secret_async = spy_ensure
            headers = [
                ("Origin", hc.SITE),
                ("Sec-Fetch-Site", "same-origin"),
                ("X-Hub-Test-Login", "%s:pat.plain" % PLAIN),
                ("X-Client-Address", "198.51.100.42"),
            ]
            r = hc.request(rig.port, "GET", "/hub/ai/keys", headers)
            self.assertEqual(r.status, 200)
            self.assertTrue(called, "ensure_secret_async must be awaited before deriving CSRF token")
            data = json.loads(r.body.decode("utf-8"))
            self.assertTrue(data["ok"])
            self.assertEqual(len(data["csrf"]), 64)


class AdminDoorFailClosedAudit(unittest.TestCase):
    def test_admin_gate_closed_when_secret_unset_or_sample(self):
        for env in ({}, {"ANTS_ADMIN_GATE_SECRET": ""}, {"ANTS_ADMIN_GATE_SECRET": "too-short"}, {"ANTS_ADMIN_GATE_SECRET": SAMPLE_SECRET}):
            with hub_rig.Rig(owner=OWNER, env=env) as rig:
                rig.call(rig.store.set_profile, OWNER, "olive.owner", "", 1000)
                r = hc.request(
                    rig.port,
                    "GET",
                    "/hub/admin/gate",
                    [("X-Hub-Test-Login", "%s:olive.owner" % OWNER), ("X-Client-Address", "198.51.100.10")],
                )
                self.assertEqual(r.status, 503, "expected fail-closed 503 for env=%r" % (env,))

    def test_admin_gate_denies_all_when_owner_and_bot_token_unset(self):
        with hub_rig.Rig(owner="", env={"ANTS_ADMIN_GATE_SECRET": SECRET}) as rig:
            rig.call(rig.store.set_profile, PLAIN, "pat.plain", "", 1000)
            r = hc.request(
                rig.port,
                "GET",
                "/hub/admin/gate",
                [("X-Hub-Test-Login", "%s:pat.plain" % PLAIN), ("X-Client-Address", "198.51.100.11")],
            )
            self.assertEqual(r.status, 403)

    def test_admin_gate_rejects_desktop_bearer_session(self):
        with hub_rig.Rig(owner=OWNER, env={"ANTS_ADMIN_GATE_SECRET": SECRET}) as rig:
            rig.call(rig.store.set_profile, OWNER, "olive.owner", "", 1000)
            orig_identify = rig.hub.identify

            async def desktop_identify(headers):
                who = await orig_identify(headers)
                if who is not None:
                    who = who._replace(kind="desktop")
                return who

            rig.hub.identify = desktop_identify
            r = hc.request(
                rig.port,
                "GET",
                "/hub/admin/gate",
                [("X-Hub-Test-Login", "%s:olive.owner" % OWNER), ("X-Client-Address", "198.51.100.12")],
            )
            self.assertEqual(r.status, 401)


class ServeWebPathConfinement(unittest.TestCase):
    def test_safe_child_file_blocks_traversal_colons_and_symlinks(self):
        with tempfile.TemporaryDirectory() as tmp:
            maps_dir = os.path.join(tmp, "maps")
            os.makedirs(maps_dir)
            good_map = os.path.join(maps_dir, "TINY.LVL")
            outside = os.path.join(tmp, "secret.lvl")
            with open(good_map, "wb") as f:
                f.write(b"good")
            with open(outside, "wb") as f:
                f.write(b"secret")

            self.assertEqual(serve_web.safe_child_file(maps_dir, "TINY.LVL"), os.path.realpath(good_map))
            for bad in ("../secret.lvl", "..\\secret.lvl", "C:secret.lvl", "D:TINY.LVL", "sub/TINY.LVL", "TINY.LVL\x00.txt", ".", "..", ""):
                self.assertIsNone(serve_web.safe_child_file(maps_dir, bad), "must reject %r" % (bad,))
            self.assertIsNone(serve_web.MAP_FILE.fullmatch("C:secret.lvl"))
            self.assertIsNotNone(serve_web.MAP_FILE.fullmatch("TINY.LVL"))

            link_path = os.path.join(maps_dir, "escape.lvl")
            try:
                os.symlink(outside, link_path)
            except (OSError, NotImplementedError):
                return
            self.assertIsNone(serve_web.safe_child_file(maps_dir, "escape.lvl"))


if __name__ == "__main__":
    unittest.main()
