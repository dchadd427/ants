#!/usr/bin/env python3
"""Hub social & chat features (Issues #105, #107, #95, #102, and mod /pin + /unpin):

  TheReactions       (#105) emoji validation, toggle/persist/broadcast, SQLite + MariaDB parity, mutes/bans/rate limits, cleanup on delete/purge/forget
  TheWhispers        (#107) private whispers & Lobby Invites to authenticated players AND unauthenticated Guests, ignores, bans/mutes/rate limits
  TheClientPlatform  (#95)  client platform reporting on WS connect, exposed ONLY to authenticated Admins/Mods in presence frames
  TheDiscordChannels (#102) allowlisted public Discord #channel discovery (excluding private @everyone-denied & blocked channels) and welcome/broadcast delivery
  ThePinnedBanner    (mod)  /pin <text> and /unpin role checks, SQLite + MariaDB persistence across restart, welcome & broadcast delivery
"""
import asyncio
import json
import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, REPO)
sys.path.insert(0, HERE)

import fake_mariadb  # noqa: E402
from test_hub_core import World  # noqa: E402
from hub import channels as ch_mod, chat as chatmod, config as configmod, limits as limitmod, reactions as react_mod, session  # noqa: E402
from hub.store import mariadb as mariadb_store, mariadb_conn  # noqa: E402

ADMIN = session.Identity("7311000088880001", "admin_a", False)
MOD = session.Identity("7311000088880002", "mod_m", False)
ALICE = session.Identity("7311000088880003", "Alice", False, username="alice_u")
BOB = session.Identity("7311000088880004", "Bob", False, username="bob_u")
CAROL = session.Identity("7311000088880005", "Carol", False, username="carol_u")
YOUNG = session.Identity("7311000088880006", "Young", True, username="young_u")


def make_world(limits=None):
    w = World(mods=(), limits=limits or limitmod.Limits())
    w.roles.roles.update({ADMIN.account_id: "admin", MOD.account_id: "mod"})
    return w


def extract_chat_talk_emojis():
    """Decode all single-codepoint emojis from electron-client/renderer/chat_talk.js GROUPS table."""
    talk_path = os.path.join(REPO, "electron-client", "renderer", "chat_talk.js")
    with open(talk_path, "r", encoding="utf-8") as fh:
        src = fh.read()
    m = re.search(r"var GROUPS = \[(.*?)\n    \];", src, re.DOTALL)
    assert m, "GROUPS table not found in chat_talk.js"
    # Concatenate string literals inside each group entry
    strings = re.findall(r"'((?:[^'\\]|\\.)*)'", m.group(1))
    emojis = []
    cp = 0
    for s in strings:
        if ";" not in s:
            continue
        for token in s.split(";"):
            token = token.strip()
            if not token:
                continue
            if token.startswith("@"):
                cp = int(token[1:], 16)
            else:
                emojis.append(chr(cp))
                cp += 1
    return emojis


class TheReactions(unittest.TestCase):
    def test_valid_reaction_emoji_accepts_catalog_and_rejects_abuse(self):
        emojis = extract_chat_talk_emojis()
        self.assertGreater(len(emojis), 500)
        for em in emojis:
            self.assertTrue(react_mod.valid_reaction_emoji(em), "catalog emoji rejected: U+%04X %r" % (ord(em[0]), em))
        # Valid compound emojis: skin tone, ZWJ, regional flag, keycap, VS16.
        for ok in ("\U0001f44d\U0001f3fd", "\U0001f1fa\U0001f1f8", "1\ufe0f\u20e3", "\U0001f468\u200d\U0001f4bb", "\u2764\ufe0f"):
            self.assertTrue(react_mod.valid_reaction_emoji(ok), "valid emoji rejected: %r" % (ok,))
        # Invalid: ASCII text, markup, spaces, multi-emoji spam, control chars, non-str.
        for bad in ("", "hi", "123", "<script>", "\U0001f44d\U0001f44d", "\U0001f44d ", "a\U0001f44d", "\x00", 42, None):
            self.assertFalse(react_mod.valid_reaction_emoji(bad), "invalid reaction accepted: %r" % (bad,))

    def test_toggle_persist_broadcast_and_welcome_history(self):
        w = make_world()
        self.addCleanup(w.close)
        alice, bob, guest = w.join(ALICE), w.join(BOB), w.join(None)
        w.say(alice, "hello chat")
        line_id = alice.kinds("line")[0]["id"]

        # React with emojis beyond the old 6-emoji cap.
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f680"}))
        w.clock.now += 1
        w.chat.on_text(bob, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f680"}))
        w.chat.on_text(bob, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f355"}))

        frames = guest.kinds("react")
        self.assertEqual(len(frames), 3)
        self.assertEqual(frames[-1]["t"], "react")
        self.assertEqual(frames[-1]["id"], line_id)
        self.assertEqual(sorted(frames[-1]["reactions"]["\U0001f680"]), ["Alice", "Bob"])
        self.assertEqual(frames[-1]["reactions"]["\U0001f355"], ["Bob"])

        # Welcome includes persisted reactions.
        late = w.join(CAROL)
        hist = w.chat.welcome(late)["history"]
        self.assertEqual(sorted(hist[-1]["reactions"]["\U0001f680"]), ["Alice", "Bob"])
        self.assertEqual(hist[-1]["reactions"]["\U0001f355"], ["Bob"])

        # Toggle off removes Alice's and Bob's reaction; empty emoji disappears cleanly.
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f680"}))
        w.chat.on_text(bob, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f680"}))
        self.assertEqual(guest.kinds("react")[-1]["reactions"], {"\U0001f355": ["Bob"]})

        # Survives Chat restart against the same store.
        chat2 = chatmod.Chat(w.store, w.roles, w.chat.limits, w.clock, True)
        self.assertEqual(chat2.reactions.for_line(line_id), {"\U0001f355": ["Bob"]})

    def test_enforces_guest_ban_mute_young_rate_cap_and_deleted_lines(self):
        lim = limitmod.Limits(react_burst=3, react_refill_seconds=10.0, react_max_emojis=2)
        w = make_world(limits=lim)
        self.addCleanup(w.close)
        alice, bob, young, guest, mod = w.join(ALICE), w.join(BOB), w.join(YOUNG), w.join(None), w.join(MOD)
        w.say(alice, "test line")
        line_id = alice.kinds("line")[0]["id"]

        # Guest -> login error
        w.chat.on_text(guest, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertEqual(guest.codes()[-1], "login")

        # Young -> young error
        w.chat.on_text(young, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertEqual(young.codes()[-1], "young")

        # Invalid emoji -> bad
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "not-an-emoji"}))
        self.assertEqual(alice.codes()[-1], "bad")

        # Distinct emoji cap (max_emojis = 2) -> status == "full" returns err rate (count=False)
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f525"}))
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f680"}))
        self.assertEqual(alice.codes()[-1], "rate")
        self.assertEqual(set(w.chat.reactions.for_line(line_id).keys()), {"\U0001f44d", "\U0001f525"})

        # Rate limit (burst = 3 already spent by alice)
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertEqual(alice.codes()[-1], "rate")

        # Muted & banned refused; banning also wipes the banned account's existing reactions (matching MariaDB)
        w.chat.on_text(bob, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertIn("Bob", w.store.reactions_for_lines([line_id]).get(line_id, {}).get("\U0001f44d", []))
        w.store.mute(BOB.account_id, 10, "modref", "bob_u")
        w.chat.on_text(bob, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertEqual(bob.codes()[-1], "muted")
        w.store.mute(BOB.account_id, 0, "modref", "")
        w.store.ban(BOB.account_id, "modref", "bob_u")
        self.assertNotIn("Bob", w.store.reactions_for_lines([line_id]).get(line_id, {}).get("\U0001f44d", []))
        w.chat.on_text(bob, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertEqual(bob.codes()[-1], "banned")

        # Deleting line removes reactions from memory and DB
        w.say(mod, "/del %d" % line_id)
        self.assertIsNone(w.chat.reactions.for_line(line_id))
        self.assertEqual(w.store.reactions_for_lines([line_id]), {})
        w.clock.now += 60
        w.chat.on_text(alice, json.dumps({"t": "react", "id": line_id, "emoji": "\U0001f44d"}))
        self.assertEqual(alice.codes()[-1], "bad")

    def test_mariadb_store_parity_and_async_handler(self):
        now = [1_700_000_000.0]
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(host="127.0.0.1", user="u", password="p", database="ants_hub", tls="off")
        st = mariadb_store.MariaDbStore(cfg, clock=lambda: now[0], connect_fn=srv.connect)
        self.addCleanup(st.close)

        line = st.add_line(ALICE.account_id, ALICE.name, "hi mariadb", False)
        ref_a = st.ref(ALICE.account_id)
        ref_b = st.ref(BOB.account_id)
        status, grouped = st.reaction_toggle(line.id, ref_a, "Alice", "\U0001f389", max_emojis=2)
        self.assertEqual((status, grouped), ("added", {"\U0001f389": ["Alice"]}))
        now[0] += 1
        status, grouped = st.reaction_toggle(line.id, ref_b, "Bob", "\U0001f389", max_emojis=2)
        self.assertEqual((status, grouped), ("added", {"\U0001f389": ["Alice", "Bob"]}))
        self.assertEqual(st.reactions_for_lines([line.id]), {line.id: {"\U0001f389": ["Alice", "Bob"]}})
        # Deleting line cleans up reactions
        self.assertTrue(st.delete_line(line.id, ref_a))
        self.assertEqual(st.reactions_for_lines([line.id]), {})
        status, _ = st.reaction_toggle(line.id, ref_a, "Alice", "\U0001f389", max_emojis=2)
        self.assertEqual(status, "gone")

        # Async frame path
        w = make_world()
        self.addCleanup(w.close)
        alice, bob = w.join(ALICE), w.join(BOB)
        w.say(alice, "async test")
        lid = alice.kinds("line")[0]["id"]
        async def _run_db(fn, *args):
            return fn(*args)
        asyncio.run(w.chat.on_text_async(bob, json.dumps({"t": "react", "id": lid, "emoji": "\U0001f525"}), _run_db))
        self.assertEqual(alice.kinds("react")[-1]["reactions"], {"\U0001f525": ["Bob"]})


class TheWhispers(unittest.TestCase):
    def test_auth_whisper_and_lobby_invite_private_delivery(self):
        w = make_world()
        self.addCleanup(w.close)
        alice, bob, carol = w.join(ALICE), w.join(BOB), w.join(CAROL)
        w.chat.on_text(alice, json.dumps({
            "t": "whisper", "to": "Bob", "text": "Join my room!", "inviteCode": "ant-room_42",
        }))
        alice_w = alice.kinds("whisper")
        bob_w = bob.kinds("whisper")
        self.assertEqual(len(alice_w), 1)
        self.assertEqual(len(bob_w), 1)
        self.assertEqual(carol.kinds("whisper"), [])  # strictly private
        self.assertEqual(bob_w[0]["from"], "Alice")
        self.assertEqual(bob_w[0]["to"], "Bob")
        self.assertEqual(bob_w[0]["inviteCode"], "ant-room_42")

    def test_guest_lobby_invite_by_handle_and_name(self):
        w = make_world()
        self.addCleanup(w.close)
        alice, guest = w.join(ALICE), w.join(None)
        # Guest sets a friendly name via client hello
        w.chat.on_text(guest, json.dumps({"t": "client", "platform": "web", "guestName": "GuestFox"}))
        g_frame = guest.kinds("guest")[-1]
        handle = g_frame["h"]
        self.assertTrue(handle.startswith("g"))
        self.assertEqual(g_frame["name"], "GuestFox (Guest)")

        # Invite by explicit toGuest handle
        w.chat.on_text(alice, json.dumps({
            "t": "whisper", "toGuest": handle, "text": "Come play!", "inviteCode": "room99",
        }))
        gw = guest.kinds("whisper")
        self.assertEqual(len(gw), 1)
        self.assertEqual(gw[0]["from"], "Alice")
        self.assertEqual(gw[0]["to"], "GuestFox (Guest)")
        self.assertEqual(gw[0]["toGuest"], handle)
        self.assertEqual(gw[0]["inviteCode"], "room99")

        # Invite by unique guest name
        w.chat.on_text(alice, json.dumps({
            "t": "whisper", "to": "GuestFox (Guest)", "text": "Ready?",
        }))
        self.assertEqual(len(guest.kinds("whisper")), 2)

    def test_whisper_enforces_ignore_ban_mute_young_bad_code_and_rate(self):
        lim = limitmod.Limits(whisper_burst=2, whisper_refill_seconds=10.0)
        w = make_world(limits=lim)
        self.addCleanup(w.close)
        alice, bob, young, guest = w.join(ALICE), w.join(BOB), w.join(YOUNG), w.join(None)

        # Guest cannot initiate whisper
        w.chat.on_text(guest, json.dumps({"t": "whisper", "to": "Alice", "text": "hi"}))
        self.assertEqual(guest.codes()[-1], "login")

        # Young cannot whisper
        w.chat.on_text(young, json.dumps({"t": "whisper", "to": "Alice", "text": "hi"}))
        self.assertEqual(young.codes()[-1], "young")

        # Invalid inviteCode rejected
        w.chat.on_text(alice, json.dumps({"t": "whisper", "to": "Bob", "text": "hi", "inviteCode": "../bad code!"}))
        self.assertEqual(alice.codes()[-1], "bad")

        # Self whisper refused
        w.chat.on_text(alice, json.dumps({"t": "whisper", "to": "Alice", "text": "hi"}))
        self.assertEqual(alice.kinds("reply")[-1]["r"], "self")

        # Ignored recipient: sender still sees own echo, recipient receives NOTHING
        w.say(bob, "/ignore Alice")
        w.chat.on_text(alice, json.dumps({"t": "whisper", "to": "Bob", "text": "secret"}))
        self.assertEqual(len(alice.kinds("whisper")), 1)
        self.assertEqual(bob.kinds("whisper"), [])

        # Rate limit after burst=2
        w.chat.on_text(alice, json.dumps({"t": "whisper", "to": "Bob", "text": "two"}))
        w.chat.on_text(alice, json.dumps({"t": "whisper", "to": "Bob", "text": "three"}))
        self.assertEqual(alice.codes()[-1], "rate")

        # Async whisper path
        w.clock.now += 30
        async def _run_db(fn, *args):
            return fn(*args)
        asyncio.run(w.chat.on_text_async(bob, json.dumps({"t": "whisper", "to": "Alice", "text": "async dm"}), _run_db))
        self.assertEqual(alice.kinds("whisper")[-1]["text"], "async dm")


class TheClientPlatform(unittest.TestCase):
    def test_client_platform_visible_only_to_admins_and_mods(self):
        w = make_world()
        self.addCleanup(w.close)
        admin, mod, alice, bob, guest = w.join(ADMIN), w.join(MOD), w.join(ALICE), w.join(BOB), w.join(None)

        # Report platforms for alice, bob, and guest
        w.chat.on_text(alice, json.dumps({"t": "client", "platform": "electron-windows", "version": "1.2.3"}))
        w.chat.on_text(bob, json.dumps({"t": "client", "platform": "web-mobile"}))
        w.chat.on_text(guest, json.dumps({"t": "client", "platform": "electron-macos", "version": "1.2.3", "guestName": "GuestMac"}))

        # Invalid platform is rejected cleanly
        w.chat.on_text(bob, json.dumps({"t": "client", "platform": "evil-os", "version": "9.9.9"}))
        self.assertEqual(bob.codes()[-1], "bad")

        # Ask for fresh `who` snapshots for every role
        for p in (admin, mod, alice, bob, guest):
            w.chat.on_text(p, json.dumps({"t": "who"}))

        admin_who = admin.kinds("who")[-1]
        mod_who = mod.kinds("who")[-1]
        alice_who = alice.kinds("who")[-1]
        guest_who = guest.kinds("who")[-1]

        # Admin and Mod see client + client_ver on BOTH signed-in rows and guest rows
        for staff_who in (admin_who, mod_who):
            by_name = {r["name"]: r for r in staff_who["rows"]}
            self.assertEqual(by_name["Alice"]["client"], "electron-windows")
            self.assertEqual(by_name["Alice"]["client_ver"], "1.2.3")
            self.assertEqual(by_name["Bob"]["client"], "web-mobile")
            self.assertNotIn("client_ver", by_name["Bob"])
            guest_rows = [r for r in staff_who["rows"] if r.get("guest")]
            self.assertEqual(len(guest_rows), 1)
            self.assertEqual(guest_rows[0]["client"], "electron-macos")
            self.assertEqual(guest_rows[0]["client_ver"], "1.2.3")

        # Regular players and guests NEVER receive client or client_ver anywhere
        for pub_who in (alice_who, guest_who):
            for row in pub_who["rows"]:
                self.assertNotIn("client", row)
                self.assertNotIn("client_ver", row)


class TheDiscordChannels(unittest.TestCase):
    def test_public_channel_filtering_and_welcome_payload(self):
        guild_id = "111111111111111111"
        raw_channels = [
            # Public announcement channel -> INCLUDED
            {"id": "200000000000000001", "name": "whats-new", "type": 5, "position": 2, "permission_overwrites": []},
            # Public forum channel -> INCLUDED
            {"id": "200000000000000002", "name": "bug-report", "type": 15, "position": 1, "permission_overwrites": []},
            # Private channel (@everyone VIEW_CHANNEL 1<<10 denied) -> EXCLUDED
            {"id": "200000000000000003", "name": "staff-secret", "type": 0, "position": 0,
             "permission_overwrites": [{"id": guild_id, "type": 0, "deny": str(1 << 10)}]},
            # Voice channel (type 2) -> EXCLUDED
            {"id": "200000000000000004", "name": "voice-lounge", "type": 2, "position": 3, "permission_overwrites": []},
            # Category (type 4) -> EXCLUDED
            {"id": "200000000000000005", "name": "info-cat", "type": 4, "position": 0, "permission_overwrites": []},
            # Owner-blocked channel -> EXCLUDED
            {"id": "200000000000000006", "name": "blocked-public", "type": 0, "position": 4, "permission_overwrites": []},
        ]
        # Verify static parser (`slug:channel_id`) and rejection of malformed input
        static = ch_mod.parse_channels_env("bug-report:200000000000000002,whats-new:200000000000000001")
        self.assertEqual(static, (("bug-report", "200000000000000002"), ("whats-new", "200000000000000001")))
        with self.assertRaises(configmod.ConfigError):
            ch_mod.parse_channels_env("bad=abc")

        # Verify live discovery with block_all filter (`allow_write=False` -> block_all)
        w = make_world()
        self.addCleanup(w.close)
        w.store.discord_bridge_channel_set("200000000000000006", "blocked-public", False, 50)

        class FakeCfg:
            discord_guild = guild_id
            discord_channels = ()
            discord_bot_token = "bot-token-test"
            discord_bridge_token = ""

        class FakeClient:
            async def guild_channels(self, gid, token):
                assert gid == guild_id and token == "bot-token-test"
                return 200, raw_channels, {}

        ch = ch_mod.DiscordChannels(
            cfg=FakeCfg(),
            store=w.store,
            limits=limitmod.Limits(),
            clock=w.clock,
            log=None,
            client=FakeClient(),
        )
        broadcasted = []
        ch.on_change = lambda payload: broadcasted.append(payload)
        w.chat.channels = ch
        alice = w.join(ALICE)

        # Before refresh, no channels payload in welcome
        self.assertNotIn("channels", w.chat.welcome(alice))

        # Refresh discovers ONLY public non-blocked channels, sorted by slug name
        asyncio.run(ch.refresh_now())
        payload = ch.payload()
        self.assertEqual(payload["guild"], guild_id)
        self.assertEqual([c["name"] for c in payload["list"]], ["bug-report", "whats-new"])
        self.assertEqual(w.chat.welcome(alice)["channels"], payload)
        self.assertEqual(broadcasted, [payload])


class ThePinnedBanner(unittest.TestCase):
    def test_pin_and_unpin_permissions_broadcast_and_persistence(self):
        w = make_world()
        self.addCleanup(w.close)
        mod, alice, guest = w.join(MOD), w.join(ALICE), w.join(None)

        # Initially welcome omits `pin`
        self.assertNotIn("pin", w.chat.welcome(guest))

        # Regular player gets identical `unknown` reply (cannot see mod commands)
        w.say(alice, "/pin hacker message")
        self.assertEqual(alice.kinds("reply")[-1], {"t": "reply", "c": "unknown", "r": "unknown"})
        self.assertIsNone(w.store.pinned_get())

        # Unpin when nothing is pinned -> err bad
        w.say(mod, "/unpin")
        self.assertEqual(mod.codes()[-1], "bad")

        # Mod pins announcement
        w.say(mod, "/pin Tournament starts at 18:00 UTC!")
        self.assertEqual(mod.kinds("ok")[-1], {"t": "ok", "c": "pin"})
        self.assertEqual(guest.kinds("pin")[-1], {"t": "pin", "text": "Tournament starts at 18:00 UTC!", "by": MOD.name})
        self.assertEqual(w.chat.welcome(guest)["pin"], {"text": "Tournament starts at 18:00 UTC!", "by": MOD.name})

        # Persists across Chat restart
        chat2 = chatmod.Chat(w.store, w.roles, w.chat.limits, w.clock, True)
        self.assertEqual(chat2.welcome(guest)["pin"], {"text": "Tournament starts at 18:00 UTC!", "by": MOD.name})

        # Mod unpins
        w.say(mod, "/unpin")
        self.assertEqual(mod.kinds("ok")[-1], {"t": "ok", "c": "unpin"})
        self.assertEqual(guest.kinds("pin")[-1], {"t": "pin", "text": None})
        self.assertNotIn("pin", w.chat.welcome(guest))
        self.assertIsNone(w.store.pinned_get())

        # Modlog recorded pin & unpin
        acts = [a.action for a in w.store.actions(0, 10)]
        self.assertIn("pin", acts)
        self.assertIn("unpin", acts)

    def test_pin_mariadb_parity_and_async_command(self):
        now = [1_700_000_000.0]
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(host="127.0.0.1", user="u", password="p", database="ants_hub", tls="off")
        st = mariadb_store.MariaDbStore(cfg, clock=lambda: now[0], connect_fn=srv.connect)
        self.addCleanup(st.close)

        ref_m = st.ref(MOD.account_id)
        self.assertIsNone(st.pinned_get())
        row = st.pinned_set("Patch 1.2 is live!", "mod_m", ref_m, note=(ref_m, "pin", "", ""))
        self.assertEqual((row["text"], row["by"]), ("Patch 1.2 is live!", "mod_m"))
        self.assertEqual(st.pinned_get()["text"], "Patch 1.2 is live!")
        self.assertTrue(st.pinned_clear(note=(ref_m, "unpin", "", "")))
        self.assertFalse(st.pinned_clear())
        self.assertIsNone(st.pinned_get())

        # Async /pin & /unpin via on_text_async
        w = make_world()
        self.addCleanup(w.close)
        mod, guest = w.join(MOD), w.join(None)
        async def _run_db(fn, *args):
            return fn(*args)
        asyncio.run(w.chat.on_text_async(mod, json.dumps({"t": "say", "text": "/pin Async pin works!"}), _run_db))
        self.assertEqual(guest.kinds("pin")[-1]["text"], "Async pin works!")
        asyncio.run(w.chat.on_text_async(mod, json.dumps({"t": "say", "text": "/unpin"}), _run_db))
        self.assertIsNone(guest.kinds("pin")[-1]["text"])


if __name__ == "__main__":
    unittest.main()
