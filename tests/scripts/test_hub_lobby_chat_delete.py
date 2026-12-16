#!/usr/bin/env python3
"""End-to-end tests for main lobby chat message deletion across HTTP admin door, WebSocket, and MariaDB."""
import asyncio
import hashlib
import json
import os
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

import fake_discord as fd  # noqa: E402
import fake_mariadb  # noqa: E402
import hub_client as hc  # noqa: E402
import hub_rig  # noqa: E402
from test_hub_core import ALICE, BOB, FakePeer, World  # noqa: E402
from hub import chat as chatmod, limits as limitmod, session as sessionmod, store as storemod  # noqa: E402
from hub.store import mariadb, mariadb_conn  # noqa: E402

SECRET = "testing-lobby-del-key-0b8e2d71a4c6f"
OWNER = "9200000000000001"
ADMIN = "9200000000000002"
ADMIN2 = "9200000000000003"
MOD = "9200000000000004"
MOD2 = "9200000000000005"
PLAIN = "9200000000000006"
NAMES = {
    OWNER: "olive.owner",
    ADMIN: "adam.admin",
    ADMIN2: "ada.admin",
    MOD: "molly.mod",
    MOD2: "mark.mod",
    PLAIN: "pat.plain",
}
OPTIONS = dict(
    roles_grace_seconds=0.3,
    roles_refill_seconds=0.01,
    roles_jitter=0.0,
    tick_seconds=0.05,
    sockets_per_address=50,
    frame_burst=1000,
    frame_refill_seconds=0.001,
    discord_seconds=1.0,
    discord_connect_seconds=1.0,
    roles_pause_seconds=60.0,
    admin_lookups_burst=50,
    admin_lookups_refill_seconds=0.01,
)


def send_json(client, payload):
    client.send(hc.frame(1, json.dumps(payload).encode("utf-8")))


def wait_for(client, predicate, timeout=10.0):
    end = time.monotonic() + timeout
    seen = []
    while True:
        left = end - time.monotonic()
        if left <= 0:
            raise AssertionError("matching frame not received within %.1fs; seen=%r" % (timeout, seen))
        msg = client.recv_json(max(0.05, left))
        seen.append(msg)
        if predicate(msg):
            return msg


class TestHttpAdminLobbyDelete(unittest.TestCase):
    """POST /hub/admin/api/del auth, CSRF, Origin, role hierarchy, audit log, live broadcast, and persistence."""

    def setUp(self):
        self.fake = fd.FakeDiscord()
        self.addCleanup(self.fake.close)
        self.fake.members = {
            OWNER: [],
            ADMIN: [fd.ROLE_ADMIN],
            ADMIN2: [fd.ROLE_ADMIN],
            MOD: [fd.ROLE_MOD],
            MOD2: [fd.ROLE_MOD],
            PLAIN: [],
        }
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.db_path = os.path.join(self.tmp.name, "hub.sqlite")
        self.rig = hub_rig.Rig(
            member_fake=self.fake,
            owner=OWNER,
            recheck=60,
            db=self.db_path,
            env={"ANTS_ADMIN_GATE_SECRET": SECRET},
            **OPTIONS,
        )
        self.rig.__enter__()
        self.addCleanup(self.rig.__exit__, None, None, None)
        self.tokens = {}
        self.count = 0
        self.sockets = []
        self.addCleanup(self.close_sockets)
        for account, name in NAMES.items():
            self.rig.call(self.rig.store.set_profile, account, name, "", 1000)

    def close_sockets(self):
        for c in self.sockets:
            c.close()

    def call(self, method, path, account=None, body=None, site="same-origin", origin="default", csrf="default"):
        self.count += 1
        pairs = [("X-Client-Address", "198.51.100.%d" % (self.count % 200 + 1))]
        if account:
            pairs.append(("X-Hub-Test-Login", "%s:%s" % (account, NAMES[account])))
        if site is not None:
            pairs.append(("Sec-Fetch-Site", site))
        if method == "POST":
            if origin is not None:
                pairs.append(("Origin", hc.SITE if origin == "default" else origin))
            pairs.append(("Content-Type", "application/json"))
            if csrf is not None:
                pairs.append(("X-Ants-Csrf", self.token(account) if csrf == "default" else csrf))
        data = json.dumps(body).encode("utf-8") if body is not None else b""
        return hc.request(self.rig.port, method, path, pairs, body=data, timeout=15.0)

    def token(self, account):
        if account not in self.tokens:
            r = self.call("GET", "/hub/admin/api/me", account)
            self.tokens[account] = r.json()["csrf"] if r.status == 200 else "0" * 64
        return self.tokens[account]

    def ws_connect(self, account=None):
        login = ("%s:%s" % (account, NAMES[account])) if account else None
        c = hc.Client(self.rig.port, login=login, timeout=15.0)
        self.sockets.append(c)
        self.assertTrue(c.ok, c.status)
        welcome = c.recv_json()
        return c, welcome

    def test_auth_csrf_origin_role_hierarchy_broadcast_audit_and_persistence(self):
        plain_ws, _ = self.ws_connect(PLAIN)
        guest_ws, _ = self.ws_connect(None)
        plain_ws.say("regular player message")
        plain_line = wait_for(plain_ws, lambda m: m.get("t") == "line" and m.get("text") == "regular player message")
        wait_for(guest_ws, lambda m: m.get("t") == "line" and m.get("id") == plain_line["id"])
        line_id = plain_line["id"]

        # 401 unauthenticated
        r = self.call("POST", "/hub/admin/api/del", account=None, body={"line": line_id}, csrf="0" * 64)
        self.assertEqual((r.status, r.json()), (401, {"error": "login"}))

        # 403 regular user and moderator (admin door is admin/owner only)
        r = self.call("POST", "/hub/admin/api/del", account=PLAIN, body={"line": line_id}, csrf="0" * 64)
        self.assertEqual((r.status, r.json()), (403, {"error": "admin"}))
        r = self.call("POST", "/hub/admin/api/del", account=MOD, body={"line": line_id}, csrf="0" * 64)
        self.assertEqual((r.status, r.json()), (403, {"error": "admin"}))

        # 403 bad CSRF, missing CSRF, bad Origin, bad Sec-Fetch-Site
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": line_id}, csrf="f" * 64).status,
            403,
        )
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": line_id}, csrf=None).status,
            403,
        )
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": line_id}, origin="https://evil.example").status,
            403,
        )
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": line_id}, site="cross-site").status,
            403,
        )

        # 404 unknown line id
        r = self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": 999999})
        self.assertEqual((r.status, r.json()), (404, {"error": "bad"}))

        # 200 admin deletes regular player's message -> live del broadcast + audit log
        r = self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": line_id})
        self.assertEqual((r.status, r.json()), (200, {"ok": True}))
        wait_for(plain_ws, lambda m: m.get("t") == "del" and m.get("id") == line_id)
        wait_for(guest_ws, lambda m: m.get("t") == "del" and m.get("id") == line_id)

        # Audit log records actor ref, action "del", target ref, and line id detail
        actions = self.rig.call(self.rig.store.actions, 0, 20)
        admin_ref = self.rig.call(self.rig.hub.chat.ref, ADMIN)
        plain_ref = self.rig.call(self.rig.hub.chat.ref, PLAIN)
        self.assertTrue(
            any(
                a.actor == admin_ref and a.action == "del" and a.target == plain_ref and a.detail == str(line_id)
                for a in actions
            ),
            actions,
        )

        # 404 on repeat deletion of already-deleted id
        r = self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": line_id})
        self.assertEqual((r.status, r.json()), (404, {"error": "bad"}))

        # Admin deletes mod's line (200); admin cannot delete peer admin's line (403); owner deletes peer admin's line (200)
        mod_line_id = self.rig.call(self.rig.store.add_line, MOD, NAMES[MOD], "mod line", False).id
        admin2_line_id = self.rig.call(self.rig.store.add_line, ADMIN2, NAMES[ADMIN2], "peer admin line", False).id
        sys_line_id = self.rig.call(self.rig.store.add_line, "", "", "system announcement", True).id

        self.assertEqual(self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": mod_line_id}).status, 200)
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=ADMIN, body={"line": admin2_line_id}).status,
            403,
        )
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=OWNER, body={"line": admin2_line_id}).status,
            200,
        )
        self.assertEqual(
            self.call("POST", "/hub/admin/api/del", account=OWNER, body={"line": sys_line_id}).status,
            200,
        )

        # Reconnecting WebSocket client never sees deleted lines in welcome.history
        _, fresh_welcome = self.ws_connect(None)
        history_ids = {m["id"] for m in fresh_welcome["history"]}
        for deleted_id in (line_id, mod_line_id, admin2_line_id, sys_line_id):
            self.assertNotIn(deleted_id, history_ids)

        # Reopening SQLite store directly never resurrects deleted lines
        reopened = storemod.Store(self.db_path)
        self.addCleanup(reopened.close)
        reopened_ids = {row.id for row in reopened.recent_lines(100)}
        for deleted_id in (line_id, mod_line_id, admin2_line_id, sys_line_id):
            self.assertNotIn(deleted_id, reopened_ids)


class TestWsLobbyChatDelete(unittest.TestCase):
    """WebSocket structured {"t":"del","id":n} and /del <id> for Web, Desktop Bearer, roles, and fail-closed checks."""

    def test_ws_structured_del_permissions_validation_and_persistence(self):
        w = World(mods=())
        self.addCleanup(w.close)
        w.roles.roles.update({MOD: "mod", MOD2: "mod", ADMIN: "admin", ADMIN2: "admin", OWNER: "admin"})

        mod_p = w.join(sessionmod.Identity(MOD, NAMES[MOD], False))
        mod2_p = w.join(sessionmod.Identity(MOD2, NAMES[MOD2], False))
        admin_p = w.join(sessionmod.Identity(ADMIN, NAMES[ADMIN], False))
        admin2_p = w.join(sessionmod.Identity(ADMIN2, NAMES[ADMIN2], False))
        alice_p = w.join(ALICE)
        bob_p = w.join(BOB)
        guest_p = w.join(None)

        w.say(alice_p, "alice line 1")
        alice_line1 = alice_p.kinds("line")[-1]["id"]
        w.say(alice_p, "alice line 2")
        alice_line2 = alice_p.kinds("line")[-1]["id"]
        w.say(mod_p, "mod own line")
        mod_own_id = mod_p.kinds("line")[-1]["id"]
        w.say(mod2_p, "mod2 line")
        mod2_line_id = mod2_p.kinds("line")[-1]["id"]
        w.say(admin2_p, "admin2 line")
        admin2_line_id = admin2_p.kinds("line")[-1]["id"]

        for p in (mod_p, mod2_p, admin_p, admin2_p, alice_p, bob_p, guest_p):
            p.sent.clear()

        # Guest -> err login
        w.chat.on_text(guest_p, json.dumps({"t": "del", "id": alice_line1}))
        self.assertEqual(guest_p.kinds("err")[-1]["code"], "login")

        # Regular user -> err power on t:del, reply unknown on /del
        w.chat.on_text(bob_p, json.dumps({"t": "del", "id": alice_line1}))
        self.assertEqual(bob_p.kinds("err")[-1]["code"], "power")
        w.say(bob_p, "/del %d" % alice_line1)
        self.assertEqual(bob_p.kinds("reply")[-1], {"t": "reply", "c": "unknown", "r": "unknown"})

        # Malformed payloads -> err bad
        for bad in (
            {"t": "del"},
            {"t": "del", "id": True},
            {"t": "del", "id": "1"},
            {"t": "del", "id": 0},
            {"t": "del", "id": -5},
            {"t": "del", "id": 2 ** 62},
            {"t": "del", "id": alice_line1, "extra": 1},
        ):
            admin_p.sent.clear()
            w.chat.on_text(admin_p, json.dumps(bad))
            self.assertEqual(admin_p.kinds("err")[-1]["code"], "bad", bad)

        # Muted / banned staff cannot delete
        w.store.mute(MOD, 60, "test", "admin")
        mod_p.sent.clear()
        w.chat.on_text(mod_p, json.dumps({"t": "del", "id": alice_line1}))
        self.assertEqual(mod_p.kinds("err")[-1]["code"], "muted")
        w.store.mute(MOD, 0, "admin")

        w.store.ban(MOD, "test", "admin")
        mod_p.sent.clear()
        w.chat.on_text(mod_p, json.dumps({"t": "del", "id": alice_line1}))
        self.assertEqual(mod_p.kinds("err")[-1]["code"], "banned")
        w.store.unban(MOD)

        # Mod cannot delete peer mod's or admin's line
        mod_p.sent.clear()
        w.chat.on_text(mod_p, json.dumps({"t": "del", "id": mod2_line_id}))
        self.assertEqual(mod_p.kinds("err")[-1]["code"], "power")
        mod_p.sent.clear()
        w.chat.on_text(mod_p, json.dumps({"t": "del", "id": admin2_line_id}))
        self.assertEqual(mod_p.kinds("err")[-1]["code"], "power")

        # Mod deletes regular user's line via t:del -> live broadcast + ok + modlog
        for p in (mod_p, alice_p, guest_p):
            p.sent.clear()
        w.chat.on_text(mod_p, json.dumps({"t": "del", "id": alice_line1}))
        self.assertEqual(mod_p.kinds("ok")[-1]["c"], "del")
        for p in (mod_p, alice_p, guest_p):
            self.assertIn({"t": "del", "id": alice_line1}, p.kinds("del"))

        # Mod deletes own line -> succeeds, no peer target modlog note
        mod_p.sent.clear()
        w.chat.on_text(mod_p, json.dumps({"t": "del", "id": mod_own_id}))
        self.assertEqual(mod_p.kinds("ok")[-1]["c"], "del")

        # Admin deletes mod2's line and alice's second line; cannot delete peer admin2's line
        admin_p.sent.clear()
        w.chat.on_text(admin_p, json.dumps({"t": "del", "id": mod2_line_id}))
        self.assertEqual(admin_p.kinds("ok")[-1]["c"], "del")
        admin_p.sent.clear()
        w.chat.on_text(admin_p, json.dumps({"t": "del", "id": alice_line2}))
        self.assertEqual(admin_p.kinds("ok")[-1]["c"], "del")
        admin_p.sent.clear()
        w.chat.on_text(admin_p, json.dumps({"t": "del", "id": admin2_line_id}))
        self.assertEqual(admin_p.kinds("err")[-1]["code"], "power")

        # Repeat deletion -> err bad
        admin_p.sent.clear()
        w.chat.on_text(admin_p, json.dumps({"t": "del", "id": alice_line2}))
        self.assertEqual(admin_p.kinds("err")[-1]["code"], "bad")

        # Fresh Chat on same store never resurrects deleted lines
        reloaded = chatmod.Chat(w.store, w.roles, limitmod.Limits(), w.clock, None)
        ring_ids = {line.id for line in reloaded.ring}
        for gone in (alice_line1, alice_line2, mod_own_id, mod2_line_id):
            self.assertNotIn(gone, ring_ids)
        self.assertIn(admin2_line_id, ring_ids)

    def test_live_hub_me_desktop_bearer_owner_and_revoked_role_fail_closed(self):
        fake = fd.FakeDiscord()
        self.addCleanup(fake.close)
        fake.members = {
            OWNER: [],
            ADMIN: [fd.ROLE_ADMIN],
            MOD: [fd.ROLE_MOD],
            PLAIN: [],
        }
        rig = hub_rig.Rig(discord=fake, member_fake=fake, owner=OWNER, recheck=1, **OPTIONS)
        rig.__enter__()
        self.addCleanup(rig.__exit__, None, None, None)
        for acc, name in ((OWNER, NAMES[OWNER]), (ADMIN, NAMES[ADMIN]), (MOD, NAMES[MOD]), (PLAIN, NAMES[PLAIN])):
            rig.call(rig.store.set_profile, acc, name, "", 1000)

        # Create desktop Bearer sessions for ADMIN and PLAIN (hashed token stored in DB, raw token sent in Authorization header)
        admin_raw = "a" * 32
        plain_raw = "b" * 32
        rig.call(
            lambda: rig.store.add_session(
                hashlib.sha256(admin_raw.encode("ascii")).hexdigest(),
                ADMIN,
                NAMES[ADMIN],
                3600,
                5,
                100,
                kind="desktop",
            )
        )
        rig.call(
            lambda: rig.store.add_session(
                hashlib.sha256(plain_raw.encode("ascii")).hexdigest(),
                PLAIN,
                NAMES[PLAIN],
                3600,
                5,
                100,
                kind="desktop",
            )
        )

        # Connect WebSocket peers so Discord roles populate and verify /hub/me + /hub/desktop/me expose mod & role
        admin_ws = hc.Client(rig.port, origin=None, headers={"Authorization": "Bearer " + admin_raw}, timeout=15.0)
        self.addCleanup(admin_ws.close)
        self.assertTrue(admin_ws.ok, admin_ws.status)
        admin_welcome = admin_ws.recv_json()
        self.assertEqual(admin_welcome["t"], "welcome")
        if admin_welcome["you"]["role"] != "admin":
            wait_for(admin_ws, lambda m: m.get("t") == "you" and m["you"]["role"] == "admin")

        plain_ws = hc.Client(rig.port, origin=None, headers={"Authorization": "Bearer " + plain_raw}, timeout=15.0)
        self.addCleanup(plain_ws.close)
        self.assertTrue(plain_ws.ok, plain_ws.status)
        plain_ws.recv_json()

        me_admin = hc.request(rig.port, "GET", "/hub/desktop/me", {"Authorization": "Bearer " + admin_raw})
        self.assertEqual(me_admin.status, 200)
        self.assertEqual((me_admin.json()["you"]["mod"], me_admin.json()["you"]["role"]), (True, "admin"))

        me_plain = hc.request(rig.port, "GET", "/hub/desktop/me", {"Authorization": "Bearer " + plain_raw})
        self.assertEqual(me_plain.status, 200)
        self.assertEqual((me_plain.json()["you"]["mod"], me_plain.json()["you"]["role"]), (False, "none"))

        # Plain user sends two lines
        plain_ws.say("desktop delete target 1")
        line1 = wait_for(plain_ws, lambda m: m.get("t") == "line" and m.get("text") == "desktop delete target 1")
        wait_for(admin_ws, lambda m: m.get("t") == "line" and m.get("id") == line1["id"])

        plain_ws.say("desktop delete target 2")
        line2 = wait_for(plain_ws, lambda m: m.get("t") == "line" and m.get("text") == "desktop delete target 2")
        wait_for(admin_ws, lambda m: m.get("t") == "line" and m.get("id") == line2["id"])

        # Regular desktop user cannot delete via t:del
        send_json(plain_ws, {"t": "del", "id": line1["id"]})
        wait_for(plain_ws, lambda m: m.get("t") == "err" and m.get("code") == "power")

        # Admin over native desktop Bearer WS deletes line1 -> live del broadcast to both clients
        send_json(admin_ws, {"t": "del", "id": line1["id"]})
        wait_for(admin_ws, lambda m: m.get("t") == "del" and m.get("id") == line1["id"])
        wait_for(plain_ws, lambda m: m.get("t") == "del" and m.get("id") == line1["id"])

        # Revoke ADMIN's Discord role and wait past recheck+grace -> fail-closed rejection, line2 stays intact
        fake.members[ADMIN] = []
        time.sleep(1.6)
        send_json(admin_ws, {"t": "del", "id": line2["id"]})
        err_frame = wait_for(admin_ws, lambda m: m.get("t") == "err" and m.get("code") in ("power", "role"))
        self.assertIn(err_frame["code"], ("power", "role"))
        self.assertIn(line2["id"], {row.id for row in rig.call(rig.store.recent_lines, 50)})

        # Owner deletes line2 even with Discord down (no Discord lookup required for owner)
        owner_raw = "c" * 32
        rig.call(
            lambda: rig.store.add_session(
                hashlib.sha256(owner_raw.encode("ascii")).hexdigest(),
                OWNER,
                NAMES[OWNER],
                3600,
                5,
                100,
                kind="desktop",
            )
        )
        fake.member_mode = "status:500"
        owner_ws = hc.Client(rig.port, origin=None, headers={"Authorization": "Bearer " + owner_raw}, timeout=15.0)
        self.addCleanup(owner_ws.close)
        self.assertTrue(owner_ws.ok, owner_ws.status)
        owner_ws.recv_json()
        send_json(owner_ws, {"t": "del", "id": line2["id"]})
        wait_for(plain_ws, lambda m: m.get("t") == "del" and m.get("id") == line2["id"])
        self.assertNotIn(line2["id"], {row.id for row in rig.call(rig.store.recent_lines, 50)})


class TestMariaDbAsyncLobbyDelete(unittest.TestCase):
    """Async on_text_async {"t":"del","id":n} backed by MariaDbStore + AsyncStoreAdapter."""

    def test_mariadb_async_delete_broadcasts_audits_and_persists(self):
        now = [1_796_100_000.0]
        clock = lambda: now[0]
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(
            host="127.0.0.1", port=3306, user="u", password="p", database="ants_hub", tls="off", pool_size=4,
        )
        st = mariadb.MariaDbStore(cfg, clock=clock, connect_fn=srv.connect)
        self.addCleanup(st.close)
        adapter = storemod.AsyncStoreAdapter(st, max_workers=2)
        self.addCleanup(adapter.close)

        roles = hub_rig.FakeRoles(roles={ADMIN: "admin", PLAIN: "none"})
        chat = chatmod.Chat(st, roles, limitmod.Limits(), clock, None)
        chat.run_db = adapter.run

        admin_peer = FakePeer(sessionmod.Identity(ADMIN, NAMES[ADMIN], False))
        plain_peer = FakePeer(sessionmod.Identity(PLAIN, NAMES[PLAIN], False))
        guest_peer = FakePeer(None)
        for peer in (admin_peer, plain_peer, guest_peer):
            chat.peers.add(peer)
            chat.welcome(peer)
            peer.sent.clear()

        async def scenario():
            await chat.on_text_async(plain_peer, json.dumps({"t": "say", "text": "mariadb lobby line"}), adapter.run)
            line_id = plain_peer.kinds("line")[-1]["id"]
            for p in (admin_peer, plain_peer, guest_peer):
                p.sent.clear()

            # Regular user denied
            await chat.on_text_async(plain_peer, json.dumps({"t": "del", "id": line_id}), adapter.run)
            self.assertEqual(plain_peer.kinds("err")[-1]["code"], "power")

            # Admin deletes over async MariaDB path
            await chat.on_text_async(admin_peer, json.dumps({"t": "del", "id": line_id}), adapter.run)
            self.assertEqual(admin_peer.kinds("ok")[-1]["c"], "del")
            for p in (admin_peer, plain_peer, guest_peer):
                self.assertIn({"t": "del", "id": line_id}, p.kinds("del"))

            # Repeat delete rejected as bad
            admin_peer.sent.clear()
            await chat.on_text_async(admin_peer, json.dumps({"t": "del", "id": line_id}), adapter.run)
            self.assertEqual(admin_peer.kinds("err")[-1]["code"], "bad")
            return line_id

        line_id = asyncio.run(scenario())

        # MariaDB store and reloaded Chat never resurrect the deleted line; modlog contains the audit row
        self.assertNotIn(line_id, {row.id for row in st.recent_lines(50)})
        reloaded = chatmod.Chat(st, roles, limitmod.Limits(), clock, None)
        self.assertNotIn(line_id, {row.id for row in reloaded.ring})
        self.assertTrue(
            any(a.action == "del" and a.detail == str(line_id) for a in st.actions(0, 20)),
            st.actions(0, 20),
        )


if __name__ == "__main__":
    unittest.main()
