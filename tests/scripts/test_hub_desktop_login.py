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
from hub import login as loginmod, mailer as mailermod, namepass as namepassmod  # noqa: E402
from hub.store import StoreError  # noqa: E402
from login_flow import Visitor  # noqa: E402
from test_hub_login import LoginTest, OLD, you_without_the_key  # noqa: E402

GATE_SECRET = "desktop-test-gate-secret-0123456789abcdef"


class HandoffFixture(LoginTest):
    env = {"ANTS_ADMIN_GATE_SECRET": GATE_SECRET, "ANTS_HUB_AI_KEYS": "on"}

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
        return hc.request(self.rig.port, method, path, pairs, body=raw, send_length=(body is None and method == "POST"))

    def browser_post(self, visitor, path, form, origin=hc.SITE, site="same-origin", content_type="application/x-www-form-urlencoded", cookies=True):
        raw = urllib.parse.urlencode(form).encode("ascii") if isinstance(form, dict) else form
        pairs = []
        if visitor.address:
            pairs.append(("X-Client-Address", visitor.address))
        if cookies and visitor.jar.header():
            pairs.append(("Cookie", visitor.jar.header()))
        if site is not None:
            pairs.append(("Sec-Fetch-Site", site))
        if origin is not None:
            pairs.append(("Origin", origin))
        if content_type is not None:
            pairs.append(("Content-Type", content_type))
        pairs.append(("Content-Length", str(len(raw))))
        r = hc.request(self.rig.port, "POST", path, pairs, body=raw, send_length=False)
        visitor.jar.update(r)
        return r

    def start_desktop(self, address="198.51.100.77"):
        r = self.desktop_call("POST", "/hub/desktop/start", address=address)
        self.assertEqual(r.status, 200, r.text())
        return json.loads(r.body)

    def open_confirm_page(self, login_url, visitor=None, address="198.51.100.77"):
        v = visitor or Visitor(self.rig.port, self.fake, address=address)
        parts = urllib.parse.urlsplit(login_url)
        page = v.call("GET", parts.path + "?" + parts.query, site="none")
        return v, page

    def extract_confirm_form(self, html):
        code_m = re.search(r'name="code"\s+value="([0-9a-f]{32})"', html)
        csrf_m = re.search(r'name="csrf"\s+value="([0-9a-f]{32})"', html)
        self.assertIsNotNone(code_m, html)
        self.assertIsNotNone(csrf_m, html)
        return code_m.group(1), csrf_m.group(1)

    def complete_in_browser(self, login_url, user_code=None, visitor=None, address="198.51.100.77"):
        v, page = self.open_confirm_page(login_url, visitor=visitor, address=address)
        self.assertEqual(page.status, 200, page.text())
        html = page.text()
        if user_code is not None:
            self.assertIn(user_code, html)
        csp = page.get("content-security-policy") or ""
        self.assertIn("form-action 'self' https://discord.com", csp)
        self.assertIn("base-uri 'none'", csp)
        self.assertEqual(page.get("x-frame-options"), "DENY")
        self.assertEqual(page.get("cache-control"), "no-store")
        code, csrf = self.extract_confirm_form(html)
        step2 = self.browser_post(v, "/hub/login/confirm", {"code": code, "csrf": csrf})
        self.assertEqual(step2.status, 302, step2.text())
        loc = step2.get("location")
        loc_parts = urllib.parse.urlsplit(loc)
        loc_origin = "%s://%s" % (loc_parts.scheme, loc_parts.netloc)
        m_fa = re.search(r"form-action\s+([^;]+)", csp)
        self.assertIsNotNone(m_fa, csp)
        self.assertIn(loc_origin, m_fa.group(1).split(), (loc_origin, csp))
        self.assertIn("prompt=consent", loc)
        self.assertNotIn("prompt=none", loc)
        back = v.at_discord(loc)
        return v, v.callback(back)


class ElectronHandoff(HandoffFixture):
    limits = dict(owner=OLD)

    def test_electron_web_handoff(self):
        browser = self.member((OLD, "maple.leaf"))
        before = browser.jar.header()
        start = self.desktop_call("POST", "/hub/desktop/start", {"session_kind": "web"})
        data = json.loads(start.body)
        self.assertEqual(data["session_kind"], "web")
        _, page = self.complete_in_browser(data["login_url"], data["user_code"], visitor=browser)
        self.assertEqual(page.status, 200)
        self.assertEqual(browser.jar.header(), before)
        poll = {"poll_token": data["poll_token"]}
        result = json.loads(self.desktop_call("POST", "/hub/desktop/poll", poll).body)
        self.assertEqual(result["session_kind"], "web")
        self.assertGreater(result["expires_in"], 0)
        self.assertEqual(self.desktop_call("POST", "/hub/desktop/poll", poll).status, 404)
        token = result["token"]
        headers = {"Authorization": "Bearer " + token}
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers=headers).status, 401)
        client = Visitor(self.rig.port, self.fake, address=browser.address)
        client.jar.cookies["__Host-ants_hub"] = token
        me = json.loads(client.call("GET", "/hub/me").body)
        self.assertEqual(me["you"], result["you"])
        self.assertTrue(me["play"]["pass"])
        self.assertEqual(self.socket(client).welcome["you"], me["you"])
        self.assertEqual(client.call("GET", "/hub/ai/keys").status, 200)
        self.assertEqual(client.call("GET", "/hub/active-match").status, 200)
        self.assertEqual(client.call("GET", "/hub/admin/gate").status, 204)
        self.assertEqual(client.call("GET", "/hub/admin/api/me").status, 200)
        self.assertEqual(client.call("POST", "/hub/logout").status, 200)
        client.jar.cookies["__Host-ants_hub"] = token  # Replay the revoked cookie.
        self.assertIsNone(json.loads(client.call("GET", "/hub/me").body)["you"])


class TheDesktopHandoff(HandoffFixture):
    def test_full_desktop_handoff_protocol29_pass_and_bearer_ws(self):
        # Existing browser login cookie must not be overwritten or revoked by desktop handoff
        browser_user = self.member((OLD, "maple.leaf"))
        browser_cookie_before = browser_user.jar.header()
        addr = browser_user.address

        started = self.start_desktop(address=addr)
        self.assertRegex(started["poll_token"], r"^[0-9a-f]{64}$")
        self.assertRegex(started["user_code"], r"^[2-9A-HJ-NP-Z]{4}-[2-9A-HJ-NP-Z]{4}$")
        self.assertEqual(started["expires_in"], 300)
        self.assertTrue(started["login_url"].startswith(hc.SITE + "/hub/login?desktop="))

        # Pending before browser callback
        pending = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual((pending.status, json.loads(pending.body)), (200, {"done": False}))

        _, done_page = self.complete_in_browser(started["login_url"], user_code=started["user_code"], visitor=browser_user, address=addr)
        self.assertEqual(done_page.status, 200)
        self.assertIn("Signed in", done_page.text())
        self.assertIn("return to Ants", done_page.text())
        self.assertIn("default-src 'none'", done_page.get("content-security-policy"))
        self.assertEqual(browser_user.jar.header(), browser_cookie_before)

        # Single-use poll returns session token + you + Protocol 29 name_pass
        picked = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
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
        replay = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual(replay.status, 404)

        # GET /hub/desktop/me validates Bearer, exposes public discord_client_id (never secret), and refreshes play.pass
        me = self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + token}, address=addr)
        self.assertEqual(me.status, 200)
        me_data = json.loads(me.body)
        self.assertEqual(me_data["login"], True)
        self.assertEqual(me_data["discord_client_id"], self.fake.client_id)
        self.assertNotIn(self.fake.client_secret, me.text())
        self.assertEqual(me_data["play"]["name"], "maple.leaf")
        self.assertRegex(me_data["play"]["pass"], r"^[1-9][0-9]{0,11}\.[0-9a-f]{32}$")

        # When login_client_id is empty, /hub/desktop/me omits discord_client_id cleanly
        orig_id = self.rig.cfg.login_client_id
        self.rig.call(setattr, self.rig.cfg, "login_client_id", "")
        try:
            me_no_id = self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + token}, address=addr)
            self.assertEqual(me_no_id.status, 200)
            self.assertNotIn("discord_client_id", json.loads(me_no_id.body))
        finally:
            self.rig.call(setattr, self.rig.cfg, "login_client_id", orig_id)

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
        out = self.desktop_call("POST", "/hub/desktop/logout", headers={"Authorization": "Bearer " + token}, address=addr)
        self.assertEqual((out.status, json.loads(out.body)), (200, {"ok": True}))
        self.assertEqual(desktop.expect_close(3), 1000)
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + token}, address=addr).status, 401)
        # Browser session stays alive!
        self.assertEqual(browser_user.call("GET", "/hub/me").status, 200)
        self.assertIsNotNone(json.loads(browser_user.call("GET", "/hub/me").body)["you"])

        # Zero secrets or raw tokens in logs
        logs = self.rig.log_text.getvalue()
        for secret in (token, started["poll_token"], started["user_code"], GATE_SECRET, data["play"]["pass"], "maple.leaf"):
            self.assertNotIn(secret, logs)

    def test_desktop_confirmation_blocks_one_click_replay_and_csrf_and_allows_dual_stack_ip(self):
        addr = "198.51.100.90"
        other = "2001:db8::91"
        started = self.start_desktop(address=addr)

        # 1-click GET /hub/login?desktop= renders confirmation HTML (never auto-redirects to Discord)
        v, page = self.open_confirm_page(started["login_url"], address=addr)
        self.assertEqual(page.status, 200)
        self.assertIn(started["user_code"], page.text())
        self.assertIsNone(page.get("location"))
        self.assertEqual(self.fake.requests, [])
        still_pending = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual((still_pending.status, json.loads(still_pending.body)), (200, {"done": False}))

        code, csrf = self.extract_confirm_form(page.text())
        # Cross-origin POST /hub/login/confirm is refused 403
        bad_origin = self.browser_post(v, "/hub/login/confirm", {"code": code, "csrf": csrf}, origin="https://evil.example", site="cross-site")
        self.assert_page(bad_origin, 403, "Log in from the front page")

        # Wrong CSRF token is refused and consumes that confirm cookie
        bad_csrf = self.browser_post(v, "/hub/login/confirm", {"code": code, "csrf": "0" * 32})
        self.assert_page(bad_csrf, 400, "That login has run out")

        # Browser on a different IP family / VPN (dual-stack IPv4->IPv6) can still open, confirm, and finish login
        v_other, page2 = self.open_confirm_page(started["login_url"], address=other)
        self.assertEqual(page2.status, 200)
        code2, csrf2 = self.extract_confirm_form(page2.text())
        ok_confirm = self.browser_post(v_other, "/hub/login/confirm", {"code": code2, "csrf": csrf2})
        self.assertEqual(ok_confirm.status, 302, ok_confirm.text())
        self.assertIn("prompt=consent", ok_confirm.get("location"))

        # Replay of desktop login_url after confirm fails (one-shot code consumed at confirm)
        _, replay_get = self.open_confirm_page(started["login_url"], address=addr)
        self.assert_page(replay_get, 400, "That login has run out")

        # Completing callback from the browser succeeds and desktop poll retrieves the token
        back = v_other.at_discord(ok_confirm.get("location"))
        done = v_other.callback(back)
        self.assertEqual(done.status, 200, done.text())
        picked = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual(picked.status, 200, picked.text())
        self.assertTrue(json.loads(picked.body)["done"])

    def test_session_scope_isolation_between_web_and_desktop(self):
        # Mint a web session (as owner/admin candidate) and a desktop session for the same account
        web_user = self.member((OLD, "maple.leaf"))
        web_token = web_user.session()
        self.assertIsNotNone(web_token)

        addr = web_user.address
        started = self.start_desktop(address=addr)
        _, done = self.complete_in_browser(started["login_url"], user_code=started["user_code"], address=addr)
        self.assertEqual(done.status, 200)
        desktop_token = json.loads(self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr).body)["token"]

        # 1. Desktop token replayed as browser cookie (__Host-ants_hub) MUST be rejected on every web endpoint
        spoofed_web = Visitor(self.rig.port, self.fake, address=addr)
        spoofed_web.jar.cookies["__Host-ants_hub"] = desktop_token
        self.assertIsNone(json.loads(spoofed_web.call("GET", "/hub/me").body)["you"])
        self.assertEqual(spoofed_web.call("POST", "/hub/forget").status, 401)
        self.assertEqual(spoofed_web.call("GET", "/hub/admin/gate").status, 401)
        self.assertEqual(spoofed_web.call("GET", "/hub/admin/api/me").status, 401)
        self.assertEqual(spoofed_web.call("GET", "/hub/likes/gate").status, 401)
        self.assertEqual(spoofed_web.call("GET", "/hub/ai/keys").status, 401)

        # Desktop token as Bearer (without browser headers) MUST ALSO be rejected on admin/likes gates
        self.assertEqual(self.desktop_call("GET", "/hub/admin/gate", headers={"Authorization": "Bearer " + desktop_token}, address=addr).status, 401)
        self.assertEqual(self.desktop_call("GET", "/hub/likes/gate", headers={"Authorization": "Bearer " + desktop_token}, address=addr).status, 401)

        # Desktop token sent via /hub/logout cookie must NOT revoke the desktop session
        self.assertEqual(spoofed_web.call("POST", "/hub/logout").status, 200)
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + desktop_token}, address=addr).status, 200)

        # Browser WS with desktop token as cookie is unauthenticated (reader only)
        ws_spoof = self.socket(spoofed_web)
        self.assertIsNone(ws_spoof.welcome["you"])

        # 2. Web cookie token replayed as desktop Bearer MUST be rejected on desktop endpoints and native WS
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + web_token}, address=addr).status, 401)
        native_spoof = hc.Client(self.rig.port, origin=None, headers={"Authorization": "Bearer " + web_token})
        self.clients.append(native_spoof)
        self.assertTrue(native_spoof.ok)
        self.assertIsNone(native_spoof.recv_json()["you"])

        # Desktop logout with web token must NOT revoke the web session
        self.assertEqual(self.desktop_call("POST", "/hub/desktop/logout", headers={"Authorization": "Bearer " + web_token}, address=addr).status, 200)
        self.assertIsNotNone(json.loads(web_user.call("GET", "/hub/me").body)["you"])

    def test_desktop_poll_preserves_entry_on_store_error_and_expiry_deletes_orphan_session(self):
        addr = "198.51.100.95"
        started = self.start_desktop(address=addr)
        _, done = self.complete_in_browser(started["login_url"], user_code=started["user_code"], address=addr)
        self.assertEqual(done.status, 200)

        # Transient StoreError during poll returns 503 and preserves poll entry for retry
        orig_session = self.rig.store.session
        def fail_once(*args, **kwargs):
            self.rig.store.session = orig_session
            raise StoreError("locked")
        self.rig.call(setattr, self.rig.store, "session", fail_once)
        busy = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual(busy.status, 503)

        retry = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual(retry.status, 200, retry.text())
        self.assertTrue(json.loads(retry.body)["done"])

        # Completed desktop login that expires unpicked deletes its orphaned SQLite session
        addr2 = "198.51.100.96"
        started2 = self.start_desktop(address=addr2)
        before_count = len(self.rows("sessions"))
        _, done2 = self.complete_in_browser(started2["login_url"], user_code=started2["user_code"], address=addr2)
        self.assertEqual(done2.status, 200)
        self.assertEqual(len(self.rows("sessions")), before_count + 1)
        self.tick(65)
        expired = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started2["poll_token"]}, address=addr2)
        self.assertEqual(expired.status, 404)
        self.assertEqual(len(self.rows("sessions")), before_count)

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
        addr_ttl = "198.51.100.81"
        started = self.start_desktop(address=addr_ttl)
        _, done_page = self.complete_in_browser(started["login_url"], user_code=started["user_code"], address=addr_ttl)
        self.assertEqual(done_page.status, 200)
        self.tick(65)
        expired = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr_ttl)
        self.assertEqual(expired.status, 404)

        # Rate limit on /hub/desktop/start (10 burst per IP)
        statuses = [self.desktop_call("POST", "/hub/desktop/start", address="198.51.100.82").status for _ in range(12)]
        self.assertEqual(statuses[:10], [200] * 10)
        self.assertEqual(statuses[10:], [429, 429])

    def test_confirm_csp_reload_idempotency_and_logout_empty_body(self):
        # Production CONFIRM_PAGE_HEADERS permits the 302 redirect target https://discord.com
        prod_csp = dict(loginmod.CONFIRM_PAGE_HEADERS)["Content-Security-Policy"]
        self.assertIn("form-action 'self' https://discord.com", prod_csp)
        self.assertIn("base-uri 'none'", prod_csp)

        # Reloading or reopening GET /hub/login?desktop=<code> with the existing valid cookie
        # reuses the same confirm token so an earlier open tab still submits cleanly.
        addr = "198.51.100.85"
        started = self.start_desktop(address=addr)
        v, page1 = self.open_confirm_page(started["login_url"], address=addr)
        self.assertEqual(page1.status, 200)
        code1, csrf1 = self.extract_confirm_form(page1.text())

        _, page2 = self.open_confirm_page(started["login_url"], visitor=v, address=addr)
        self.assertEqual(page2.status, 200)
        code2, csrf2 = self.extract_confirm_form(page2.text())
        self.assertEqual((code1, csrf1), (code2, csrf2))

        # Confirming using the first tab's form fields succeeds after the second tab opened.
        confirm_resp = self.browser_post(v, "/hub/login/confirm", {"code": code1, "csrf": csrf1})
        self.assertEqual(confirm_resp.status, 302, confirm_resp.text())
        back = v.at_discord(confirm_resp.get("location"))
        done = v.callback(back)
        self.assertEqual(done.status, 200)

        picked = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual(picked.status, 200)
        token = json.loads(picked.body)["token"]

        # POST /hub/desktop/logout rejects non-empty JSON body (400) and accepts empty body (Content-Length: 0).
        bad_logout = self.desktop_call(
            "POST", "/hub/desktop/logout", body={}, headers={"Authorization": "Bearer " + token}, address=addr
        )
        self.assertEqual(bad_logout.status, 400)
        ok_logout = self.desktop_call(
            "POST", "/hub/desktop/logout", body=None, headers={"Authorization": "Bearer " + token}, address=addr
        )
        self.assertEqual((ok_logout.status, json.loads(ok_logout.body)), (200, {"ok": True}))

    def test_desktop_poll_concurrent_toctou_hands_out_token_once(self):
        import asyncio
        from hub import http as httpmod

        addr = "198.51.100.89"
        started = self.start_desktop(address=addr)
        _, done = self.complete_in_browser(started["login_url"], user_code=started["user_code"], address=addr)
        self.assertEqual(done.status, 200)

        hub = self.rig.hub
        login = hub.sessions
        payload = json.dumps({"poll_token": started["poll_token"]}).encode("utf-8")

        def make_req():
            req = httpmod.Request(
                "POST",
                "/hub/desktop/poll",
                {"content-type": "application/json", "content-length": str(len(payload))},
            )
            reader = asyncio.StreamReader()
            reader.feed_data(payload)
            reader.feed_eof()
            return req, reader

        orig_run_db = hub.run_db
        gate = asyncio.Event()
        entered = 0

        async def slowed_run_db(fn, *args, **kwargs):
            nonlocal entered
            if getattr(fn, "__name__", "") == "who_of_token":
                entered += 1
                await gate.wait()
            return await orig_run_db(fn, *args, **kwargs)

        async def exercise():
            req1, r1 = make_req()
            req2, r2 = make_req()
            hub.run_db = slowed_run_db
            try:
                t1 = asyncio.create_task(login.desktop_poll(req1, r1, addr))
                await asyncio.sleep(0)
                t2 = asyncio.create_task(login.desktop_poll(req2, r2, addr))
                await asyncio.sleep(0)
                gate.set()
                return await asyncio.gather(t1, t2)
            finally:
                hub.run_db = orig_run_db

        res1, res2 = asyncio.run_coroutine_threadsafe(exercise(), self.rig.loop).result(timeout=5)
        statuses = sorted([res1.split(b" ", 2)[1], res2.split(b" ", 2)[1]])
        self.assertEqual(statuses, [b"200", b"404"])
        self.assertEqual(entered, 1)


class DesktopEmailAndCreateAccount(HandoffFixture):
    def setUp(self):
        super().setUp()
        self.box = []
        self.accounts = self.rig.hub.sessions.accounts
        self.accounts.mail = mailermod.Mailer({}, capture=self.box)

    def auth_post(self, visitor, action, data, origin=hc.SITE, site="same-origin"):
        headers = [
            ("Content-Type", "application/json"),
            ("X-Client-Address", visitor.address),
        ]
        if origin is not None:
            headers.append(("Origin", origin))
        if site is not None:
            headers.append(("Sec-Fetch-Site", site))
        if visitor.jar.header():
            headers.append(("Cookie", visitor.jar.header()))
        r = hc.request(self.rig.port, "POST", "/hub/auth/" + action, headers, json.dumps(data).encode("utf-8"))
        visitor.jar.update(r)
        return r

    def register_and_verify(self, email, password, address="198.51.100.70"):
        v = Visitor(self.rig.port, self.fake, address=address)
        reg = self.auth_post(v, "register", {"email": email, "password": password})
        self.assertEqual(reg.status, 200, reg.text())
        verify_url = self.box[-1][2].splitlines()[1]
        token = urllib.parse.urlsplit(verify_url).fragment.split("=")[1]
        ver = self.auth_post(v, "verify-email", {"token": token})
        self.assertEqual(ver.status, 200, ver.text())
        return v

    def test_desktop_login_page_exposes_email_create_account_and_discord_with_strict_csp(self):
        started = json.loads(self.desktop_call("POST", "/hub/desktop/start", {"session_kind": "web"}).body)
        v, page = self.open_confirm_page(started["login_url"])
        self.assertEqual(page.status, 200, page.text())
        html = page.text()
        self.assertIn(started["user_code"], html)
        self.assertIn('id="tab-login"', html)
        self.assertIn('id="tab-register"', html)
        self.assertIn("Create Account", html)
        self.assertIn('id="email"', html)
        self.assertIn('id="password"', html)
        self.assertIn('id="desktop-discord-form"', html)
        self.assertIn('action="/hub/login/confirm"', html)
        self.assertIn("Continue with Discord", html)
        csp = page.get("content-security-policy") or ""
        self.assertRegex(csp, r"script-src 'nonce-[0-9a-f]{32}' https://challenges\.cloudflare\.com")
        self.assertIn("frame-src https://challenges.cloudflare.com", csp)
        self.assertIn("connect-src 'self'", csp)
        self.assertIn("base-uri 'none'", csp)
        self.assertIn("form-action 'self' https://discord.com", csp)
        self.assertEqual(page.get("x-frame-options"), "DENY")
        self.assertEqual(page.get("cache-control"), "no-store")
        methods = v.call("GET", "/hub/auth/methods")
        self.assertEqual(methods.status, 200)
        self.assertEqual(methods.json()["discord"], True)
        self.assertEqual(methods.json()["mail"], True)

    def test_desktop_email_login_web_and_desktop_scope_and_browser_cookie_isolation(self):
        email = "electron-player@example.invalid"
        password = "correct-horse-battery-staple"
        self.register_and_verify(email, password)

        browser = self.member((OLD, "maple.leaf"))
        browser_cookie_before = browser.jar.header()
        addr = browser.address

        # Packaged Electron path: session_kind="web"
        started = json.loads(self.desktop_call("POST", "/hub/desktop/start", {"session_kind": "web"}, address=addr).body)
        _, page = self.open_confirm_page(started["login_url"], visitor=browser, address=addr)
        self.assertEqual(page.status, 200)
        code, csrf = self.extract_confirm_form(page.text())

        # Cross-origin POST rejected 403 and does not consume code
        cross = self.auth_post(
            browser, "login",
            {"email": email, "password": password, "desktopCode": code, "desktopCsrf": csrf},
            origin="https://evil.example", site="cross-site",
        )
        self.assertEqual(cross.status, 403)

        # Wrong password returns 401 and keeps desktop code alive for retry
        wrong = self.auth_post(
            browser, "login",
            {"email": email, "password": "wrong-password-1234", "desktopCode": code, "desktopCsrf": csrf},
        )
        self.assertEqual(wrong.status, 401)
        still_pending = json.loads(self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr).body)
        self.assertEqual(still_pending, {"done": False})

        # Mismatched CSRF rejected 400 desktop_expired without burning code
        bad_csrf = self.auth_post(
            browser, "login",
            {"email": email, "password": password, "desktopCode": code, "desktopCsrf": "0" * 32},
        )
        self.assertEqual((bad_csrf.status, bad_csrf.json()), (400, {"error": "desktop_expired"}))

        # Valid email login completes handoff and leaves existing browser __Host-ants_hub untouched
        ok = self.auth_post(
            browser, "login",
            {"email": email, "password": password, "desktopCode": code, "desktopCsrf": csrf},
        )
        self.assertEqual((ok.status, ok.json()), (200, {"ok": True, "desktopDone": True}))
        self.assertEqual(browser.jar.cookies.get("__Host-ants_hub"), browser_cookie_before.split("=", 1)[1].split(";", 1)[0])
        self.assertEqual(json.loads(browser.call("GET", "/hub/me").body)["you"]["name"], "maple.leaf")

        # Replay via email login OR Discord confirm both fail after single-use consumption
        replay_email = self.auth_post(
            browser, "login",
            {"email": email, "password": password, "desktopCode": code, "desktopCsrf": csrf},
        )
        self.assertEqual((replay_email.status, replay_email.json()), (400, {"error": "desktop_expired"}))
        replay_discord = self.browser_post(browser, "/hub/login/confirm", {"code": code, "csrf": csrf})
        self.assertEqual(replay_discord.status, 400)

        # Single-use poll yields web-scoped session for Electron
        picked = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
        self.assertEqual(picked.status, 200, picked.text())
        data = json.loads(picked.body)
        self.assertEqual(data["done"], True)
        self.assertEqual(data["session_kind"], "web")
        self.assertGreater(data["expires_in"], 0)
        self.assertEqual(self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr).status, 404)

        electron_client = Visitor(self.rig.port, self.fake, address=addr)
        electron_client.jar.cookies["__Host-ants_hub"] = data["token"]
        me = json.loads(electron_client.call("GET", "/hub/me").body)
        self.assertEqual(me["you"], data["you"])
        self.assertNotEqual(me["you"]["name"], "maple.leaf")
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + data["token"]}, address=addr).status, 401)

        # Native C++ path: session_kind="desktop" keeps strict Bearer scope isolation
        native_started = self.start_desktop(address=addr)
        nv, npage = self.open_confirm_page(native_started["login_url"], address=addr)
        ncode, ncsrf = self.extract_confirm_form(npage.text())
        nok = self.auth_post(nv, "login", {"email": email, "password": password, "desktopCode": ncode, "desktopCsrf": ncsrf})
        self.assertEqual((nok.status, nok.json()), (200, {"ok": True, "desktopDone": True}))
        npicked = json.loads(self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": native_started["poll_token"]}, address=addr).body)
        ntoken = npicked["token"]
        self.assertNotIn("session_kind", npicked)
        self.assertEqual(self.desktop_call("GET", "/hub/desktop/me", headers={"Authorization": "Bearer " + ntoken}, address=addr).status, 200)
        spoof = Visitor(self.rig.port, self.fake, address=addr)
        spoof.jar.cookies["__Host-ants_hub"] = ntoken
        self.assertIsNone(json.loads(spoof.call("GET", "/hub/me").body)["you"])

    def test_desktop_create_account_then_email_login_and_email_only_mode(self):
        email = "new-desktop-user@example.invalid"
        password = "brand-new-desktop-password"
        addr = "198.51.100.73"

        # Disable Discord OAuth while keeping Email enabled
        orig_id = self.rig.cfg.login_client_id
        self.rig.call(setattr, self.rig.cfg, "login_client_id", "")
        try:
            started = json.loads(self.desktop_call("POST", "/hub/desktop/start", {"session_kind": "web"}, address=addr).body)
            v, page = self.open_confirm_page(started["login_url"], address=addr)
            self.assertEqual(page.status, 200, page.text())
            self.assertIn(started["user_code"], page.text())
            code, csrf = self.extract_confirm_form(page.text())
            methods = v.call("GET", "/hub/auth/methods").json()
            self.assertEqual((methods["discord"], methods["mail"]), (False, True))

            # Create account during active desktop sign-in, verify email, then sign in with desktopCode/desktopCsrf
            self.register_and_verify(email, password, address=addr)
            done = self.auth_post(v, "login", {"email": email, "password": password, "desktopCode": code, "desktopCsrf": csrf})
            self.assertEqual((done.status, done.json()), (200, {"ok": True, "desktopDone": True}))
            picked = self.desktop_call("POST", "/hub/desktop/poll", {"poll_token": started["poll_token"]}, address=addr)
            self.assertEqual(picked.status, 200, picked.text())
            self.assertTrue(json.loads(picked.body)["done"])
        finally:
            self.rig.call(setattr, self.rig.cfg, "login_client_id", orig_id)


if __name__ == "__main__":
    unittest.main()
