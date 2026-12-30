import re
import sys
import unittest
from pathlib import Path
from unittest import mock
from urllib.parse import parse_qs, urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from hub import config, limits, turnstile
import hub_client as hc
import hub_rig


class SiteverifyTests(unittest.TestCase):
    @mock.patch.object(turnstile.client, "HTTPSConnection")
    def test_post_body_and_timeout(self, connection):
        conn = connection.return_value
        response = conn.getresponse.return_value
        response.status = 200
        response.read.return_value = b'{"success":true}'
        self.assertEqual(turnstile.siteverify("test-private", "a+b"), {"success": True})
        connection.assert_called_once_with("challenges.cloudflare.com", timeout=3)
        method, path, body, headers = conn.request.call_args.args
        self.assertEqual((method, path), ("POST", "/turnstile/v0/siteverify"))
        self.assertEqual(parse_qs(body), {"secret": ["test-private"], "response": ["a+b"]})
        self.assertEqual(headers["Content-Type"], "application/x-www-form-urlencoded")
        conn.close.assert_called_once()
        turnstile.siteverify("test-private", "a+b", "2001:db8::7")
        self.assertEqual(parse_qs(conn.request.call_args.args[2])["remoteip"], ["2001:db8::7"])


class AdmissionTests(unittest.TestCase):
    def setUp(self):
        self.env = {
            "ANTS_TURNSTILE_SITE_KEY": "test-public",
            "ANTS_TURNSTILE_SECRET_KEY": "test-private",
            "TURNSTILE_GUEST_TTL_SEC": "60",
        }
        self.verify = self.enterContext(mock.patch.object(turnstile, "siteverify"))
        self.verify.return_value = dict(success=True, action="guest", hostname=urlsplit(hc.SITE).hostname)
        self.rig = self.enterContext(hub_rig.Rig(env=self.env))
        self.gate = self.rig.hub.admission

    def call(self, method="GET", path="/hub/config", **headers):
        return hc.request(self.rig.port, method, path, {"Origin": hc.SITE, **headers})

    def test_verify_sends_full_ipv6_address_instead_of_rate_limit_prefix(self):
        response = self.call("POST", **{"X-Turnstile-Token": "answer", "X-Client-Address": "2001:db8::7"})
        self.assertEqual(response.status, 204)
        self.verify.assert_called_once_with("test-private", "answer", "2001:db8::7")

    def test_guest_refresh_and_exemption(self):
        self.assertEqual(self.call().json(), {"turnstileSiteKey": "test-public"})
        game = "/hub/game/gate"
        self.assertEqual(self.call(path=game).status, 403)
        self.assertEqual(self.call(path=game, **{"X-Hub-Test-Login": "123456789012345678:alice"}).status, 204)
        response = self.call("POST", **{"X-Turnstile-Token": "answer"})
        self.assertEqual(response.status, 204)
        self.verify.assert_called_once_with("test-private", "answer", "127.0.0.1")
        cookie = response.get("set-cookie")
        self.assertIn("HttpOnly", cookie)
        headers = {"X-Ants-Guest": re.search("=([a-f0-9]+);", cookie)[1]}
        self.assertFalse(self.call(**headers).json()["turnstileSiteKey"])
        self.assertEqual(self.call(path=game, **headers).status, 204)
        self.assertEqual(self.call(path=game, **{"X-Ants-Guest": "wrong"}).status, 403)
        expiry = self.gate.clock() + 60
        self.gate.clock = lambda: expiry
        self.assertEqual(self.call(path=game, **headers).status, 403)
        self.assertTrue(self.call(**headers).json()["turnstileSiteKey"])
        renewed = self.call("POST", **{"X-Turnstile-Token": "fresh"})
        self.assertEqual(renewed.status, 204)
        self.assertNotEqual(cookie, renewed.get("set-cookie"))

    def test_missing_invalid_expired_timeout_and_rate(self):
        self.assertEqual(self.call("POST").status, 403)
        self.verify.assert_not_called()
        self.verify.side_effect = [{"success": False}, {"success": False, "error-codes": ["timeout-or-duplicate"]},
                                   TimeoutError(), {"success": True, "action": "login", "hostname": self.gate.hostname}]
        for code in (403, 403, 503, 403):
            self.assertEqual(self.call("POST", **{"X-Turnstile-Token": "answer"}).status, code)
        for _ in range(5):
            self.assertEqual(self.call("POST").status, 403)
        self.assertEqual(self.call("POST").status, 429)

    def test_either_missing_key_disables(self):
        for key in ("ANTS_TURNSTILE_SITE_KEY", "ANTS_TURNSTILE_SECRET_KEY"):
            cfg = config.load(dict(self.env, **{key: ""}))
            gate = turnstile.Admission(lambda: 0, cfg, limits.Limits())
            self.assertFalse(gate.site)
            gate.join({"origin": hc.SITE}, "client", None)
        self.verify.assert_not_called()

    def test_chat_burst_shared_by_address(self):
        chat = self.rig.hub.chat
        guest = mock.Mock(identity=None, key="a", guest_mute_until=0)
        for _ in range(10):
            self.assertIsNone(chat.guest_refusal(guest, "say"))
        second = mock.Mock(identity=None, key="a", guest_mute_until=0)
        self.assertEqual(chat.guest_refusal(second, "react"), "rate")
        self.assertIsNone(chat.guest_refusal(second, "ping"))
        second.key = "b"
        self.assertIsNone(chat.guest_refusal(second, "whisper"))

    def test_independent_windows(self):
        now = 0
        self.gate.clock = lambda: now
        for _ in range(5):
            self.assertTrue(self.gate.register("a"))
        self.assertFalse(self.gate.register("a"))
        self.assertTrue(self.gate.register("b"))
        for _ in range(32):
            self.gate.join({}, "a", None)
        with self.assertRaises(turnstile.http.HttpError) as error:
            self.gate.join({}, "a", None)
        self.assertEqual(error.exception.status, 429)
        now = 60
        self.gate.join({}, "a", None)
        self.assertFalse(self.gate.register("a"))
        now = 3600
        self.assertTrue(self.gate.register("a"))
        window = limits.SlidingWindow(2, 10)
        self.assertEqual([window.take("a", t) for t in (1, 8, 10, 11, 12)], [True, True, False, True, False])
