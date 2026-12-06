#!/usr/bin/env python3
"""Native desktop Discord OAuth handoff and Bearer /hub/ws tests for hub/login.py and hub/server.py."""
import json
import os
import re
import sys
import unittest
import urllib.parse

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, REPO)
sys.path.insert(0, HERE)
import hub_client as hc  # noqa: E402
from hub import namepass as namepassmod  # noqa: E402
from test_hub_login import LoginTest, OLD, you_without_the_key  # noqa: E402

GATE_SECRET = "desktop-test-gate-secret-0123456789abcdef"


class TheDesktopHandoff(LoginTest):
    env = {"ANTS_ADMIN_GATE_SECRET": GATE_SECRET}

    def desktop_call(self, method, path, body=None, headers=None, address="198.51.100.77"):
        pairs = [("X-Client-Address", address)]
        if headers:
            pairs.extend(headers.items() if isinstance(headers, dict) else headers)
        raw = b""
        if body is not None:
            raw = body if isinstance(body, bytes) else json.dumps(body, separators=(",", ":")).encode("utf-8")
            if not any(k.lower() == "content-type" for k, _ in pairs):
                pairs.append(("Content-Type", "application/json"))
            pairs.append(("Content-Length", str(len(raw))))
        return hc.request(self.rig.port, method, path, pairs, body=raw, send_length=(body is None and method == "POST"))

    def start_desktop(self, address="198.51.100.77"):
        r = self.desktop_call("POST", "/hub/desktop/start", address=address)
        self.assertEqual(r.status, 200, r.text())
        return json.loads(r.body)

    def complete_in_browser(self, login_url, visitor=None):
        v = visitor or self.visitor()
        parts = urllib.parse.urlsplit(login_url)
        step1 = v.call("GET", parts.path + "?" + parts.query, site="none")
        self.assertEqual(step1.status, 302, step1.text())
        back = v.at_discord(step1.get("location"))
        return v, v.callback(back)

    def test_full_desktop_handoff_protocol29_pass_and_bearer_ws(self):
        started = self.start_desktop()
        self.assertRegex(started["poll_token"], r"^[0-9a-f]{64}$")
        self.assertEqual(started["expires_in"], 300)
        self.assertTrue(started["login_url"].startswith(hc.SITE + "/hub/login?desktop="))

        # Pending before browser callback
        pending = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]})
        self.assertEqual((pending.status, json.loads(pending.body)), (200, {"done": False}))

        # Existing browser login cookie must not be overwritten or revoked by desktop handoff
        browser_user = self.member((OLD, "maple.leaf"))
        browser_cookie_before = browser_user.jar.header()

        _, done_page = self.complete_in_browser(started["login_url"], visitor=browser_user)
        self.assertEqual(done_page.status, 200)
        self.assertIn("Signed in", done_page.text())
        self.assertIn("return to Ants", done_page.text())
        self.assertIn("default-src 'none'", done_page.get("content-security-policy"))
        self.assertEqual(browser_user.jar.header(), browser_cookie_before)

        # Single-use poll returns session token + you + Protocol 29 name_pass
        picked = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]})
        self.assertEqual(picked.status, 200, picked.text())
        data = json.loads(picked.body)
        self.assertTrue(data["done"])
        token = data["token"]
        self.assertRegex(token, r"^[0-9a-f]{32}$")
        self.assertNotIn(token, done_page.text())
        self.assertNotIn(started["poll_token"], done_page.text())
        self.assertEqual(you_without_the_key(data["you"]), {"name": "maple.leaf", "mod": False, "role": "none"})
        self.assertEqual(data["play"]["name"], "maple.leaf")
        self.assertRegex(data["play"]["pass"], r"^[1-9][0-9]{0,11}\.[0-9a-f]{32}$")
        expected_maker = namepassmod.Maker(GATE_SECRET)
        exp_str = data["play"]["pass"].split(".")[0]
        self.assertEqual(data["play"]["pass"], expected_maker.make("maple.leaf", int(exp_str) - namepassmod.SECONDS))
        self.assertTrue(expected_maker.check("maple.leaf", data["play"]["pass"], int(exp_str) - namepassmod.SECONDS))

        # Second poll with same poll_token must fail 404 (single-use wiped)
        replay = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]})
        self.assertEqual(replay.status, 404)

        # GET /hub/desktop/me validates Bearer and refreshes play.pass
        me = self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + token})
        self.assertEqual(me.status, 200)
        me_data = json.loads(me.body)
        self.assertEqual(me_data["login"], True)
        self.assertEqual(me_data["play"]["name"], "maple.leaf")
        self.assertRegex(me_data["play"]["pass"], r"^[1-9][0-9]{0,11}\.[0-9a-f]{32}$")

        # Native guest /hub/ws (no Origin, no Cookie, no Sec-Fetch-Site, no Authorization) is strictly read-only
        guest = hc.Client(self.rig.port, origin=None)
        self.clients.append(guest)
        self.assertTrue(guest.ok, guest.status)
        guest_welcome = guest.recv_json()
        self.assertIsNone(guest_welcome["you"])
        guest.say("guest cannot write")
        reply = guest.recv_reply()
        self.assertEqual((reply["t"], reply["code"]), ("err", "login"))

        # Native authenticated /hub/ws via Authorization: Bearer
        desktop = hc.Client(self.rig.port, origin=None, headers={"Authorization": "Bearer " + token})
        self.clients.append(desktop)
        self.assertTrue(desktop.ok, desktop.status)
        desktop_welcome = desktop.recv_json()
        self.assertEqual(you_without_the_key(desktop_welcome["you"]), {"name": "maple.leaf", "mod": False, "role": "none"})
        desktop.say("hello from native desktop")
        self.assertEqual(guest.wait_line()["text"], "hello from native desktop")

        # Browser handshake carrying Origin MUST ignore Bearer token (cookie-only for browsers)
        browser_bearer = hc.Client(self.rig.port, origin=hc.SITE, headers={"Sec-Fetch-Site": "same-origin", "Authorization": "Bearer " + token})
        self.clients.append(browser_bearer)
        self.assertTrue(browser_bearer.ok)
        self.assertIsNone(browser_bearer.recv_json()["you"])

        # POST /hub/desktop/logout revokes session and closes desktop socket cleanly
        out = self.desktop_call("POST", "/hub/desktop/logout", headers={"Authorization": "Bearer " + token})
        self.assertEqual((out.status, json.loads(out.body)), (200, {"ok": True}))
        self.assertEqual(desktop.expect_close(3), 1000)
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + token}).status, 401)
        # Browser session stays alive!
        self.assertEqual(browser_user.call("GET", "/hub/me").status, 200)
        self.assertIsNotNone(json.loads(browser_user.call("GET", "/hub/me").body)["you"])

        # Zero secrets or raw tokens in logs
        logs = self.rig.log_text.getvalue()
        for secret in (token, started["poll_token"], GATE_SECRET, data["play"]["pass"], "maple.leaf"):
            self.assertNotIn(secret, logs)

    def test_desktop_routes_reject_browser_headers_bad_inputs_and_enforce_ttls_and_rate_limits(self):
        # Browser headers (Origin, Sec-Fetch-Site, Cookie) rejected 403 on all 4 desktop routes
        for method, path, body in (
            ("POST", "/hub/desktop/start", None),
            ("POST", "/hub/desktop/poll", {"poll_token": "a" * 64}),
            ("GET", "/hub/desktop/me", None),
            ("POST", "/hub/desktop/logout", None),
        ):
            for bad in ({"Origin": hc.SITE}, {"Sec-Fetch-Site": "same-origin"}, {"Cookie": "__Host-ants_hub=" + "a" * 32}):
                r = self.desktop_call(method, path, body=body, headers=bad, address="198.51.100.80")
                self.assertEqual(r.status, 403, (path, bad))

        # Missing/bad Bearer returns 401
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me").status, 401)
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer short"}).status, 401)
        self.assertEqual(self.desktop_call("POST", "/hub/desktop/logout").status, 401)

        # Invalid desktop code on /hub/login returns calm 400 expired page
        v = self.visitor()
        bad_code = v.call("GET", "/hub/login?desktop=" + "0" * 32, site="none")
        self.assert_page(bad_code, 400, "That login has run out")

        # Pickup TTL expiry (60s) expires completed unpicked desktop login
        started = self.start_desktop(address="198.51.100.81")
        _, done_page = self.complete_in_browser(started["login_url"])
        self.assertEqual(done_page.status, 200)
        self.tick(65)
        expired = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address="198.51.100.81")
        self.assertEqual(expired.status, 404)

        # Rate limit on /hub/desktop/start (10 burst per IP)
        statuses = [self.desktop_call("POST", "/hub/desktop/start", address="198.51.100.82").status for _ in range(12)]
        self.assertEqual(statuses[:10], [200] * 10)
        self.assertEqual(statuses[10:], [429, 429])


if __name__ == "__main__":
    unittest.main()
