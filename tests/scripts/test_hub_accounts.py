"""Real HTTP, local fake OAuth provider and captured outbound mail."""
import json
import secrets
import time
import unittest
from unittest.mock import patch
from urllib.parse import urlsplit

import test_hub_login as flow
from hub import mailer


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

    def register(self):
        self.assertEqual(self.post("register", **self.fields).status, 200)
        self.assertEqual(self.box[-1][0], "player@example.invalid")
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
        start = self.post("link-discord")
        self.assertEqual(start.status, 200)
        self.assertEqual(self.v.callback(self.v.at_discord(start.json()["url"])).status, 302)
        self.member()
        self.assertEqual({r[1] for r in self.rows()}, {account})
        self.assertEqual(self.rows("discord_links"), [(self.user[0], account)])
        from hub.store.accounts import discord_id
        self.assertEqual(self.rig.call(discord_id, self.rig.store, account), self.user[0])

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

    def test_account_form_and_methods(self):
        page = self.v.call("GET", "/hub/auth/account")
        self.assertIn("Continue with Discord", page.text())
        self.assertIn("Create Account with Email", page.text())
        self.assertNotIn("@NONCE@", page.text())
        self.assertEqual(self.v.call("POST", "/hub/auth/login", site="cross-site").status, 403)
        self.verify()
        self.assertEqual(self.v.call("GET", "/hub/auth/methods").json()["methods"],
                         {"email": True, "discord": False})


class Transports(unittest.TestCase):
    def test_smtp(self):
        for port, protocol in (("465", "SMTP_SSL"), ("587", "SMTP")):
            with self.subTest(port=port), patch("smtplib." + protocol) as connection:
                transport = mailer.Mailer({"ANTS_HUB_SMTP_HOST": "localhost", "ANTS_HUB_SMTP_PORT": port,
                                           "ANTS_HUB_SMTP_FROM": "accounts@example.invalid"})
                self.assertTrue(transport.send("player@example.invalid", "Message", "Body"))
                client = connection.return_value
                self.assertEqual(client.starttls.called, port == "587")
                client.send_message.assert_called_once()

    def test_mariadb_credentials_and_expired_reset(self):
        import fake_mariadb
        from hub.store import accounts, mariadb, mariadb_conn
        server = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(server.close)
        config = mariadb_conn.MariaDbConfig(host="127.0.0.1", user="u", password=secrets.token_hex(),
                                            database="ants_hub", tls="off")
        clock = [1000]
        store = mariadb.MariaDbStore(config, clock=lambda: clock[0], connect_fn=server.connect)
        self.addCleanup(store.close)
        email = "test@example.invalid"
        digest = secrets.token_hex(32)
        self.assertTrue(accounts.issue(store, "verify", email, "stored", digest, None))
        account = accounts.consume(store, digest, "verify", None)
        self.assertEqual(accounts.credentials(store, email), (account, "stored"))
        self.assertTrue(accounts.issue(store, "reset", email, None, digest, None))
        clock[0] += 1801
        self.assertIsNone(accounts.consume(store, digest, "reset", "changed"))
        self.assertEqual(accounts.credentials(store, email), (account, "stored"))
