#!/usr/bin/env python3
"""Tests for Hub account-tied active-match storage and HTTP doors (Issue #90)."""
import json
import os
import re
import sys
import tempfile
import unittest
import urllib.parse

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, REPO)
sys.path.insert(0, HERE)

import hub_client as hc  # noqa: E402
from hub.store.base import ActiveMatch  # noqa: E402
from hub.store.sqlite import Store  # noqa: E402
from login_flow import Visitor  # noqa: E402
from test_hub_login import LoginTest, OLD  # noqa: E402

OTHER = str(int(OLD) + 1)
KEY_A = "a1b2c3d4e5f60718293a4b5c6d7e8f90"
KEY_B = "908f7e6d5c4b3a291807f6e5d4c3b2a1"


class ActiveMatchStoreTests(unittest.TestCase):
    def test_sqlite_active_match_crud_ttl_purge_and_forget(self):
        clock_now = [1_700_000_000]
        with tempfile.TemporaryDirectory() as td:
            db_path = os.path.join(td, "hub.sqlite")
            st = Store(db_path, clock=lambda: clock_now[0])
            try:
                now = clock_now[0]
                acct = "discord:1001"
                other = "discord:1002"

                self.assertIsNone(st.active_match_get(acct))

                rec = st.active_match_set(
                    acct,
                    room="L01",
                    seat=1,
                    seat_key=KEY_A,
                    server="wss://play.playants.org/ws",
                    map_name="TREASURE.LVL",
                    ttl_seconds=2100,
                )
                self.assertIsInstance(rec, ActiveMatch)
                self.assertEqual(rec.room, "L01")
                self.assertEqual(rec.seat, 1)
                self.assertEqual(rec.seat_key, KEY_A)
                self.assertEqual(rec.expires, now + 2100)
                # Seat key must never appear in repr()
                self.assertNotIn(KEY_A, repr(rec))
                self.assertEqual(repr(rec), "<ActiveMatch L01:1>")

                # Cross-account isolation
                self.assertIsNone(st.active_match_get(other))
                clock_now[0] = now + 60
                fetched = st.active_match_get(acct)
                self.assertEqual(fetched, rec)

                # Conditional delete: mismatched room or key does NOT delete
                self.assertFalse(st.active_match_delete(acct, room="L99"))
                self.assertFalse(st.active_match_delete(acct, seat_key=KEY_B))
                self.assertIsNotNone(st.active_match_get(acct))

                # Matching conditional delete removes it
                self.assertTrue(st.active_match_delete(acct, room="L01", seat_key=KEY_A))
                self.assertIsNone(st.active_match_get(acct))

                # Expiry and purge
                clock_now[0] = now
                st.active_match_set(acct, room="L02", seat=0, seat_key=KEY_B, server="", map_name="", ttl_seconds=100)
                clock_now[0] = now + 100
                self.assertIsNone(st.active_match_get(acct))
                clock_now[0] = now + 200
                st.purge()
                clock_now[0] = now
                self.assertIsNone(st.active_match_get(acct))

                # Forget account removes active match
                clock_now[0] = now + 300
                st.active_match_set(acct, room="L03", seat=2, seat_key=KEY_A, server="", map_name="", ttl_seconds=2100)
                self.assertIsNotNone(st.active_match_get(acct))
                st.forget(acct)
                self.assertIsNone(st.active_match_get(acct))
            finally:
                st.close()


class WebActiveMatchDoorTests(LoginTest):
    def api_call(
        self,
        visitor,
        method,
        body=None,
        origin=hc.SITE,
        site="same-origin",
        csrf="1",
        cookies=True,
        extra_headers=None,
    ):
        pairs = []
        if visitor and visitor.address:
            pairs.append(("X-Client-Address", visitor.address))
        if visitor and cookies and visitor.jar.header():
            pairs.append(("Cookie", visitor.jar.header()))
        if origin is not None:
            pairs.append(("Origin", origin))
        if site is not None:
            pairs.append(("Sec-Fetch-Site", site))
        if csrf is not None:
            pairs.append(("X-Ants-Active-Match", csrf))
        if extra_headers:
            pairs.extend(extra_headers)
        raw = b""
        if body is not None:
            raw = body if isinstance(body, bytes) else json.dumps(body, separators=(",", ":")).encode("utf-8")
            if not any(k.lower() == "content-type" for k, _ in pairs):
                pairs.append(("Content-Type", "application/json"))
            pairs.append(("Content-Length", str(len(raw))))
        r = hc.request(
            self.rig.port,
            method,
            "/hub/active-match",
            pairs,
            body=raw,
            send_length=(body is None and method in ("POST", "DELETE")),
        )
        if visitor:
            visitor.jar.update(r)
        return r

    def test_web_active_match_auth_csrf_isolation_and_lifecycle(self):
        # Missing Sec-Fetch-Site fails closed with 403
        r_no_site = hc.request(self.rig.port, "GET", "/hub/active-match", [("X-Client-Address", "198.51.100.10")])
        self.assertEqual(r_no_site.status, 403)
        self.assertEqual(r_no_site.get("cache-control"), "no-store")

        # Unauthenticated same-origin GET fails closed with 401
        r_unauth = hc.request(
            self.rig.port,
            "GET",
            "/hub/active-match",
            [("X-Client-Address", "198.51.100.10"), ("Sec-Fetch-Site", "same-origin")],
        )
        self.assertEqual(r_unauth.status, 401)
        self.assertEqual(r_unauth.get("cache-control"), "no-store")

        alice = self.member((OLD, "alice.ant"))
        bob = self.member((OTHER, "bob.ant"))

        # Empty initially
        r0 = self.api_call(alice, "GET", origin=None, csrf=None)
        self.assertEqual(r0.status, 200, r0.text())
        self.assertEqual(r0.get("cache-control"), "no-store")
        self.assertEqual(json.loads(r0.body), {"match": None})

        payload = {
            "room": "L07",
            "seat": 2,
            "seat_key": KEY_A,
            "server": "wss://play.playants.org/ws",
            "map": "TREASURE.LVL",
        }

        # CSRF & Origin guards on POST
        self.assertEqual(self.api_call(alice, "POST", body=payload, csrf=None).status, 403)
        self.assertEqual(self.api_call(alice, "POST", body=payload, origin="https://evil.example").status, 403)
        self.assertEqual(self.api_call(alice, "POST", body=payload, origin=None).status, 403)
        self.assertEqual(self.api_call(alice, "POST", body=payload, site="cross-site").status, 403)

        # Reject Authorization header on web route
        r_auth_hdr = self.api_call(
            alice, "GET", origin=None, csrf=None, extra_headers=[("Authorization", "Bearer " + KEY_A)]
        )
        self.assertEqual(r_auth_hdr.status, 403)

        # Validation failures
        self.assertEqual(self.api_call(alice, "POST", body={**payload, "room": "../bad"}).status, 400)
        self.assertEqual(self.api_call(alice, "POST", body={**payload, "seat": 4}).status, 400)
        self.assertEqual(self.api_call(alice, "POST", body={**payload, "seat_key": "0" * 32}).status, 400)
        self.assertEqual(self.api_call(alice, "POST", body={**payload, "seat_key": "short"}).status, 400)
        self.assertEqual(self.api_call(alice, "POST", body={**payload, "extra": 1}).status, 400)

        # Valid POST saves active match
        r_save = self.api_call(alice, "POST", body=payload)
        self.assertEqual(r_save.status, 200, r_save.text())
        self.assertEqual(r_save.get("cache-control"), "no-store")
        saved = json.loads(r_save.body)
        self.assertTrue(saved["ok"])
        self.assertEqual(saved["expires"] - saved["updated"], 2100)

        # Alice reads it back
        r_get = self.api_call(alice, "GET", origin=None, csrf=None)
        self.assertEqual(r_get.status, 200, r_get.text())
        match = json.loads(r_get.body)["match"]
        self.assertEqual(match["room"], "L07")
        self.assertEqual(match["seat"], 2)
        self.assertEqual(match["seat_key"], KEY_A)
        self.assertEqual(match["server"], "wss://play.playants.org/ws")
        self.assertEqual(match["map"], "TREASURE.LVL")

        # Bob MUST NOT see Alice's match or seat key
        r_bob = self.api_call(bob, "GET", origin=None, csrf=None)
        self.assertEqual(r_bob.status, 200, r_bob.text())
        self.assertEqual(json.loads(r_bob.body), {"match": None})
        self.assertNotIn(KEY_A, r_bob.text())

        # Conditional DELETE with wrong key leaves Alice's match intact
        r_del_wrong = self.api_call(alice, "DELETE", body={"room": "L07", "seat_key": KEY_B})
        self.assertEqual(r_del_wrong.status, 200, r_del_wrong.text())
        self.assertIsNotNone(json.loads(self.api_call(alice, "GET", origin=None, csrf=None).body)["match"])

        # DELETE without CSRF fails
        self.assertEqual(self.api_call(alice, "DELETE", body={"room": "L07"}, csrf=None).status, 403)

        # Matching DELETE clears Alice's match
        r_del = self.api_call(alice, "DELETE", body={"room": "L07", "seat_key": KEY_A})
        self.assertEqual(r_del.status, 200, r_del.text())
        self.assertEqual(json.loads(self.api_call(alice, "GET", origin=None, csrf=None).body), {"match": None})

        # Unsupported method
        r_put = self.api_call(alice, "PUT", body=payload)
        self.assertEqual(r_put.status, 405)

        # Active match expires automatically after 35 minutes (2100s)
        self.assertEqual(self.api_call(alice, "POST", body=payload).status, 200)
        self.tick(2101)
        r_exp = self.api_call(alice, "GET", origin=None, csrf=None)
        self.assertEqual(r_exp.status, 200)
        self.assertEqual(json.loads(r_exp.body), {"match": None})


class DesktopCrossDeviceActiveMatchTests(LoginTest):
    def setUp(self):
        super().setUp()
        orig_authorize = self.fake.authorize

        def authorize_with_consent(h, query):
            q = dict(urllib.parse.parse_qsl(query))
            if q.get("prompt") == "consent":
                rewritten = urllib.parse.urlencode([(k, "none" if k == "prompt" else v) for k, v in urllib.parse.parse_qsl(query)])
                prev = self.fake.consent
                self.fake.consent = True
                try:
                    return orig_authorize(h, rewritten)
                finally:
                    self.fake.consent = prev
            return orig_authorize(h, query)

        self.fake.authorize = authorize_with_consent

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
        return hc.request(self.rig.port, method, path, pairs, body=raw, send_length=(body is None and method in ("POST", "DELETE")))

    def complete_desktop_login(self, visitor, address="198.51.100.77"):
        r = self.desktop_call("POST", "/hub/desktop/start", address=address)
        self.assertEqual(r.status, 200, r.text())
        started = json.loads(r.body)
        parts = urllib.parse.urlsplit(started["login_url"])
        page = visitor.call("GET", parts.path + "?" + parts.query, site="none")
        self.assertEqual(page.status, 200, page.text())
        html = page.text()
        code = re.search(r'name="code"\s+value="([0-9a-f]{32})"', html).group(1)
        csrf = re.search(r'name="csrf"\s+value="([0-9a-f]{32})"', html).group(1)
        raw = urllib.parse.urlencode({"code": code, "csrf": csrf}).encode("ascii")
        step2 = hc.request(
            self.rig.port,
            "POST",
            "/hub/login/confirm",
            [
                ("X-Client-Address", visitor.address),
                ("Cookie", visitor.jar.header()),
                ("Sec-Fetch-Site", "same-origin"),
                ("Origin", hc.SITE),
                ("Content-Type", "application/x-www-form-urlencoded"),
                ("Content-Length", str(len(raw))),
            ],
            body=raw,
            send_length=False,
        )
        visitor.jar.update(step2)
        self.assertEqual(step2.status, 302, step2.text())
        back = visitor.at_discord(step2.get("location"))
        visitor.callback(back)
        polled = self.desktop_call("POST", "/hub/desktop/poll", body={"poll_token": started["poll_token"]}, address=address)
        self.assertEqual(polled.status, 200, polled.text())
        return json.loads(polled.body)["token"]

    def test_desktop_and_web_share_same_account_active_match_and_enforce_token_scope(self):
        # 1. Sign in via browser as OLD user
        browser_user = self.member((OLD, "maple.leaf"))

        # 2. Complete native desktop handoff for the same Discord user
        desktop_token = self.complete_desktop_login(browser_user)
        bearer = {"Authorization": f"Bearer {desktop_token}"}

        # 3. Desktop token is rejected on web /hub/active-match (403 Authorization rejected)
        r_wrong_door = self.desktop_call("GET", "/hub/active-match", headers={**bearer, "Sec-Fetch-Site": "same-origin"})
        self.assertEqual(r_wrong_door.status, 403)

        # 4. Browser Origin/Cookie headers are rejected on /hub/desktop/active-match
        r_browser_hdr = self.desktop_call(
            "GET", "/hub/desktop/active-match", headers={**bearer, "Origin": hc.SITE}
        )
        self.assertEqual(r_browser_hdr.status, 403)
        r_cookie_hdr = self.desktop_call(
            "GET", "/hub/desktop/active-match", headers={**bearer, "Cookie": browser_user.jar.header()}
        )
        self.assertEqual(r_cookie_hdr.status, 403)

        # 5. Desktop POST saves active match -> Web GET sees it (Device 1 Desktop -> Device 2 Web!)
        r_post = self.desktop_call(
            "POST",
            "/hub/desktop/active-match",
            body={"room": "L12", "seat": 0, "seat_key": KEY_B, "server": "wss://play.playants.org/ws", "map": "ISLANDS.LVL"},
            headers=bearer,
        )
        self.assertEqual(r_post.status, 200, r_post.text())

        r_web = browser_user.call("GET", "/hub/active-match", site="same-origin")
        self.assertEqual(r_web.status, 200, r_web.text())
        web_match = json.loads(r_web.body)["match"]
        self.assertIsNotNone(web_match)
        self.assertEqual(web_match["room"], "L12")
        self.assertEqual(web_match["seat"], 0)
        self.assertEqual(web_match["seat_key"], KEY_B)
        self.assertEqual(web_match["map"], "ISLANDS.LVL")

        # 6. Desktop DELETE clears it -> both Desktop & Web see null
        r_del = self.desktop_call(
            "DELETE",
            "/hub/desktop/active-match",
            body={"room": "L12", "seat_key": KEY_B},
            headers=bearer,
        )
        self.assertEqual(r_del.status, 200, r_del.text())

        r_dget = self.desktop_call("GET", "/hub/desktop/active-match", headers=bearer)
        self.assertEqual(r_dget.status, 200, r_dget.text())
        self.assertEqual(json.loads(r_dget.body), {"match": None})


if __name__ == "__main__":
    unittest.main()
