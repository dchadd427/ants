"""Real HTTP, local fake OAuth provider and captured outbound mail."""
import contextlib
import html
import json
import os
import re
import secrets
import tempfile
import time
import unittest
from email import message_from_bytes, policy
from email.utils import parsedate_to_datetime
from unittest.mock import patch
from urllib.parse import urlsplit

if __package__:
    from . import test_hub_login as flow
else:
    import test_hub_login as flow
from hub import mailer, text as textrules
from hub.store import Store as SqliteStore, accounts as db


class Accounts(flow.LoginTest):
    def setUp(self):
        super().setUp()
        self.box = []
        self.service = self.rig.hub.sessions.accounts
        self.service.mail = mailer.Mailer({}, capture=self.box)
        self.v = self.visitor()
        self.fields = dict(email=" Player@Example.invalid ", password=secrets.token_hex(10))

    def post(self, action, visitor=None, **data):
        v = visitor or self.v
        headers = [("Origin", v.origin), ("Sec-Fetch-Site", "same-origin"),
                   ("Content-Type", "application/json"), ("X-Client-Address", v.address),
                   ("Cookie", v.jar.header())]
        response = flow.hc.request(v.port, "POST", "/hub/auth/" + action, headers, json.dumps(data).encode())
        v.jar.update(response)
        return response

    def token(self):
        return urlsplit(self.box[-1][2].splitlines()[1]).fragment.split("=")[1]

    def link_discord(self, visitor=None, expected=302):
        v = visitor or self.v
        start = self.post("link-discord", v)
        self.assertEqual(start.status, 200)
        self.assertEqual(v.callback(v.at_discord(start.json()["url"])).status, expected)

    def link_email(self, visitor):
        self.assertEqual(self.post("link-email", visitor, **self.fields).status, 200)
        self.assertEqual(self.box[-1][1], "Confirm your linked email for Ants & Uncles")
        self.assertIn("Confirm &amp; Link Email", self.box[-1][3])
        self.assertEqual(self.post("verify-email", visitor, token=self.token()).status, 200)

    def assert_error(self, response, status, reason):
        self.assertEqual((response.status, response.json()), (status, {"error": reason}))

    def register(self):
        self.assertEqual(self.post("register", **self.fields).status, 200)
        self.assertEqual(self.box[-1][0], "player@example.invalid")
        self.assertEqual(self.box[-1][1], "Verify your Ants & Uncles email")
        self.assertIn(self.box[-1][2].splitlines()[1], self.box[-1][3])
        return self.token()

    def verify(self):
        self.assertEqual(self.post("verify-email", token=self.register()).status, 200)
        return self.rows("email_accounts")[0][0]

    def test_verification_login_and_reset(self):
        token = self.register()
        self.assertNotIn(token, str(self.rows("email_tokens")))
        self.assertNotIn(self.fields["password"], str(self.rows("email_accounts")))
        self.assertEqual(self.post("login", **self.fields).status, 401)
        self.assertEqual(self.v.call("GET", "/hub/auth/verify-email?token=" + token).status, 200)
        self.assertEqual(self.post("verify-email", token=token).status, 400)
        self.assertTrue(self.v.session())
        second = self.visitor()
        self.assertEqual(self.post("login", second, **self.fields).status, 200)
        self.assertEqual(len(self.rows()), 2)
        unknown = self.post("forgot-password", email="unknown@example.invalid")
        self.assertEqual(len(self.box), 1)
        known = self.post("forgot-password", email=self.fields["email"])
        self.assertEqual((unknown.status, unknown.body), (200, known.body))
        for _ in range(100):
            if len(self.box) == 2:
                break
            time.sleep(.01)
        self.assertEqual(len(self.box), 2)
        self.assertEqual(self.box[-1][1], "Reset your Ants & Uncles password")
        self.assertIn(self.box[-1][2].splitlines()[1], self.box[-1][3])
        new = dict(token=self.token(), password=secrets.token_hex(10))
        self.assertEqual(self.post("reset-password", **new).status, 200)
        self.assertEqual(self.rows(), [])
        self.assertEqual(self.post("reset-password", **new).status, 400)
        self.assertEqual(self.post("login", **self.fields).status, 401)
        self.fields["password"] = new["password"]
        self.assertEqual(self.post("login", **self.fields).status, 200)

    def test_expiry(self):
        token = self.register()
        self.rig.call(self.rig.store.db.execute, "UPDATE email_tokens SET expires=0")
        self.assertEqual(self.post("verify-email", token=token).status, 400)
        self.assertFalse(self.rows())

    def test_email_without_discord_configuration(self):
        from hub import config, session
        cfg = config.load({"ANTS_HUB_PUBLIC_URL": flow.hc.SITE, "ANTS_HUB_SMTP_HOST": "localhost",
                           "ANTS_HUB_SMTP_FROM": "sender@example.invalid"})
        self.assertFalse(cfg.login_on)
        self.assertTrue(session.make(cfg).login)
        self.assertNotIn("sender@", repr(cfg))

    def test_challenge(self):
        admission = self.rig.hub.admission
        admission.secret = secrets.token_hex()
        for action in ("register", "forgot-password"):
            self.assertEqual(self.post(action, **self.fields).status, 403)
            wrong = dict(success=True, hostname=admission.hostname, action="guest")
            with patch("hub.turnstile.siteverify", return_value=wrong):
                self.assertEqual(self.post(action, turnstileToken="test", **self.fields).status, 403)
            result = dict(success=True, hostname=admission.hostname, action=action)
            with patch("hub.turnstile.siteverify", return_value=result):
                self.assertEqual(self.post(action, turnstileToken="test", **self.fields).status, 200)

    def test_generic_errors_and_limit(self):
        self.verify()
        self.fields["password"] = secrets.token_hex()
        bad = self.post("login", **self.fields)
        self.fields["email"] = "unknown@example.invalid"
        self.assertEqual((bad.status, bad.body), (401, self.post("login", **self.fields).body))
        for _ in range(7):
            response = self.post("login")
        self.assertEqual(response.status, 429)

    def test_discord_first(self):
        v = self.member()
        self.assertEqual(self.post("link-email", v, **self.fields).status, 200)
        self.assertEqual(self.post("verify-email", token=self.token()).status, 200)
        self.assertEqual(self.post("login", **self.fields).status, 200)
        self.assertEqual({r[1] for r in self.rows()}, {self.user[0]})
        self.assertEqual(v.call("POST", "/hub/forget").status, 200)
        self.assertFalse(self.rows("email_accounts"))
        self.assertFalse(self.rows("discord_links"))

    def test_email_first(self):
        account = self.verify()
        self.link_discord()
        self.member()
        self.assertEqual({r[1] for r in self.rows()}, {account})
        self.assertEqual(self.rows("discord_links"), [(self.user[0], account)])
        self.assertEqual(self.rig.call(db.discord_id, self.rig.store, account), self.user[0])

    def test_link_requires_live_session(self):
        self.verify()
        start = self.post("link-discord")
        self.v.call("POST", "/hub/logout")
        self.assertEqual(self.v.callback(self.v.at_discord(start.json()["url"])).status, 400)
        self.assertFalse(self.rows("discord_links"))

    def test_collision_does_not_merge(self):
        self.member()
        account = self.verify()
        start = self.post("link-discord")
        self.assertEqual(self.v.callback(self.v.at_discord(start.json()["url"])).status, 400)
        self.assertEqual(self.rows("discord_links"), [(self.user[0], self.user[0])])
        self.assertNotEqual(account, self.user[0])

    def test_disabled_and_duplicate(self):
        self.service.mail = mailer.Mailer({})
        self.assertEqual(self.post("register", **self.fields).status, 503)
        self.assertFalse(self.rows("email_accounts"))
        self.service.mail = mailer.Mailer({}, capture=self.box)
        self.register()
        self.fields["email"] = self.fields["email"].strip().upper()
        self.assertEqual(self.post("register", **self.fields).status, 200)
        self.assertEqual(len(self.box), 1)
        self.assertEqual(len(self.rows("email_accounts")), 1)

    def test_management_requires_login_and_same_origin(self):
        for action in ("unlink-email", "unlink-discord", "delete-account", "check-username",
                       "set-username", "merge-preview", "confirm-merge"):
            self.assert_error(self.post(action, confirm="DELETE", username="ValidName", token=secrets.token_hex(32)),
                              401, "login")
            self.assertEqual(self.v.call("POST", "/hub/auth/" + action, site="cross-site").status, 403)

    def test_email_first_unlink_either_method(self):
        account = self.verify()
        self.assert_error(self.post("unlink-email"), 400, "last_method")
        self.assert_error(self.post("unlink-discord"), 400, "not_linked")
        self.link_discord()
        self.assert_error(self.post("link-discord"), 400, "discord")
        self.assertTrue(self.rig.call(self.rig.store.set_picture, account, b"png", secrets.token_hex(16),
                                      self.rig.wall() + 30, 10, 100))
        removed = self.post("unlink-discord")
        self.assertEqual(removed.json(), {"ok": True, "methods": {"email": True, "discord": False}})
        self.assertFalse(self.rows("pictures"))
        self.assertFalse(self.rows("discord_unlinked"))
        self.assertIsNone(self.rig.call(db.discord_id, self.rig.store, account))
        self.assert_error(self.post("unlink-email"), 400, "last_method")
        self.link_discord()
        self.assertTrue(self.rig.call(db.issue, self.rig.store, "reset", "player@example.invalid", None,
                                     secrets.token_hex(32), None))
        self.assertEqual(self.post("unlink-email").json(), {"ok": True, "methods": {"email": False, "discord": True}})
        self.assertFalse(self.rows("email_accounts"))
        self.assertFalse(self.rows("email_tokens"))
        self.assertEqual(self.post("login", **self.fields).status, 401)
        self.assert_error(self.post("unlink-discord"), 400, "last_method")
        self.member()
        self.assertEqual({r[1] for r in self.rows()}, {account})

    def test_discord_first_requires_verified_email_and_can_relink(self):
        v = self.member()
        account = self.user[0]
        self.assert_error(self.post("unlink-discord", v), 400, "last_method")
        self.assert_error(self.post("unlink-email", v), 400, "not_linked")
        self.assertEqual(self.post("link-email", v, **self.fields).status, 200)
        self.assert_error(self.post("unlink-discord", v), 400, "last_method")
        self.assert_error(self.post("unlink-email", v), 400, "not_linked")
        self.assertIsNone(self.rig.call(db.password_of, self.rig.store, account))
        self.assertIsNone(v.call("GET", "/hub/auth/methods").json()["account"]["emailHint"])
        self.assertEqual(self.post("verify-email", v, token=self.token()).status, 200)
        self.assertEqual(self.post("unlink-email", v).json()["methods"], {"email": False, "discord": True})
        self.assert_error(self.post("unlink-discord", v), 400, "last_method")
        self.link_email(v)
        self.assertEqual(self.post("unlink-discord", v).json()["methods"], {"email": True, "discord": False})
        self.assertEqual(self.rows("discord_unlinked"), [(account, account)])
        self.assertIsNone(self.rig.call(db.discord_id, self.rig.store, account))
        self.assert_error(self.post("unlink-discord", v), 400, "not_linked")
        self.assert_error(self.post("unlink-email", v), 400, "last_method")
        self.link_discord(v)
        self.assertEqual(self.rows("discord_unlinked"), [])
        self.assertEqual(self.rows("discord_links"), [(account, account)])
        self.assertEqual(self.rig.call(db.discord_id, self.rig.store, account), account)

    def test_discord_first_normal_login_is_separate_and_cannot_merge(self):
        v = self.member()
        self.link_email(v)
        account = self.user[0]
        self.assertEqual(self.post("unlink-discord", v).status, 200)
        self.member()
        discord, fresh = self.rows("discord_links")[0]
        self.assertEqual(discord, account)
        self.assertTrue(db.local(fresh))
        self.assertNotEqual(account, fresh)
        self.assertEqual(self.rig.call(db.methods, self.rig.store, fresh), {"email": False, "discord": True})
        self.assertEqual(self.rig.call(db.methods, self.rig.store, account), {"email": True, "discord": False})
        self.assertIsNone(self.rig.call(db.discord_id, self.rig.store, account))
        self.assertEqual(self.rig.call(db.discord_account, self.rig.store, discord), fresh)
        self.link_discord(v, expected=400)
        self.assertEqual(self.post("login", **self.fields).status, 200)
        self.assertEqual(self.rig.call(db.credentials, self.rig.store, "player@example.invalid")[0], account)
        other = flow.fd.snowflake(800)
        self.fake.user = (other, "another.player")
        self.link_discord(v)
        self.assertEqual(self.rig.call(db.discord_id, self.rig.store, account), other)
        self.assertEqual(self.post("unlink-discord", v).status, 200)
        self.assertIsNone(self.rig.call(db.discord_id, self.rig.store, account))

    def test_discord_unlink_cannot_bypass_ban_or_mute(self):
        v = self.member()
        self.link_email(v)
        self.assertEqual(self.post("unlink-discord", v).status, 200)
        account = self.user[0]
        store = self.rig.store
        self.rig.call(store.mute, account, 10, "moderator")
        self.assertIsNone(self.rig.call(db.discord_account, store, account))
        self.rig.call(store.mute, account, 0, "moderator")
        self.rig.call(store.ban, account, "moderator")
        self.assertIsNone(self.rig.call(db.discord_account, store, account))
        self.assertFalse(self.rows("discord_links"))

    def test_sqlite_upgrade_preserves_existing_credentials_and_legacy_discord(self):
        account = self.verify()
        store = self.rig.store
        self.rig.call(store.db.execute, "DROP TABLE discord_unlinked")
        self.assertFalse(self.rig.call(store.has_accounts))
        self.rig.call(store.ensure_accounts)
        self.rig.call(store.ensure_accounts)
        self.assertTrue(self.rig.call(store.has_accounts))
        self.assertEqual(self.rig.call(db.email_address, store, account), "player@example.invalid")
        self.assertEqual(self.rig.call(db.discord_id, store, self.user[0]), self.user[0])
        self.assertEqual(self.rig.call(db.unlink_discord, store, self.user[0]), "last_method")
        self.rig.call(store.db.execute, "DROP TABLE discord_unlinked")
        self.assertEqual(self.v.call("POST", "/hub/forget").status, 200)
        self.assertFalse(self.rows("email_accounts"))

    def test_delete_account_requires_password_and_ends_all_sessions(self):
        account = self.verify()
        self.link_discord()
        other = self.visitor()
        self.assertEqual(self.post("login", other, **self.fields).status, 200)
        store = self.rig.store
        self.rig.call(store.add_line, account, "player", "hello", False)
        self.rig.call(store.save_user_settings, account, "{}")
        self.assertTrue(self.rig.call(db.issue, store, "reset", "player@example.invalid", None, secrets.token_hex(32), None))
        for confirm in ("", "no"):
            self.assert_error(self.post("delete-account", confirm=confirm, password=self.fields["password"]), 400, "confirm")
        for fields in ({}, {"password": ""}, {"password": "bad"}, {"password": secrets.token_hex(16)}):
            self.assert_error(self.post("delete-account", confirm="DELETE", **fields), 401, "credentials")
        tables = ("email_accounts", "email_tokens", "discord_links", "sessions", "profiles", "lines", "user_settings")
        for table in tables:
            self.assertTrue(self.rows(table), table)
        result = self.post("delete-account", confirm="DELETE", password=self.fields["password"])
        self.assertEqual(result.status, 200)
        self.assertIn(flow.CLEARED_SESSION, result.all("set-cookie"))
        self.assertFalse(self.v.session())
        for table in tables + ("discord_unlinked",):
            self.assertFalse(self.rows(table), table)
        self.assertIsNone(other.call("GET", "/hub/auth/methods").json()["account"])
        self.assert_error(self.post("delete-account", other, confirm="DELETE"), 401, "login")
        self.assertEqual(self.post("login", **self.fields).status, 401)

    def test_delete_account_removes_unlinked_identity(self):
        v = self.member()
        self.link_email(v)
        self.assertEqual(self.post("unlink-discord", v).status, 200)
        self.assertTrue(self.rows("discord_unlinked"))
        self.assertEqual(self.post("delete-account", v, confirm=" delete ", password=self.fields["password"]).status, 200)
        self.assertFalse(self.rows("discord_unlinked"))
        self.assertFalse(self.rows("email_accounts"))

    def test_discord_only_delete_and_unverified_token(self):
        v = self.member()
        self.assert_error(self.post("delete-account", v), 400, "confirm")
        self.assertEqual(self.post("link-email", v, **self.fields).status, 200)
        token = self.token()
        self.assertEqual(self.post("delete-account", v, confirm="DELETE").status, 200)
        self.assert_error(self.post("verify-email", token=token), 400, "token")
        for table in ("email_accounts", "email_tokens", "discord_links", "discord_unlinked", "sessions", "profiles"):
            self.assertFalse(self.rows(table), table)

    def test_account_form_and_methods(self):
        page = self.v.call("GET", "/hub/auth/account")
        body = page.text()
        self.assertEqual(page.status, 200)
        self.assertLess(body.index('id="tab-login"'), body.index('<form id="form"'))
        self.assertLess(body.index('id="submit"'), body.index('id="or-divider"'))
        self.assertLess(body.index('id="or-divider"'), body.index('<hr'))
        self.assertLess(body.index('<hr'), body.index('id="discord"'))
        self.assertIn('<hr aria-hidden="true"><span>or</span><hr aria-hidden="true">', body)
        button = body.split('id="discord"', 1)[1].split('</button>', 1)[0]
        self.assertIn('<svg', button)
        self.assertIn('viewBox="0 0 24 24"', button)
        self.assertIn("Continue with Discord", button)
        for element in ("tab-register", "toggle-password", "pw-strength", "account-panel", "unlink-email",
                        "unlink-discord", "danger-zone", "current-password", "confirmation", "delete-account",
                        "username-form", "username", "username-status", "save-username", "skip-username",
                        "merge-panel", "merge-signin-gate", "merge-discord-signin", "merge-recheck",
                        "merge-form", "merge-cards", "merge-profile-choice", "merge-keep-target",
                        "merge-keep-source", "confirm-merge", "cancel-merge"):
            self.assertIn(f'id="{element}"', body)
        self.assertIn('role="tablist"', body)
        self.assertIn('role="status" aria-live="polite"', body)
        self.assertIn("Permanently Delete Account", body)
        self.assertNotIn("if (!popup) return;", body)
        self.assertNotRegex(body, r"(?i)\son\w+\s*=")
        self.assertEqual(body.count("<script"), 1)
        nonce = re.search(r'<script nonce="([a-f0-9]{32})">', body)[1]
        self.assertEqual(page.get("content-security-policy"),
                         f"default-src 'none'; script-src 'nonce-{nonce}' https://challenges.cloudflare.com; "
                         "frame-src https://challenges.cloudflare.com; connect-src 'self'; style-src 'unsafe-inline'; "
                         "frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        signed_out = self.v.call("GET", "/hub/auth/methods").json()
        self.assertIsNone(signed_out["account"])
        self.assertIsNone(signed_out["methods"])
        self.assertIn("Create Account with Email", page.text())
        self.assertIn("Check your inbox for confirmation instructions — or next steps if this email is already used by another account.", body)
        self.assertNotIn("@NONCE@", page.text())
        self.assertEqual(self.v.call("POST", "/hub/auth/login", site="cross-site").status, 403)
        self.verify()
        info = self.v.call("GET", "/hub/auth/methods").json()
        self.assertEqual(info["methods"], {"email": True, "discord": False})
        self.assertEqual(info["account"], {
            "name": self.rows("profiles")[0][1],
            "emailHint": "p***@example.invalid",
            "needsUsername": True,
        })
        self.assertNotIn("player@example.invalid", str(info))

    def test_email_only_account_authenticates_ws_me_and_post_verify_username(self):
        token = self.register()
        verified = self.post("verify-email", token=token)
        self.assertEqual(verified.status, 200)
        vbody = verified.json()
        self.assertTrue(vbody["ok"])
        self.assertTrue(vbody["needsUsername"])
        generated = self.rows("profiles")[0][1]
        self.assertRegex(generated, r"^ant[0-9a-f]{10}$")
        self.assertTrue(textrules.valid_name(generated))

        # /hub/me and real WebSocket handshake must both authenticate (never Guest) with zero Discord link.
        me = self.v.call("GET", "/hub/me").json()
        self.assertIsNotNone(me["you"])
        self.assertEqual(me["you"]["name"], generated)
        self.assertEqual(self.rows("discord_links"), [])

        ws_client = flow.hc.Client(
            self.v.port,
            origin=self.v.origin,
            headers={"Cookie": self.v.jar.header(), "Sec-Fetch-Site": "same-origin"},
        )
        self.addCleanup(ws_client.close)
        self.assertTrue(ws_client.ok)
        welcome = ws_client.recv_json()
        self.assertEqual(welcome["t"], "welcome")
        self.assertIsNotNone(welcome["you"])
        self.assertEqual(welcome["you"]["name"], generated)

        # Post-verify live username checks & validation rules (reserved, short, valid).
        self.assertFalse(self.post("check-username", username="admin").json()["ok"])
        self.assertEqual(self.post("check-username", username="admin").json()["why"], "reserved")
        self.assertEqual(self.post("check-username", username="ab").json()["why"], "short")
        ok_check = self.post("check-username", username="ColonyKing").json()
        self.assertEqual(ok_check, {"ok": True, "why": "", "username": "ColonyKing"})

        # Save chosen username -> updates WS live, /hub/me, play_name, and /hub/auth/methods.
        saved = self.post("set-username", username="ColonyKing")
        self.assertEqual(saved.status, 200)
        self.assertEqual(saved.json(), {"ok": True, "username": "ColonyKing", "shown": "ColonyKing"})
        pushed = None
        for _ in range(12):
            frame = ws_client.recv_json()
            if frame.get("t") == "you":
                pushed = frame
                break
        self.assertIsNotNone(pushed)
        self.assertEqual(pushed["you"]["name"], "ColonyKing")
        self.assertEqual(pushed["you"]["nick"], "ColonyKing")
        me_after = self.v.call("GET", "/hub/me").json()
        self.assertEqual(me_after["you"]["name"], "ColonyKing")
        self.assertEqual(me_after["play"]["name"], "ColonyKing")
        methods_after = self.v.call("GET", "/hub/auth/methods").json()
        self.assertEqual(methods_after["account"]["name"], "ColonyKing")
        self.assertFalse(methods_after["account"]["needsUsername"])
        # Underlying profile.username remains valid lowercase for hub moderation & believable().
        self.assertEqual(self.rows("profiles")[0][1], generated)

        # Second account cannot take the same name or a lookalike.
        second = self.visitor()
        second_fields = dict(email="second@example.invalid", password=secrets.token_hex(10))
        self.assertEqual(self.post("register", second, **second_fields).status, 200)
        self.assertEqual(self.post("verify-email", second, token=self.token()).status, 200)
        self.assert_error(self.post("set-username", second, username="colonyking"), 400, "taken")
        self.assert_error(self.post("set-username", second, username="C0lonyKing"), 400, "lookalike")

        # Existing Discord account linking email does not prompt for a username.
        discord_v = self.member()
        third_fields = dict(email="third@example.invalid", password=secrets.token_hex(10))
        self.assertEqual(self.post("link-email", discord_v, **third_fields).status, 200)
        link_verify = self.post("verify-email", discord_v, token=self.token())
        self.assertEqual(link_verify.status, 200)
        self.assertFalse(link_verify.json()["needsUsername"])

    def test_legacy_uppercase_ant_profile_authenticates_and_normalizes(self):
        account = self.verify()
        legacy = "Ant0123456789"
        self.rig.call(self.rig.store.db.execute, "UPDATE profiles SET username=? WHERE account=?", (legacy, account))
        self.rig.call(self.rig.store.db.execute, "UPDATE sessions SET name=? WHERE account=?", (legacy, account))
        self.rig.call(self.rig.store.db.commit)

        me = self.v.call("GET", "/hub/me").json()
        self.assertIsNotNone(me["you"])
        self.assertEqual(me["you"]["name"], "ant0123456789")
        self.assertEqual(self.rows("profiles")[0][1], "ant0123456789")

        ws_client = flow.hc.Client(
            self.v.port,
            origin=self.v.origin,
            headers={"Cookie": self.v.jar.header(), "Sec-Fetch-Site": "same-origin"},
        )
        self.addCleanup(ws_client.close)
        self.assertTrue(ws_client.ok)
        welcome = ws_client.recv_json()
        self.assertIsNotNone(welcome["you"])
        self.assertEqual(welcome["you"]["name"], "ant0123456789")

        # Even if the profile row is missing, a legacy uppercase Ant<10hex> session still passes believable().
        self.rig.call(self.rig.store.db.execute, "DELETE FROM profiles WHERE account=?", (account,))
        self.rig.call(self.rig.store.db.execute, "UPDATE sessions SET name=? WHERE account=?", (legacy, account))
        self.rig.call(self.rig.store.db.commit)
        ws_no_profile = flow.hc.Client(
            self.v.port,
            origin=self.v.origin,
            headers={"Cookie": self.v.jar.header(), "Sec-Fetch-Site": "same-origin"},
        )
        self.addCleanup(ws_no_profile.close)
        self.assertTrue(ws_no_profile.ok)
        welcome2 = ws_no_profile.recv_json()
        self.assertIsNotNone(welcome2["you"])
        self.assertEqual(welcome2["you"]["name"], "ant0123456789")

    def test_link_email_conflict_sends_notice_without_enumeration(self):
        # Verified account A owns player@example.invalid AND already has Discord #1 linked.
        account_a = self.verify()
        self.link_discord()
        self.assertEqual(len(self.box), 1)
        self.assertFalse(self.rows("email_tokens"))

        # Separate Discord-only user (Discord #2) tries to link the already-verified email
        # belonging to an account with a different Discord ID -> conflict notice, NO merge token.
        other_discord = flow.fd.snowflake(801)
        self.fake.user = (other_discord, "other.player")
        discord_v = self.member()
        conflict_fields = dict(email=" PLAYER@Example.invalid ", password=secrets.token_hex(10))
        conflict_resp = self.post("link-email", discord_v, **conflict_fields)
        self.assertEqual((conflict_resp.status, conflict_resp.json()), (200, {"ok": True}))
        for _ in range(100):
            if len(self.box) == 2:
                break
            time.sleep(.01)
        self.assertEqual(len(self.box), 2)
        recipient, subject, text, markup = self.box[-1]
        self.assertEqual(recipient, "player@example.invalid")
        self.assertEqual(subject, "Your Ants & Uncles email is already linked to another account")
        self.assertIn("Someone tried to link this email to another Ants & Uncles account.", text)
        self.assertIn("Two different Discord accounts cannot be merged automatically.", text)
        self.assertIn("If you didn't request this, you can safely ignore this email.", text)
        self.assertNotIn("#verify=", text)
        self.assertNotIn("#merge=", text)
        self.assertNotIn("#verify=", markup)
        self.assertNotIn("#merge=", markup)
        self.assertNotIn("verify-email", markup)
        self.assertIn("#090e15", markup)
        self.assertIn("#121a26", markup)
        self.assertIn("#f0bc56", markup)
        self.assertIn("ACCOUNT NOTICE", markup)
        self.assertNotRegex(markup, r"(?i)<(script|svg|img|style|link)\b")
        # Zero verify/merge token minted and email_accounts still belongs solely to account A.
        self.assertFalse(self.rows("email_tokens"))
        self.assertFalse(self.rows("account_merge_tokens"))
        self.assertEqual(self.rows("email_accounts")[0][0], account_a)
        self.assertEqual(len(self.rows("email_accounts")), 1)

        # Unverified pending email owned by another account must NOT trigger a conflict or merge notice.
        pending_v = self.visitor()
        pending_fields = dict(email="pending@example.invalid", password=secrets.token_hex(10))
        self.assertEqual(self.post("register", pending_v, **pending_fields).status, 200)
        self.assertEqual(len(self.box), 3)
        self.assertEqual(self.post("link-email", discord_v, **pending_fields).json(), {"ok": True})
        time.sleep(.05)
        self.assertEqual(len(self.box), 3)
        self.assertFalse(self.rows("account_merge_tokens"))

        # Verified account B registers a second verified email, then account A (which already has an email)
        # calls link-email with B's email -> generic 200, NO conflict or merge email sent.
        b_v = self.visitor()
        b_fields = dict(email="other@example.invalid", password=secrets.token_hex(10))
        self.assertEqual(self.post("register", b_v, **b_fields).status, 200)
        self.assertEqual(self.post("verify-email", b_v, token=self.token()).status, 200)
        self.assertEqual(len(self.box), 4)
        self.assertEqual(self.post("link-email", self.v, **b_fields).json(), {"ok": True})
        time.sleep(.05)
        self.assertEqual(len(self.box), 4)
        self.assertFalse(self.rows("account_merge_tokens"))

        # Normal link-email with an unused email still returns the identical 200 body and sends a verify token.
        unused_fields = dict(email="fresh@example.invalid", password=secrets.token_hex(10))
        ok_resp = self.post("link-email", discord_v, **unused_fields)
        self.assertEqual((ok_resp.status, ok_resp.body), (conflict_resp.status, conflict_resp.body))
        self.assertEqual(len(self.box), 5)
        self.assertEqual(self.box[-1][0], "fresh@example.invalid")
        self.assertEqual(self.box[-1][1], "Confirm your linked email for Ants & Uncles")
        self.assertEqual(self.post("verify-email", discord_v, token=self.token()).status, 200)

    def test_verified_account_merge_flow_and_profile_choice(self):
        # 1. Standalone Email-only account B sets a custom username, settings, and chat line, with active WS.
        account_b = self.verify()
        self.assertEqual(self.post("set-username", username="ColonyQueen").status, 200)
        self.rig.call(self.rig.store.save_user_settings, account_b, '{"theme":"obsidian"}')
        self.rig.call(self.rig.store.add_line, account_b, "ColonyQueen", "hello from email account", False)
        ws_b = flow.hc.Client(
            self.v.port,
            origin=self.v.origin,
            headers={"Cookie": self.v.jar.header(), "Sec-Fetch-Site": "same-origin"},
        )
        self.addCleanup(ws_b.close)
        self.assertTrue(ws_b.ok)
        self.assertEqual(ws_b.recv_json()["t"], "welcome")

        # 2. Discord-only account A submits Account B's email in Manage Account -> Link Email.
        discord_v = self.member()
        account_a = self.user[0]
        merge_req = self.post("link-email", discord_v, email=" PLAYER@Example.invalid ", password=secrets.token_hex(10))
        self.assertEqual((merge_req.status, merge_req.json()), (200, {"ok": True}))
        for _ in range(100):
            if len(self.box) == 2:
                break
            time.sleep(.01)
        self.assertEqual(len(self.box), 2)
        recipient, subject, text, markup = self.box[-1]
        self.assertEqual(recipient, "player@example.invalid")
        self.assertEqual(subject, "Confirm merging your Ants & Uncles accounts")
        self.assertIn("ACCOUNT MERGE", markup)
        self.assertIn("#merge=", text)
        merge_token = self.token()
        self.assertEqual(len(self.rows("account_merge_tokens")), 1)
        self.assertNotIn(merge_token, str(self.rows("account_merge_tokens")))

        # 3. Wrong signed-in session (Account B or another visitor) is rejected with 403 wrong_account.
        self.assert_error(self.post("merge-preview", self.v, token=merge_token), 403, "wrong_account")
        self.assert_error(self.post("confirm-merge", self.v, token=merge_token, keep="source"), 403, "wrong_account")
        self.assert_error(self.post("merge-preview", discord_v, token="bad"), 400, "token")

        # 4. Requesting Discord session A previews both accounts cleanly.
        preview = self.post("merge-preview", discord_v, token=merge_token)
        self.assertEqual(preview.status, 200)
        pbody = preview.json()
        self.assertTrue(pbody["ok"])
        self.assertTrue(pbody["chooseProfile"])
        self.assertEqual(pbody["source"]["name"], "ColonyQueen")
        self.assertEqual(pbody["source"]["emailHint"], "p***@example.invalid")
        self.assertNotIn("player@example.invalid", str(pbody))
        self.assertGreater(pbody["expiresIn"], 0)

        # 5. Confirm merge keeping Account B's chosen username ("ColonyQueen").
        merged = self.post("confirm-merge", discord_v, token=merge_token, keep="source")
        self.assertEqual(merged.status, 200)
        self.assertEqual(merged.json(), {
            "ok": True,
            "methods": {"email": True, "discord": True},
            "account": {"name": "ColonyQueen", "emailHint": "p***@example.invalid"},
        })

        # 6. Single-use token is consumed; Account B's sessions & email row are gone; data moved to Account A.
        self.assert_error(self.post("merge-preview", discord_v, token=merge_token), 400, "token")
        self.assert_error(self.post("confirm-merge", discord_v, token=merge_token), 400, "token")
        self.assertFalse(self.rows("account_merge_tokens"))
        self.assertEqual(self.rows("email_accounts")[0][0], account_a)
        self.assertEqual(len(self.rows("email_accounts")), 1)
        self.assertIsNone(self.v.call("GET", "/hub/auth/methods").json()["account"])
        self.assertEqual(self.rig.call(self.rig.store.user_settings, account_a)[0], '{"theme":"obsidian"}')
        self.assertEqual({r[2] for r in self.rows("lines")}, {account_a})
        me_a = discord_v.call("GET", "/hub/me").json()
        self.assertEqual(me_a["you"]["name"], "ColonyQueen")

        # 7. BOTH Email login and Discord login now sign into the unified Account A.
        email_login = self.visitor()
        self.assertEqual(self.post("login", email_login, **self.fields).status, 200)
        self.assertEqual(email_login.call("GET", "/hub/me").json()["you"]["name"], "ColonyQueen")
        self.member()
        self.assertEqual({r[1] for r in self.rows("sessions")}, {account_a})

    def test_verified_account_merge_keep_target_and_expiry(self):
        # Accidental duplicate email account with default generated ant<10hex> name.
        self.verify()
        discord_v = self.member()
        account_a = self.user[0]
        self.assertEqual(self.post("link-email", discord_v, **self.fields).status, 200)
        for _ in range(100):
            if len(self.box) == 2:
                break
            time.sleep(.01)
        merge_token = self.token()
        preview = self.post("merge-preview", discord_v, token=merge_token).json()
        self.assertFalse(preview["chooseProfile"])

        # Expired merge token is rejected cleanly.
        self.rig.call(self.rig.store.db.execute, "UPDATE account_merge_tokens SET expires=0")
        self.rig.call(self.rig.store.db.commit)
        self.assert_error(self.post("merge-preview", discord_v, token=merge_token), 400, "token")
        self.assert_error(self.post("confirm-merge", discord_v, token=merge_token), 400, "token")

        # Re-requesting issues a fresh token and confirm keep="target" keeps Discord's profile.
        self.assertEqual(self.post("link-email", discord_v, **self.fields).status, 200)
        for _ in range(100):
            if len(self.box) == 3:
                break
            time.sleep(.01)
        fresh_token = self.token()
        res = self.post("confirm-merge", discord_v, token=fresh_token, keep="target")
        self.assertEqual(res.status, 200)
        self.assertEqual(res.json()["methods"], {"email": True, "discord": True})
        self.assertEqual(self.rows("email_accounts")[0][0], account_a)
        self.assertEqual(self.rig.call(self.rig.store.profile, account_a).username, self.user[1])

    def test_verified_account_merge_blocks_banned_and_muted_accounts(self):
        account_b = self.verify()
        discord_v = self.member()
        account_a = self.user[0]
        store = self.rig.store

        # Banned source blocks merge issuance silently (generic 200, zero token, zero email).
        self.rig.call(store.ban, account_b, "moderator")
        resp = self.post("link-email", discord_v, **self.fields)
        self.assertEqual((resp.status, resp.json()), (200, {"ok": True}))
        time.sleep(.05)
        self.assertEqual(len(self.box), 1)
        self.assertFalse(self.rows("account_merge_tokens"))
        self.rig.call(store.unban, account_b)

        # Actively muted target blocks merge issuance silently too.
        self.rig.call(store.mute, account_a, 300, "moderator")
        resp2 = self.post("link-email", discord_v, **self.fields)
        self.assertEqual((resp2.status, resp2.json()), (200, {"ok": True}))
        time.sleep(.05)
        self.assertEqual(len(self.box), 1)
        self.assertFalse(self.rows("account_merge_tokens"))
        self.rig.call(store.mute, account_a, 0, "moderator")

        # Token issued while clean, then source becomes muted/banned before confirmation -> 403 restricted.
        self.assertEqual(self.post("link-email", discord_v, **self.fields).status, 200)
        for _ in range(100):
            if len(self.box) == 2:
                break
            time.sleep(.01)
        merge_token = self.token()
        self.rig.call(store.mute, account_b, 300, "moderator")
        self.assert_error(self.post("merge-preview", discord_v, token=merge_token), 403, "restricted")
        self.assert_error(self.post("confirm-merge", discord_v, token=merge_token), 403, "restricted")
        self.rig.call(store.mute, account_b, 0, "moderator")
        self.rig.call(store.ban, account_a, "moderator")
        self.assert_error(self.post("merge-preview", discord_v, token=merge_token), 403, "restricted")
        self.assert_error(self.post("confirm-merge", discord_v, token=merge_token), 403, "restricted")
        # Credentials remain untouched.
        self.assertEqual(self.rows("email_accounts")[0][0], account_b)


class Transports(unittest.TestCase):
    def test_account_messages_are_multipart_and_escaped(self):
        for purpose, linking, subject, button, expiry in (
                ("verify", False, "Verify your Ants & Uncles email", "Verify Email & Sign In", "24 hours"),
                ("verify", True, "Confirm your linked email for Ants & Uncles", "Confirm & Link Email", "24 hours"),
                ("reset", False, "Reset your Ants & Uncles password", "Reset Password", "30 minutes")):
            with self.subTest(subject=subject):
                url = f"https://play.example.invalid/hub/auth/account#{purpose}=" + secrets.token_hex(32) + "<script>\"'&"
                title, text, markup = mailer.build_account_email(purpose, url, linking=linking)
                msg = mailer.build_message("accounts@example.invalid", "player@example.invalid", title, text, html=markup)
                decoded = message_from_bytes(msg.as_bytes(), policy=policy.default)
                self.assertEqual(decoded["Subject"], subject)
                self.assertIsNotNone(decoded["Date"])
                self.assertIsNotNone(parsedate_to_datetime(decoded["Date"]))
                self.assertRegex(decoded["Message-ID"], r"^<[^@<>\s]+@example\.invalid>$")
                self.assertEqual(decoded.get_content_type(), "multipart/alternative")
                parts = list(decoded.iter_parts())
                self.assertEqual([p.get_content_type() for p in parts], ["text/plain", "text/html"])
                self.assertEqual([p.get_content_charset() for p in parts], ["utf-8", "utf-8"])
                plain, rich = (p.get_content() for p in parts)
                self.assertEqual(plain.splitlines()[1], url)
                self.assertIn("Only continue if you requested this yourself.", plain)
                self.assertIn(expiry, plain)
                self.assertIn(expiry, rich)
                self.assertIn(html.escape(button), rich)
                self.assertIn('href="' + html.escape(url, quote=True) + '"', rich)
                self.assertIn('>' + html.escape(url) + '</a>', rich)
                self.assertNotIn(url, rich)
                self.assertIn('role="presentation"', rich)
                self.assertNotRegex(rich, r"(?i)<(script|svg|img|style|link)\b")

    def test_link_conflict_email_is_multipart_with_headers_and_no_token(self):
        subject, text, markup = mailer.build_link_conflict_email("https://play.example.invalid")
        self.assertEqual(subject, "Your Ants & Uncles email is already linked to another account")
        msg = mailer.build_message("accounts@example.invalid", "player@example.invalid", subject, text, html=markup)
        decoded = message_from_bytes(msg.as_bytes(), policy=policy.default)
        self.assertEqual(decoded["Subject"], subject)
        self.assertIsNotNone(decoded["Date"])
        self.assertIsNotNone(parsedate_to_datetime(decoded["Date"]))
        self.assertRegex(decoded["Message-ID"], r"^<[^@<>\s]+@example\.invalid>$")
        self.assertEqual(decoded.get_content_type(), "multipart/alternative")
        parts = list(decoded.iter_parts())
        self.assertEqual([p.get_content_type() for p in parts], ["text/plain", "text/html"])
        self.assertEqual([p.get_content_charset() for p in parts], ["utf-8", "utf-8"])
        plain, rich = (p.get_content() for p in parts)
        self.assertIn("Someone tried to link this email to another Ants & Uncles account.", plain)
        self.assertIn("Two different Discord accounts cannot be merged automatically.", plain)
        self.assertIn("If you didn't request this, you can safely ignore this email.", plain)
        self.assertIn("ACCOUNT NOTICE", rich)
        self.assertIn('role="presentation"', rich)
        self.assertIn("play.example.invalid", rich)
        self.assertNotIn("#verify=", plain)
        self.assertNotIn("#merge=", plain)
        self.assertNotIn("#verify=", rich)
        self.assertNotIn("#merge=", rich)
        self.assertNotIn("#reset=", rich)
        self.assertNotRegex(rich, r"(?i)<(script|svg|img|style|link)\b")
        for bad in ("javascript:alert(1)", "https://", "http://a\nb"):
            with self.assertRaises(ValueError):
                mailer.build_link_conflict_email(bad)

    def test_merge_email_is_multipart_with_headers_and_escaped(self):
        url = "https://play.example.invalid/hub/auth/account#merge=" + secrets.token_hex(32) + "<script>\"'&"
        subject, text, markup = mailer.build_merge_email(url)
        self.assertEqual(subject, "Confirm merging your Ants & Uncles accounts")
        msg = mailer.build_message("accounts@example.invalid", "player@example.invalid", subject, text, html=markup)
        decoded = message_from_bytes(msg.as_bytes(), policy=policy.default)
        self.assertEqual(decoded["Subject"], subject)
        self.assertIsNotNone(decoded["Date"])
        self.assertIsNotNone(parsedate_to_datetime(decoded["Date"]))
        self.assertRegex(decoded["Message-ID"], r"^<[^@<>\s]+@example\.invalid>$")
        self.assertEqual(decoded.get_content_type(), "multipart/alternative")
        parts = list(decoded.iter_parts())
        self.assertEqual([p.get_content_type() for p in parts], ["text/plain", "text/html"])
        plain, rich = (p.get_content() for p in parts)
        self.assertEqual(plain.splitlines()[1], url)
        self.assertIn("30 minutes", plain)
        self.assertIn("30 minutes", rich)
        self.assertIn("ACCOUNT MERGE", rich)
        self.assertIn('href="' + html.escape(url, quote=True) + '"', rich)
        self.assertNotIn(url, rich)
        self.assertNotRegex(rich, r"(?i)<(script|svg|img|style|link)\b")
        for bad in ("javascript:alert(1)", "https://", "http://a\nb"):
            with self.assertRaises(ValueError):
                mailer.build_merge_email(bad)

    def test_reject_unsafe_links_and_clean_headers(self):
        for url in ("javascript:alert(1)", "data:text/html,bad", "//example.invalid", "https://", "http://a\nb"):
            with self.assertRaises(ValueError):
                mailer.build_account_email("verify", url)
        msg = mailer.build_message("accounts@\r\nexample.invalid", "player@\nexample.invalid", "Test\r\nBcc: bad", "Body")
        self.assertIsNone(msg["Bcc"])
        self.assertEqual(msg["Subject"], "TestBcc: bad")
        self.assertEqual(msg.get_content_type(), "text/plain")
        box = []
        self.assertTrue(mailer.Mailer(capture=box).send("player@example.invalid", "Test", "Body"))
        self.assertEqual(box, [("player@example.invalid", "Test", "Body")])

    def test_smtp(self):
        for port, protocol in (("465", "SMTP_SSL"), ("587", "SMTP")):
            with self.subTest(port=port), patch("smtplib." + protocol) as connection:
                transport = mailer.Mailer({"ANTS_HUB_SMTP_HOST": "localhost", "ANTS_HUB_SMTP_PORT": port,
                                           "ANTS_HUB_SMTP_FROM": "accounts@example.invalid"})
                self.assertTrue(transport.send("player@example.invalid", "Message", "Body"))
                client = connection.return_value
                self.assertEqual(client.starttls.called, port == "587")
                client.send_message.assert_called_once()
                self.assertFalse(client.send_message.call_args.args[0].is_multipart())
                subject, text, markup = mailer.build_account_email("reset", "https://example.invalid/#reset=token")
                self.assertTrue(transport.send("player@example.invalid", subject, text, html=markup))
                msg = client.send_message.call_args.args[0]
                self.assertEqual(msg.get_content_type(), "multipart/alternative")
                self.assertIsNotNone(parsedate_to_datetime(msg["Date"]))
                self.assertRegex(msg["Message-ID"], r"^<[^@<>\s]+@example\.invalid>$")
                self.assertEqual(msg.get_body(("html",)).get_content().strip(), markup)
                self.assertEqual(msg.get_body(("plain",)).get_content().strip(), text)

    def maria_store(self, clock):
        import fake_mariadb
        from hub.store import mariadb, mariadb_conn
        server = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(server.close)
        config = mariadb_conn.MariaDbConfig(host="localhost", user="u", password=secrets.token_hex(),
                                            database="ants_hub", tls="off")
        store = mariadb.MariaDbStore(config, clock=lambda: clock[0], connect_fn=server.connect)
        self.addCleanup(store.close)
        return store

    def test_mariadb_unlink_and_forget(self):
        store = self.maria_store([1000])
        account = db.discord_account(store, flow.OLD)
        session = secrets.token_hex(32)
        store.add_session(session, account, "player", 300, 10, 100)
        store.set_profile(account, "player", "", 100)
        store.add_line(account, "player", "hello", False)
        store.save_user_settings(account, "{}")
        email = "test@example.invalid"
        digest = secrets.token_hex(32)

        def link():
            self.assertTrue(db.issue(store, "verify", email, "stored", digest, session))
            self.assertEqual(db.unlink_discord(store, account), "last_method")
            self.assertEqual(db.consume(store, digest, "verify", None), account)
            self.assertEqual(db.methods(store, account), {"email": True, "discord": True})
            self.assertTrue(db.issue(store, "reset", email, None, digest, None))

        link()
        self.assertEqual(db.unlink_email(store, account), "ok")
        self.assertIsNone(db.credentials(store, email))
        self.assertIsNone(db.consume(store, digest, "reset", "changed"))
        self.assertEqual(db.unlink_discord(store, account), "last_method")
        link()
        self.assertEqual(db.unlink_discord(store, account), "ok")
        self.assertIsNone(db.discord_id(store, account))
        self.assertEqual(db.unlink_email(store, account), "last_method")
        self.assertEqual(db.discord_account(store, account, session), account)
        self.assertEqual(db.unlink_discord(store, account), "ok")
        self.assertEqual(db.discord_account(store, flow.fd.snowflake(800), session), account)
        tables = ("email_accounts", "email_tokens", "discord_links", "discord_unlinked",
                  "profiles", "sessions", "lines", "user_settings")
        for table in tables:
            self.assertTrue(store._fetchone(f"SELECT 1 FROM `{table}`"), table)
        store.forget(account)
        for table in tables:
            self.assertIsNone(store._fetchone(f"SELECT 1 FROM `{table}`"), table)

    def test_mariadb_credentials_and_expired_reset(self):
        clock = [1000]
        store = self.maria_store(clock)
        email = "test@example.invalid"
        digest = secrets.token_hex(32)
        self.assertTrue(db.issue(store, "verify", email, "stored", digest, None))
        account = db.consume(store, digest, "verify", None)
        self.assertEqual(db.credentials(store, email), (account, "stored"))
        self.assertTrue(db.issue(store, "reset", email, None, digest, None))
        clock[0] += 1801
        self.assertIsNone(db.consume(store, digest, "reset", "changed"))
        self.assertEqual(db.credentials(store, email), (account, "stored"))

        # Linking an already-verified email-only account from a separate Discord-only account
        # issues a merge token; linking from an account that already has an email reports self_exists.
        discord_acct = db.discord_account(store, flow.OLD)
        discord_sess = secrets.token_hex(32)
        store.add_session(discord_sess, discord_acct, "player", 300, 10, 100)
        merge_digest = secrets.token_hex(32)
        self.assertEqual(
            db.issue_status(store, "verify", email, "other", merge_digest, discord_sess),
            "merge_issued",
        )
        own_sess = secrets.token_hex(32)
        store.add_session(own_sess, account, "owner", 300, 10, 100)
        self.assertEqual(
            db.issue_status(store, "verify", "another@example.invalid", "other", secrets.token_hex(32), own_sess),
            "self_exists",
        )
        # If the email account also links a different Discord account, merge is replaced by email_conflict.
        self.assertEqual(db.discord_account(store, flow.fd.snowflake(802), own_sess), account)
        self.assertEqual(
            db.issue_status(store, "verify", email, "other", secrets.token_hex(32), discord_sess),
            "email_conflict",
        )

    def test_mariadb_verified_account_merge_parity(self):
        clock = [1000]
        store = self.maria_store(clock)
        email = "merge@example.invalid"
        v_digest = secrets.token_hex(32)
        self.assertTrue(db.issue(store, "verify", email, "stored_hash", v_digest, None))
        source = db.consume(store, v_digest, "verify", None)
        store.set_profile(source, "ant0123456789", "", 100)
        self.assertIsNone(store.nick_put(source, "MergeQueen", "mergequeen", "mergequeen", 1000, "ANT", 2000))
        store.save_user_settings(source, '{"sfx":true}')
        store.add_line(source, "MergeQueen", "chat from source", False)
        src_sess = secrets.token_hex(32)
        store.add_session(src_sess, source, "ant0123456789", 600, 10, 100)
        peer = db.discord_account(store, flow.fd.snowflake(803))
        store.follow_add(store.ref(source), store.ref(peer), "friend")
        store.ignore_add(store.ref(source), store.ref(peer), "friend")
        store.active_match_set(source, "room-1", 0, "ab" * 16, "wss://play.example.invalid/ws", "TREASURE.LVL", 2000)

        target = db.discord_account(store, flow.OLD)
        store.set_profile(target, "discord_king", "DiscordKing", 100)
        tgt_sess = secrets.token_hex(32)
        store.add_session(tgt_sess, target, "discord_king", 600, 10, 100)
        # Target already follows peer -> merge must deduplicate cleanly without duplicate key error.
        store.follow_add(store.ref(target), store.ref(peer), "friend")

        merge_digest = secrets.token_hex(32)
        self.assertEqual(db.issue_status(store, "verify", email, "ignored", merge_digest, tgt_sess), "merge_issued")

        # Wrong caller rejected, banned/muted rejected, legitimate caller previews & confirms atomically.
        self.assertEqual(db.preview_merge(store, merge_digest, source)[0], "wrong_account")
        store.ban(source, "moderator")
        self.assertEqual(db.preview_merge(store, merge_digest, target)[0], "restricted")
        self.assertEqual(db.confirm_merge(store, merge_digest, target, "source")[0], "restricted")
        store.unban(source)

        status, preview = db.preview_merge(store, merge_digest, target)
        self.assertEqual(status, "ok")
        self.assertEqual(preview["source_nick"], ("MergeQueen", "ANT"))

        status, merged = db.confirm_merge(store, merge_digest, target, "source")
        self.assertEqual(status, "ok")
        self.assertEqual(merged["target"], target)
        self.assertEqual(merged["source"], source)
        self.assertEqual(db.methods(store, target), {"email": True, "discord": True})
        self.assertEqual(db.credentials(store, email), (target, "stored_hash"))
        self.assertEqual(store.nick_row(target).nick, "MergeQueen")
        self.assertEqual(store.nick_row(target).tag, "ANT")
        self.assertIsNone(store.nick_row(source))
        self.assertEqual(store.user_settings(target)[0], '{"sfx":true}')
        self.assertIsNone(store.user_settings(source))
        self.assertFalse(store.has_login(source))
        self.assertTrue(store.has_login(target))
        self.assertIsNotNone(store.active_match_get(target))
        self.assertIsNone(store.active_match_get(source))
        self.assertEqual(store._fetchone("SELECT `account` FROM `lines`")[0], target)
        self.assertIsNone(store._fetchone("SELECT 1 FROM `account_merge_tokens`"))
        # Replay fails.
        self.assertEqual(db.confirm_merge(store, merge_digest, target, "source")[0], "token")

    def test_unlink_discord_clears_login_claim_sqlite_and_mariadb(self):
        for label, store in (("sqlite", self._sqlite_store()), ("mariadb", self.maria_store([1000]))):
            with self.subTest(backend=label):
                account = db.discord_account(store, flow.OLD)
                sess = secrets.token_hex(32)
                store.add_session(sess, account, "maple_user", 600, 10, 100)
                v_digest = secrets.token_hex(32)
                self.assertTrue(db.issue(store, "verify", "claim@example.invalid", "hash", v_digest, sess))
                self.assertEqual(db.consume(store, v_digest, "verify", None), account)
                self.assertTrue(store.login_claim(account, "maplehero", int(store.clock()) + 3600))
                other = "90000000000000000077"
                self.assertFalse(store.login_claim(other, "maplehero", int(store.clock()) + 3600))
                self.assertEqual(db.unlink_discord(store, account), "ok")
                # Unlinking Discord releases the login_claim immediately so the Discord account keeps its display name.
                self.assertTrue(store.login_claim(other, "maplehero", int(store.clock()) + 3600))

    def _sqlite_store(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        st = SqliteStore(os.path.join(tmp.name, "hub.db"), clock=lambda: 1000.0)
        st.ensure_accounts()
        self.addCleanup(st.close)
        return st

    def test_confirm_merge_combines_challenge_players_names_and_clears_claims_sqlite_and_mariadb(self):
        for label, store in (("sqlite", self._sqlite_store()), ("mariadb", self.maria_store([1000]))):
            with self.subTest(backend=label):
                if hasattr(store, "_pool"):
                    with store._pool.transaction() as conn:
                        with contextlib.closing(conn.cursor()) as cur:
                            cur.execute(
                                "CREATE TABLE IF NOT EXISTS `challenge_names` ("
                                "`name` VARCHAR(64) NOT NULL, `account` VARCHAR(64) NOT NULL, `issued` BIGINT NOT NULL, "
                                "PRIMARY KEY (`name`))"
                            )
                            cur.execute(
                                "CREATE TABLE IF NOT EXISTS `challenge_players` ("
                                "`account` VARCHAR(64) NOT NULL, `name` VARCHAR(64) NOT NULL, "
                                "`bot_challenge_rating` INT NOT NULL, `wins` INT NOT NULL, `losses` INT NOT NULL, "
                                "`streak` INT NOT NULL, `splits_json` VARCHAR(2048) NOT NULL DEFAULT '{}', "
                                "PRIMARY KEY (`account`))"
                            )
                else:
                    store.db.executescript(
                        "CREATE TABLE IF NOT EXISTS challenge_names (name TEXT PRIMARY KEY, account TEXT NOT NULL, issued INTEGER NOT NULL);"
                        "CREATE TABLE IF NOT EXISTS challenge_players (account TEXT PRIMARY KEY, name TEXT NOT NULL, bot_challenge_rating INTEGER NOT NULL, wins INTEGER NOT NULL, losses INTEGER NOT NULL, streak INTEGER NOT NULL, splits_json TEXT NOT NULL DEFAULT '{}');"
                    )

                email = "leader@example.invalid"
                v_digest = secrets.token_hex(32)
                self.assertTrue(db.issue(store, "verify", email, "stored_hash", v_digest, None))
                source = db.consume(store, v_digest, "verify", None)
                store.set_profile(source, "maple_user", "MapleHero", 100)
                self.assertIsNone(store.nick_put(source, "MapleHero", "maplehero", "maplehero", 1000, "ANT", 2000))
                self.assertTrue(store.login_claim(source, "maplehero", 5000))

                target = db.discord_account(store, flow.OLD)
                store.set_profile(target, "maple_user", "MapleHero", 100)
                self.assertTrue(store.login_claim(target, "maple_user", 5000))
                tgt_sess = secrets.token_hex(32)
                store.add_session(tgt_sess, target, "maple_user", 600, 10, 100)

                src_splits = json.dumps({"1v1|TREASURE.LVL": [1230, 5, 1, 3], "1v2|TREASURE.LVL": [1220, 2, 0, 2]})
                tgt_splits = json.dumps({"1v1|TREASURE.LVL": [1212, 1, 0, 1], "1v1|ISLANDS.LVL": [1190, 0, 1, 0]})
                with db.transaction(store) as q:
                    q("INSERT INTO `challenge_names` (`name`,`account`,`issued`) VALUES (?,?,?)", "[ANT] MapleHero", source, 900)
                    q("INSERT INTO `challenge_names` (`name`,`account`,`issued`) VALUES (?,?,?)", "maple_user", target, 950)
                    q("INSERT INTO `challenge_players` (`account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`,`splits_json`) VALUES (?,?,?,?,?,?,?)",
                      source, "[ANT] MapleHero", 1245, 7, 1, 3, src_splits)
                    q("INSERT INTO `challenge_players` (`account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`,`splits_json`) VALUES (?,?,?,?,?,?,?)",
                      target, "maple_user", 1205, 1, 1, 1, tgt_splits)

                merge_digest = secrets.token_hex(32)
                self.assertEqual(db.issue_status(store, "verify", email, "ignored", merge_digest, tgt_sess), "merge_issued")
                status, merged = db.confirm_merge(store, merge_digest, target, "source")
                self.assertEqual(status, "ok")

                with db.transaction(store) as q:
                    rows = q("SELECT `account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`,`splits_json` FROM `challenge_players`").fetchall()
                    names = dict(q("SELECT `name`,`account` FROM `challenge_names`").fetchall())
                    claims = q("SELECT `account`,`key` FROM `login_claim`").fetchall()
                self.assertEqual(len(rows), 1)
                acct, name, rating, wins, losses, streak, raw_splits = rows[0]
                self.assertEqual((acct, name, rating, wins, losses, streak), (target, "[ANT] MapleHero", 1250, 8, 2, 3))
                splits = json.loads(raw_splits)
                self.assertEqual(splits["1v1|TREASURE.LVL"], [1242, 6, 1, 3])
                self.assertEqual(splits["1v2|TREASURE.LVL"], [1220, 2, 0, 2])
                self.assertEqual(splits["1v1|ISLANDS.LVL"], [1190, 0, 1, 0])
                self.assertEqual(names, {"[ANT] MapleHero": target, "maple_user": target})
                self.assertEqual(claims, [])
