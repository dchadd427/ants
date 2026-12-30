#!/usr/bin/env python3
"""Offline and opt-in live tests for tools/import_sqlite_to_mariadb.py."""
import io
import json
import os
import re
import sqlite3
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SCRIPTS_DIR = os.path.dirname(os.path.abspath(__file__))
if REPO not in sys.path:
    sys.path.insert(0, REPO)
if SCRIPTS_DIR not in sys.path:
    sys.path.insert(0, SCRIPTS_DIR)

import fake_mariadb  # noqa: E402
from hub import analytics_store  # noqa: E402
from hub.store import mariadb_conn, mariadb_ddl, sqlite as sqlite_store  # noqa: E402
from tools import import_sqlite_to_mariadb as importer  # noqa: E402

LIVE_MARIADB_URL = os.environ.get("ANTS_MARIADB_TEST_URL", "").strip()


def _load_server_migrations():
    """Parse all 14 server SQLite migrations directly from src/ants_server/db_schema.cpp."""
    path = os.path.join(REPO, "src", "ants_server", "db_schema.cpp")
    with open(path, encoding="utf-8") as fh:
        src = fh.read()
    defs = {}
    for m in re.finditer(
        r'const\s+char\*\s+const\s+(k\w+Sql)\s*=\s*((?:\s*"(?:[^"\\]|\\.)*")+)\s*;',
        src,
        re.DOTALL,
    ):
        parts = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2))
        defs[m.group(1)] = "".join(bytes(p, "utf-8").decode("unicode_escape") for p in parts)
    m_fn = re.search(r"db_migrations\s*\(\s*\).*?list\s*=\s*\{(.*?)\};", src, re.DOTALL)
    assert m_fn
    return [
        (int(e.group(1)), e.group(2), defs[e.group(3)])
        for e in re.finditer(r"\{\s*(\d+)\s*,\s*\"([^\"]+)\"\s*,\s*(k\w+Sql)", m_fn.group(1))
    ]


def _make_server_sqlite(path):
    """Build a populated schema-v14 server SQLite snapshot covering FKs, CHECKs, NULLs, and all-PK tables."""
    conn = sqlite3.connect(path)
    try:
        conn.execute("PRAGMA foreign_keys = ON")
        conn.execute("CREATE TABLE schema_version (version INTEGER PRIMARY KEY, name TEXT NOT NULL, applied_at TEXT NOT NULL)")
        for ver, name, sql in _load_server_migrations():
            conn.executescript(sql)
            conn.execute("INSERT INTO schema_version (version, name, applied_at) VALUES (?, ?, '2026-12-01T00:00:00Z')", (ver, name))

        # Populate parent + child FK tables, NULL vs empty strings, all-PK replay_likes, and AUTO_INCREMENT gaps.
        conn.execute(
            "INSERT INTO history_matches (id, ended, map, game, turns, finished, quitter, mode, format, result, "
            "computers_only, best_score, best_kills, best_hatched, search, rows_json, details, counted_at, plays, likes) "
            "VALUES ('m-001', 1700000100, 'Arena.lvl', 'classic', 1200, 1, NULL, 'highest-score', '1v1', 'decided', "
            "0, 500, 12, 40, 'arena alice bob', '[{\"seat\":0}]', NULL, 1700000105, 7, 2),"
            "('m-002', 1700000200, 'Canyon.lvl', 'classic', 900, 1, 1, '187', '2v2', 'cut', "
            "0, 300, 8, 25, 'canyon', '[]', '{\"kills\":8}', 1700000205, 3, 0)"
        )
        conn.execute(
            "INSERT INTO history_seats (match_id, seat, name, bot, score, killed, lost, hatched, "
            "bombs_planted, bombs_defused, fires_lit, left_early, winner) VALUES "
            "('m-001', 0, 'Alice', '', 500, 12, 3, 40, 2, 1, 0, 0, 1),"
            "('m-001', 1, 'Pip (bot, Hard)', 'hard', 210, 3, 12, 18, 0, 0, 1, 0, 0)"
        )
        conn.execute("INSERT INTO history_markers (id, deleted_at) VALUES ('m-gone', 1700000050)")
        conn.execute(
            "INSERT INTO history_deaths (id, map, hash, ended, w, h, n, deaths) VALUES "
            "('m-001', 'Arena.lvl', '0123456789abcdef', 1700000100, 32, 32, 15, '[[1,2,3]]')"
        )
        conn.execute("INSERT INTO history_action (id, action) VALUES ('m-001', '[1,2,3]')")
        conn.execute("INSERT INTO map_plays (map, hash, plays, last_played) VALUES ('Arena.lvl', '0123456789abcdef', 10, 1700000100)")
        conn.execute("INSERT INTO replay_likes (id, ref) VALUES ('m-001', '0123456789abcdef'), ('m-001', 'fedcba9876543210')")
        conn.execute("INSERT INTO site_stats (kind, total) VALUES ('online', 42), ('local', 15)")
        conn.execute("INSERT INTO site_stats_hours (kind, hour, games) VALUES ('online', 472222, 5), ('local', 472222, 2)")
        conn.execute(
            "INSERT INTO map_submissions (id, token_hash, state, kind, name, name_key, final_name, final_key, "
            "renamed, maker, note, owner_message, width, height, minutes, players, description, size, hash, "
            "findings, file, file_kept, created_at, decided_at, decided_by) VALUES "
            "('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', '1111111111111111111111111111111111111111111111111111111111111111', "
            "'waiting', 'classic', 'Draft 1', 'draft 1', NULL, NULL, 0, 'Alice', 'note', '', 32, 32, 10, 2, 'd', 2048, "
            "'0123456789abcdef', '[]', 'sub1.lvl', 1, 1700000000, NULL, ''),"
            "('bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb', '2222222222222222222222222222222222222222222222222222222222222222', "
            "'waiting', 'extended', 'Draft 2', 'draft 2', NULL, NULL, 0, 'Bob', '', '', 40, 40, 15, 4, 'd2', 4096, "
            "'fedcba9876543210', '[]', 'sub2.lvl', 1, 1700000001, NULL, ''),"
            "('cccccccccccccccccccccccccccccccc', '3333333333333333333333333333333333333333333333333333333333333333', "
            "'approved', 'classic', 'Victory', 'victory', 'Victory', 'victory', 0, 'Carol', '', 'nice', 32, 32, 10, 2, 'd3', 3000, "
            "'abcdef0123456789', '[]', 'sub3.lvl', 1, 1700000002, 1700000099, 'admin')"
        )
        conn.execute("INSERT INTO submission_limits (addr_key, day, submitted) VALUES ('k1', 19690, 2)")
        conn.execute(
            "INSERT INTO review_log (id, at, actor_id, actor_name, action, submission, detail) VALUES "
            "(5, 1700000099, 'admin1', 'Admin', 'approve', 'cccccccccccccccccccccccccccccccc', 'ok')"
        )
        conn.execute(
            "INSERT INTO admin_audit (id, at, actor, actor_ref, action, target, detail) VALUES "
            "(9, 1700000099, 'Admin', '0123456789abcdef', 'map_approved', 'Victory', '')"
        )
        conn.execute(
            "INSERT INTO bot_schedules (id, name, enabled, is_default, kind, minutes, times, what, last_run, next_run, created_at) VALUES "
            "(12, 'Hourly', 1, 1, 'every', 60, '[]', '{\"mode\":\"highest-score\"}', 1700000000, 1700003600, 1699990000)"
        )
        # Advance sqlite_sequence beyond max id to test high-water mark preservation after deletions.
        conn.execute("DELETE FROM bot_schedules WHERE id = 999")
        conn.execute("UPDATE sqlite_sequence SET seq = 20 WHERE name = 'bot_schedules'")
        conn.execute("INSERT INTO bot_rotation (rules, maps, updated_at) VALUES ('highest-score', '[{\"file\":\"Arena.lvl\"}]', 1700000000)")
        conn.commit()
    finally:
        conn.close()


def _make_hub_sqlite(path, *, materialize_lazy=True):
    """Build a schema-v4 hub SQLite snapshot (full with BLOBs/rowid gaps, or minimal missing lazy tables)."""
    now = [1_700_000_000.0]
    st = sqlite_store.Store(path, clock=lambda: now[0])
    try:
        l1 = st.add_line("1001", "Alice", "hello caf\u00e9 \u4e2d\u6587", 0)
        l2 = st.add_line("1002", "Bob", "", 1)
        st.delete_line(l2.id, "mod1")  # del_by = 'mod1', whereas l1.del_by IS NULL
        st.add_line("1001", "Alice", "line three", 0)
        st.mute("1002", 15, "mod1", "Bob")
        st.ban("1003", "mod1", "Eve")
        st.add_session("a" * 64, "1001", "Alice", 3600, 5, 100, kind="web")
        st.add_session("b" * 64, "1001", "Alice", 3600, 5, 100, kind="desktop")
        st.set_profile("1001", "alice", "Alice Display", 100)
        # Raw PNG BLOB bytes (including NUL, 0xFF, non-UTF8 bytes).
        png_bytes = b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\xff\xfe\x01\x02"
        st.set_picture("1001", png_bytes, "1" * 32, int(now[0]) + 3600, 100, 1024 * 1024)
        st.add_image("1001", "2" * 32, sqlite_store.Image("2" * 32, "png", 64, 64, 32, 32, False), 1234)
        st.set_noimages("1003", True, "mod1")

        if materialize_lazy:
            ref_a, ref_b, ref_c, ref_d = st.ref("1001"), st.ref("1002"), st.ref("1003"), st.ref("1004")
            st.add_alert(ref_a, "mention", '{"by":"bob"}', from_ref=ref_b, line=l1.id)
            # Create explicit rowid gaps in `ignores` and `follows` (insert 3, delete middle -> rowids 1, 3).
            st.ignore_add(ref_a, ref_b, "Bob")
            st.ignore_add(ref_a, ref_c, "Eve")
            st.ignore_add(ref_a, ref_d, "Dan")
            st.ignore_remove(ref_a, ref_c)

            st.follow_add(ref_a, ref_b, "Bob")
            st.follow_add(ref_a, ref_c, "Eve")
            st.follow_add(ref_a, ref_d, "Dan")
            st.follow_remove(ref_a, ref_c)

            st.nick_put("1001", "Ace", "ace", "ace", int(now[0]), "PRO", int(now[0]) + 1000)
            st.nick_put("1001", "Ace2", "ace2", "ace2", int(now[0]) + 1, "PRO", int(now[0]) + 2000)
            st.login_claim("1002", "bob", int(now[0]) + 500)
            msg = st.dm_add(ref_b, ref_a, "Bob", "Alice", "secret dm")
            st.report_add(ref_a, ref_b, "Alice", "Bob", "spam", msg.id)
            st.ai_key_add("1001", "00000001", "helper", "read", "c" * 64, 3600, 5, 10)
            st.ai_log_add("00000001", ref_a, "map_info", 4, True, 12)
            st.reaction_toggle(l1.id, ref_a, "Alice", "\U0001f44d")
            st.pinned_set("Welcome to Ants!", "Alice", ref_a)
    finally:
        st.close()


def _make_analytics_sqlite(path):
    """Build a populated schema-v1 analytics SQLite snapshot with BLOB salt and events."""
    now = 1_700_000_000.0
    st = analytics_store.Store(path, clock=lambda: now)
    try:
        st.salt_of("2026-12-08")
        st.bump("2026-12-08", "accepted", 5)
        st.bump("2026-12-08", "signups", 2)
        st.add_event(
            now - 86400, "2026-12-07",
            {"kind": "view", "wb": 2, "lang": "en", "path": "/", "ref": "", "ms": 30, "name": "", "msg": "", "src": "", "ver": "0.1"},
            vis="1111111111111111", ret=0, vs=1, lb=0, country="US", browser="Chrome", system="macOS", device="desktop",
        )
        st.keep("2026-12-07")
        st.add_event(
            now, "2026-12-08",
            {"kind": "view", "wb": 2, "lang": "en", "path": "/", "ref": "", "ms": 45, "name": "", "msg": "", "src": "", "ver": "0.1"},
            vis="0123456789abcdef", ret=1, vs=1, lb=0, country="US", browser="Chrome", system="macOS", device="desktop",
        )
        st.add_event(
            now + 10, "2026-12-08",
            {"kind": "err", "wb": -1, "lang": "en", "path": "/game", "ref": "example.org", "ms": 0, "name": "TypeError", "msg": "oops", "src": "app.js", "ver": "0.1"},
        )
    finally:
        st.close()


class CheckoutGuardrailTests(unittest.TestCase):
    """Checkout-path refusal (direct, relative, and symlink) and strict read-only opening."""

    def setUp(self):
        self.ext_dir = tempfile.TemporaryDirectory(prefix="ants_ext_import_")
        self.addCleanup(self.ext_dir.cleanup)

    def test_refuses_direct_path_and_symlink_pointing_inside_checkout_with_exit_2(self):
        inside_direct = os.path.join(REPO, "hub.db")
        inside_nested = os.path.join(REPO, "hub", "..", "nested_snapshot.db")

        with self.assertRaises(importer.CheckoutPathRefused):
            importer.require_outside_checkout(inside_direct)
        with self.assertRaises(importer.CheckoutPathRefused):
            importer.require_outside_checkout(inside_nested)
        with self.assertRaises(importer.CheckoutPathRefused):
            importer.require_outside_checkout("")

        # Symlink outside the checkout pointing to a file inside the checkout must be refused too.
        link_path = os.path.join(self.ext_dir.name, "sneaky-link.db")
        os.symlink(os.path.join(REPO, "VERSION"), link_path)
        with self.assertRaises(importer.CheckoutPathRefused):
            importer.require_outside_checkout(link_path)

        # CLI must return exit code 2 for both direct checkout paths and symlinks into checkout.
        for bad_arg in (inside_direct, link_path):
            out, err = io.StringIO(), io.StringIO()
            rc = importer.main(["--hub-db", bad_arg, "--dry-run"], stdout=out, stderr=err)
            self.assertEqual(rc, 2, bad_arg)
            self.assertIn("inside the git repository", err.getvalue())

    def test_opens_external_snapshot_strictly_read_only(self):
        db_path = os.path.join(self.ext_dir.name, "arbitrary-hub-snapshot.sqlite")
        _make_hub_sqlite(db_path, materialize_lazy=False)
        with open(db_path, "rb") as fh:
            before_bytes = fh.read()

        conn = importer.open_sqlite_readonly(db_path)
        try:
            with self.assertRaises(sqlite3.OperationalError):
                conn.execute("INSERT INTO meta (k, v) VALUES ('tamper', 1)")
        finally:
            conn.close()

        with open(db_path, "rb") as fh:
            self.assertEqual(fh.read(), before_bytes)


class ImporterValidationAndDryRunTests(unittest.TestCase):
    """Arbitrary filenames, missing lazy tables, --dry-run (no DB connect), and snapshot error checks."""

    def setUp(self):
        self.ext_dir = tempfile.TemporaryDirectory(prefix="ants_ext_dry_")
        self.addCleanup(self.ext_dir.cleanup)

    def test_dry_run_default_handles_arbitrary_names_and_missing_lazy_tables_without_connecting(self):
        srv_path = os.path.join(self.ext_dir.name, "game-server-ants.db")
        hub_path = os.path.join(self.ext_dir.name, "prod-hub-minimal.db")
        an_path = os.path.join(self.ext_dir.name, "site-analytics-copy.sqlite3")
        _make_server_sqlite(srv_path)
        _make_hub_sqlite(hub_path, materialize_lazy=False)
        _make_analytics_sqlite(an_path)

        def forbidden_connect(_cfg):
            raise AssertionError("dry-run must never open a MariaDB connection")

        # Default mode (no --apply, no --verify-only) runs --dry-run.
        out, err = io.StringIO(), io.StringIO()
        rc = importer.main(
            ["--server-db", srv_path, "--hub-db", hub_path, "--analytics-db", an_path, "--json"],
            env={},
            connect_fn=forbidden_connect,
            stdout=out,
            stderr=err,
        )
        self.assertEqual(rc, 0, err.getvalue())
        data = json.loads(out.getvalue())
        self.assertFalse(data["create_db"])
        by_schema = {item["schema"]: item for item in data["items"]}
        self.assertEqual(set(by_schema.keys()), {"server", "hub", "analytics"})
        # Verify missing lazy tables in hub.db are tolerated and reported cleanly.
        hub_snap = by_schema["hub"]["snapshot"]
        self.assertTrue(hub_snap["integrity_ok"])
        self.assertEqual(hub_snap["schema_version"], 4)
        self.assertEqual(hub_snap["errors"], [])
        self.assertEqual(
            set(hub_snap["missing_lazy_tables"]),
            {"ip_bans", "guest_bans", "alerts", "ignores", "nicknames", "nick_hold", "login_claim", "follows", "dms", "reports", "ai_keys", "ai_log", "discord_bridge_keys", "discord_bridge_channels", "discord_bridge_log", "active_matches", "user_settings", "reactions", "pins",
             "challenge_names", "challenge_players", "challenge_matches"},
        )

    def test_validation_rejects_corrupt_wrong_version_and_bounds_violations(self):
        # 1. Corrupt non-SQLite file
        corrupt = os.path.join(self.ext_dir.name, "corrupt.db")
        with open(corrupt, "wb") as fh:
            fh.write(b"not a sqlite file at all" * 20)
        with self.assertRaises(importer.SnapshotValidationError):
            importer.validate_sqlite_snapshot("hub", corrupt)

        # 2. Wrong schema version (hub v3 instead of v4)
        wrong_ver = os.path.join(self.ext_dir.name, "hub_v3.db")
        _make_hub_sqlite(wrong_ver, materialize_lazy=False)
        c = sqlite3.connect(wrong_ver)
        c.execute("PRAGMA user_version = 3")
        c.close()
        rep = importer.validate_sqlite_snapshot("hub", wrong_ver, raise_on_error=False)
        self.assertFalse(rep.ok)
        self.assertTrue(any("version" in e for e in rep.errors))

        # 3. Invalid UTF-8 bytes stored inside a TEXT column
        bad_utf8 = os.path.join(self.ext_dir.name, "hub_bad_utf8.db")
        _make_hub_sqlite(bad_utf8, materialize_lazy=False)
        c = sqlite3.connect(bad_utf8)
        c.execute("UPDATE lines SET text = CAST(X'FFFE80' AS TEXT) WHERE id = 1")
        c.commit()
        c.close()
        rep_utf8 = importer.validate_sqlite_snapshot("hub", bad_utf8, raise_on_error=False)
        self.assertFalse(rep_utf8.ok)
        self.assertTrue(any("UTF-8" in e for e in rep_utf8.errors))

        # 4. Non-ASCII value in an ASCII-collated key column (`meta.k`)
        bad_ascii = os.path.join(self.ext_dir.name, "hub_bad_ascii.db")
        _make_hub_sqlite(bad_ascii, materialize_lazy=False)
        c = sqlite3.connect(bad_ascii)
        c.execute("INSERT INTO meta (k, v) VALUES ('caf\u00e9', 1)")
        c.commit()
        c.close()
        rep_ascii = importer.validate_sqlite_snapshot("hub", bad_ascii, raise_on_error=False)
        self.assertFalse(rep_ascii.ok)
        self.assertTrue(any("non-ASCII" in e for e in rep_ascii.errors))

    def test_database_name_collision_and_password_redaction(self):
        srv_path = os.path.join(self.ext_dir.name, "s.db")
        hub_path = os.path.join(self.ext_dir.name, "h.db")
        _make_server_sqlite(srv_path)
        _make_hub_sqlite(hub_path, materialize_lazy=False)

        out, err = io.StringIO(), io.StringIO()
        rc = importer.main(
            ["--server-db", srv_path, "--hub-db", hub_path, "--db-server", "shared_db", "--db-hub", "shared_db"],
            stdout=out, stderr=err,
        )
        self.assertEqual(rc, 2)
        self.assertIn("same MariaDB database", err.getvalue())

        # Verify DB password/host never appear in output or error messages.
        secret = "ManagedS3cr3t!Pass77"
        fake_host = "secret-managed.internal"
        srv = fake_mariadb.FakeMariaDbServer(precreated=())
        self.addCleanup(srv.close)
        out2, err2 = io.StringIO(), io.StringIO()
        rc2 = importer.main(
            ["--hub-db", hub_path, "--apply"],
            env={
                "ANTS_DB_HOST": fake_host,
                "ANTS_DB_USER": "managed_u",
                "ANTS_DB_PASSWORD": secret,
                "ANTS_DB_TLS": "off",
            },
            connect_fn=srv.connect,
            stdout=out2,
            stderr=err2,
        )
        self.assertEqual(rc2, 1)
        combined = out2.getvalue() + err2.getvalue()
        self.assertNotIn(secret, combined)
        self.assertNotIn(fake_host, combined)

        # Verify least-privilege per-schema DB users/passwords resolve independently.
        per_schema_env = {
            "ANTS_DB_HOST": "managed.internal",
            "ANTS_DB_USER_SERVER": "ants_server_user",
            "ANTS_DB_PASSWORD_SERVER": "srv_secret_1",
            "ANTS_DB_USER_HUB": "ants_hub_user",
            "ANTS_DB_PASSWORD_HUB": "hub_secret_2",
            "ANTS_DB_USER_ANALYTICS": "ants_analytics_user",
            "ANTS_DB_PASS_ANALYTICS": "an_secret_3",
        }
        cfgs = importer.build_mariadb_configs(("server", "hub", "analytics"), env=per_schema_env)
        self.assertEqual((cfgs["server"].user, cfgs["server"].password), ("ants_server_user", "srv_secret_1"))
        self.assertEqual((cfgs["hub"].user, cfgs["hub"].password), ("ants_hub_user", "hub_secret_2"))
        self.assertEqual((cfgs["analytics"].user, cfgs["analytics"].password), ("ants_analytics_user", "an_secret_3"))

        # Verify percent-encoded DB name in URL is unquoted identically to parse_mariadb_url.
        resolved = importer.resolve_database_names(("hub",), url="mariadb://u:p@managed.internal:3306/my%2Dhub")
        self.assertEqual(resolved["hub"], "my-hub")

        # Verify main() redacts host, user, and password even if a raw DB error echoes them.
        srv2 = fake_mariadb.FakeMariaDbServer(precreated=())
        self.addCleanup(srv2.close)
        srv2.connect_errors.append(
            fake_mariadb.OperationalError(2003, "denied managed_u@secret-managed.internal pw=" + secret)
        )
        out3, err3 = io.StringIO(), io.StringIO()
        rc3 = importer.main(
            ["--hub-db", hub_path, "--apply"],
            env={
                "ANTS_DB_HOST": fake_host,
                "ANTS_DB_USER_HUB": "managed_u",
                "ANTS_DB_PASSWORD_HUB": secret,
                "ANTS_DB_TLS": "off",
            },
            connect_fn=srv2.connect,
            stdout=out3,
            stderr=err3,
        )
        self.assertEqual(rc3, 1)
        combined3 = out3.getvalue() + err3.getvalue()
        self.assertNotIn(secret, combined3)
        self.assertNotIn(fake_host, combined3)
        self.assertNotIn("managed_u", combined3)


class ImporterApplyVerifyAndMismatchTests(unittest.TestCase):
    """End-to-end --apply, idempotency, --no-create-db on a managed MariaDB host, FK order, rowid->seq, and --verify checks."""

    def setUp(self):
        self.ext_dir = tempfile.TemporaryDirectory(prefix="ants_ext_apply_")
        self.addCleanup(self.ext_dir.cleanup)
        self.srv_db = os.path.join(self.ext_dir.name, "game-server-ants.db")
        self.hub_db = os.path.join(self.ext_dir.name, "hub.db")
        self.an_db = os.path.join(self.ext_dir.name, "analytics.db")
        _make_server_sqlite(self.srv_db)
        _make_hub_sqlite(self.hub_db, materialize_lazy=True)
        _make_analytics_sqlite(self.an_db)

    def _managed_env(self):
        return {
            "ANTS_DB_HOST": "127.0.0.1",
            "ANTS_DB_USER": "managed_app",
            "ANTS_DB_PASSWORD": "NotShownPassword99",
            "ANTS_DB_TLS": "off",
            "ANTS_DB_SERVER": "managed_srv",
            "ANTS_DB_HUB": "managed_hub",
            "ANTS_DB_ANALYTICS": "managed_an",
        }

    def test_managed_apply_idempotent_rerun_fk_order_rowid_seq_and_no_create_db(self):
        fake = fake_mariadb.FakeMariaDbServer(precreated=("managed_srv", "managed_hub", "managed_an"))
        self.addCleanup(fake.close)

        argv = [
            "--server-db", self.srv_db, "--hub-db", self.hub_db, "--analytics-db", self.an_db,
            "--apply", "--batch-size", "2", "--json",
        ]
        # First --apply (default --no-create-db, automatic --verify).
        out1, err1 = io.StringIO(), io.StringIO()
        rc1 = importer.main(argv, env=self._managed_env(), connect_fn=fake.connect, stdout=out1, stderr=err1)
        self.assertEqual(rc1, 0, err1.getvalue())
        self.assertNotIn("NotShownPassword99", out1.getvalue() + err1.getvalue())

        # A managed MariaDB host should receive no CREATE DATABASE statements by default.
        self.assertEqual(fake.sql_matching(r"CREATE\s+(?:DATABASE|SCHEMA)"), [])

        res1 = json.loads(out1.getvalue())
        self.assertEqual([r["schema"] for r in res1], ["server", "hub", "analytics"])
        for entry in res1:
            self.assertFalse(entry["created_database"])
            self.assertEqual(entry["verification"]["mismatches"], [])

        # Verify SQLite rowid gaps were preserved identically into `ignores.seq` and `follows.seq`.
        hub_sq = sqlite3.connect(self.hub_db)
        hub_my = fake.raw_sqlite("managed_hub")
        try:
            for tbl in ("ignores", "follows"):
                expected_rows = hub_sq.execute("SELECT ref, other, name, at, rowid FROM %s ORDER BY ref, other" % tbl).fetchall()
                actual_rows = hub_my.execute("SELECT ref, other, name, at, seq FROM %s ORDER BY ref, other" % tbl).fetchall()
                self.assertEqual(actual_rows, expected_rows)
                # Confirm gap (rowid 2 was deleted, so seqs are [1, 3]).
                self.assertEqual(sorted(r[4] for r in actual_rows), [1, 3])
        finally:
            hub_sq.close()
            hub_my.close()

        # Verify AUTO_INCREMENT advanced beyond sqlite_sequence high-water mark (bot_schedules seq=20 -> next >= 21).
        srv_cfg = mariadb_conn.config_from_env(self._managed_env(), "server", required=True)
        pool = mariadb_conn.ConnectionPool(srv_cfg, connect_fn=fake.connect)
        try:
            with pool.connection() as conn:
                cur = conn.cursor()
                cur.execute(
                    "SELECT AUTO_INCREMENT FROM information_schema.TABLES "
                    "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = %s",
                    ("bot_schedules",),
                )
                self.assertGreaterEqual(cur.fetchone()[0], 21)
                cur.close()
        finally:
            pool.close()

        # Idempotent re-run: running --apply a second time succeeds with identical rows & zero duplicate errors.
        out2, err2 = io.StringIO(), io.StringIO()
        rc2 = importer.main(argv, env=self._managed_env(), connect_fn=fake.connect, stdout=out2, stderr=err2)
        self.assertEqual(rc2, 0, err2.getvalue())
        self.assertEqual(fake.sql_matching(r"CREATE\s+(?:DATABASE|SCHEMA)"), [])
        res2 = json.loads(out2.getvalue())
        self.assertEqual(
            [[t["mariadb_digest"] for t in r["verification"]["tables"]] for r in res1],
            [[t["mariadb_digest"] for t in r["verification"]["tables"]] for r in res2],
        )

    def test_create_db_flag_opt_in_and_no_verify_flag_rules(self):
        # Without pre-created DBs, --create-db succeeds and emits CREATE DATABASE IF NOT EXISTS.
        fake = fake_mariadb.FakeMariaDbServer(precreated=())
        self.addCleanup(fake.close)

        out, err = io.StringIO(), io.StringIO()
        rc = importer.main(
            ["--analytics-db", self.an_db, "--apply", "--create-db", "--no-verify", "--json"],
            env=self._managed_env(),
            connect_fn=fake.connect,
            stdout=out,
            stderr=err,
        )
        self.assertEqual(rc, 0, err.getvalue())
        created_sql = fake.sql_matching(r"CREATE\s+DATABASE\s+IF\s+NOT\s+EXISTS")
        self.assertGreaterEqual(len(created_sql), 1)
        self.assertIn("utf8mb4_nopad_bin", created_sql[0][1])
        data = json.loads(out.getvalue())
        self.assertTrue(data[0]["created_database"])
        self.assertIsNone(data[0]["verification"])

        # --no-verify without --apply is refused with exit code 2.
        out_bad, err_bad = io.StringIO(), io.StringIO()
        rc_bad = importer.main(["--analytics-db", self.an_db, "--verify-only", "--no-verify"], stdout=out_bad, stderr=err_bad)
        self.assertEqual(rc_bad, 2)

    def test_verify_detects_row_count_null_vs_empty_blob_and_autoincrement_mismatches(self):
        fake = fake_mariadb.FakeMariaDbServer(precreated=("managed_hub", "managed_an"))
        self.addCleanup(fake.close)

        # Apply both hub and analytics first; baseline --verify-only passes.
        base_argv = ["--hub-db", self.hub_db, "--analytics-db", self.an_db]
        self.assertEqual(
            importer.main(base_argv + ["--apply"], env=self._managed_env(), connect_fn=fake.connect, stdout=io.StringIO(), stderr=io.StringIO()),
            0,
        )
        self.assertEqual(
            importer.main(base_argv + ["--verify-only"], env=self._managed_env(), connect_fn=fake.connect, stdout=io.StringIO(), stderr=io.StringIO()),
            0,
        )

        # 1. Deliberate NULL vs empty-string mismatch (`lines.del_by`: NULL -> '').
        hub_cfg = mariadb_conn.config_from_env(self._managed_env(), "hub", required=True)
        raw_hub = fake.raw_sqlite("managed_hub")
        try:
            raw_hub.execute("UPDATE `lines` SET `del_by` = '' WHERE `id` = 1")
            v_null = importer.verify_schema("hub", self.hub_db, hub_cfg, connect_fn=fake.connect)
            self.assertFalse(v_null.ok)
            lines_res = next(t for t in v_null.tables if t.name == "lines")
            self.assertFalse(lines_res.ok)
            self.assertIn("del_by", lines_res.first_diff)
            self.assertIn("NULL", lines_res.first_diff)
            self.assertIn("str[0]", lines_res.first_diff)
            # Restore NULL.
            raw_hub.execute("UPDATE `lines` SET `del_by` = NULL WHERE `id` = 1")

            # 2. Deliberate BLOB 1-byte tamper in `pictures.png`.
            orig_png = raw_hub.execute("SELECT `png` FROM `pictures` LIMIT 1").fetchone()[0]
            tampered_png = bytes([orig_png[0] ^ 0x01]) + orig_png[1:]
            raw_hub.execute("UPDATE `pictures` SET `png` = ?", (tampered_png,))
            v_blob = importer.verify_schema("hub", self.hub_db, hub_cfg, connect_fn=fake.connect)
            self.assertFalse(v_blob.ok)
            pic_res = next(t for t in v_blob.tables if t.name == "pictures")
            self.assertNotEqual(pic_res.sqlite_digest, pic_res.mariadb_digest)
            self.assertIn("png", pic_res.first_diff)
            raw_hub.execute("UPDATE `pictures` SET `png` = ?", (orig_png,))

            # 3. Deliberate missing row mismatch.
            raw_hub.execute("DELETE FROM `bans`")
            out_v, err_v = io.StringIO(), io.StringIO()
            rc_v = importer.main(
                ["--hub-db", self.hub_db, "--verify-only"],
                env=self._managed_env(),
                connect_fn=fake.connect,
                stdout=out_v,
                stderr=err_v,
            )
            self.assertEqual(rc_v, 1)
            self.assertIn("hub.bans", out_v.getvalue())
        finally:
            raw_hub.close()

        # 4. Deliberate AUTO_INCREMENT regression (both below MAX(id)+1 and below sqlite_sequence+1).
        an_cfg = mariadb_conn.config_from_env(self._managed_env(), "analytics", required=True)
        srv_cfg = mariadb_conn.config_from_env(self._managed_env(), "server", required=True)
        fake.ensure_database("managed_srv")
        self.assertTrue(importer.import_schema("server", self.srv_db, srv_cfg, connect_fn=fake.connect).ok)
        orig_current_ai = fake_mariadb.FakeDatabase.current_autoinc

        def low_autoinc(db_self, table_name, sq_conn):
            if table_name == "events":
                return 1  # Below MAX(id) + 1 (which is 3)
            if table_name == "bot_schedules":
                return 15  # Above MAX(id)+1 (13), but below sqlite_sequence+1 (21)
            return orig_current_ai(db_self, table_name, sq_conn)

        fake_mariadb.FakeDatabase.current_autoinc = low_autoinc
        try:
            v_ai = importer.verify_schema("analytics", self.an_db, an_cfg, connect_fn=fake.connect)
            self.assertFalse(v_ai.ok)
            ev_res = next(t for t in v_ai.tables if t.name == "events")
            self.assertFalse(ev_res.autoincrement_ok)
            self.assertTrue(any("AUTO_INCREMENT" in m for m in v_ai.mismatches))

            v_seq = importer.verify_schema("server", self.srv_db, srv_cfg, connect_fn=fake.connect)
            self.assertFalse(v_seq.ok)
            bs_res = next(t for t in v_seq.tables if t.name == "bot_schedules")
            self.assertEqual(bs_res.expected_min_autoincrement, 21)
            self.assertFalse(bs_res.autoincrement_ok)
        finally:
            fake_mariadb.FakeDatabase.current_autoinc = orig_current_ai

    def test_legacy_v4_hub_missing_additive_columns(self):
        legacy_path = os.path.join(self.ext_dir.name, "legacy-beta-hub-v4.db")
        conn = sqlite3.connect(legacy_path)
        try:
            # Build a real schema-v4 hub.db without the additive name, tag and session kind columns.
            conn.executescript("""
                CREATE TABLE meta (k TEXT PRIMARY KEY, v INTEGER NOT NULL);
                INSERT INTO meta (k, v) VALUES ('del_seq', 0);
                CREATE TABLE secrets (k TEXT PRIMARY KEY, v BLOB NOT NULL);
                INSERT INTO secrets (k, v) VALUES ('account', X'0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20');
                CREATE TABLE lines (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, account TEXT NOT NULL,
                    name TEXT NOT NULL, text TEXT NOT NULL, mod INTEGER NOT NULL DEFAULT 0,
                    deleted INTEGER NOT NULL DEFAULT 0, del_seq INTEGER NOT NULL DEFAULT 0, del_by TEXT);
                INSERT INTO lines (id, at, account, name, text) VALUES (1, 1700000000, '1001', 'Alice', 'legacy msg');
                CREATE TABLE mutes (account TEXT PRIMARY KEY, until INTEGER NOT NULL, at INTEGER NOT NULL, by TEXT NOT NULL, name TEXT NOT NULL);
                CREATE TABLE bans (account TEXT PRIMARY KEY, at INTEGER NOT NULL, by TEXT NOT NULL, name TEXT NOT NULL);
                CREATE TABLE sessions (id TEXT PRIMARY KEY, account TEXT NOT NULL, name TEXT NOT NULL, created INTEGER NOT NULL, expires INTEGER NOT NULL);
                CREATE TABLE guest_bans (address TEXT PRIMARY KEY, until INTEGER NOT NULL);
                INSERT INTO guest_bans VALUES ('legacy', 0);
                INSERT INTO sessions (id, account, name, created, expires) VALUES ('sess1', '1001', 'Alice', 1700000000, 1700099999);
                CREATE TABLE modlog (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, actor TEXT NOT NULL, action TEXT NOT NULL, target TEXT NOT NULL, detail TEXT NOT NULL DEFAULT '');
                CREATE TABLE profiles (account TEXT PRIMARY KEY, username TEXT NOT NULL, display TEXT NOT NULL DEFAULT '', pick TEXT NOT NULL, updated INTEGER NOT NULL);
                CREATE TABLE pictures (ref TEXT PRIMARY KEY, show INTEGER NOT NULL DEFAULT 1, name TEXT UNIQUE, png BLOB, until INTEGER NOT NULL DEFAULT 0, at INTEGER NOT NULL);
                CREATE TABLE images (name TEXT PRIMARY KEY, ref TEXT NOT NULL, line INTEGER, x TEXT NOT NULL, w INTEGER NOT NULL, h INTEGER NOT NULL, tw INTEGER NOT NULL, th INTEGER NOT NULL, anim INTEGER NOT NULL DEFAULT 0, bytes INTEGER NOT NULL, at INTEGER NOT NULL);
                CREATE TABLE noimages (ref TEXT PRIMARY KEY, at INTEGER NOT NULL, by TEXT NOT NULL);
                PRAGMA user_version = 4;
            """)
            conn.commit()
        finally:
            conn.close()

        # 1. --dry-run succeeds and reports the synthesized defaults.
        out_dry, err_dry = io.StringIO(), io.StringIO()
        rc_dry = importer.main(["--hub-db", legacy_path, "--dry-run", "--json"], stdout=out_dry, stderr=err_dry)
        self.assertEqual(rc_dry, 0, err_dry.getvalue())
        dry_data = json.loads(out_dry.getvalue())
        by_tbl = {t["name"]: t for t in dry_data["items"][0]["snapshot"]["tables"]}
        self.assertEqual(by_tbl["guest_bans"]["synthesized_columns"], ["name"])
        self.assertEqual(by_tbl["lines"]["synthesized_columns"], ["tag", "reply_to"])
        self.assertEqual(by_tbl["sessions"]["synthesized_columns"], ["kind"])

        # 2. --apply imports with exact SQLite defaults ('web' and ''), auto-verifies, and is idempotent.
        fake = fake_mariadb.FakeMariaDbServer(precreated=("managed_hub",))
        self.addCleanup(fake.close)
        for _ in range(2):
            out_ap, err_ap = io.StringIO(), io.StringIO()
            rc_ap = importer.main(
                ["--hub-db", legacy_path, "--apply"],
                env=self._managed_env(),
                connect_fn=fake.connect,
                stdout=out_ap,
                stderr=err_ap,
            )
            self.assertEqual(rc_ap, 0, err_ap.getvalue())

        raw = fake.raw_sqlite("managed_hub")
        try:
            self.assertEqual(raw.execute("SELECT `tag`, `reply_to` FROM `lines` WHERE `id` = 1").fetchone(), ("", 0))
            self.assertEqual(raw.execute("SELECT `kind` FROM `sessions` WHERE `id` = 'sess1'").fetchone()[0], "web")
            # Tampering synthesized column in MariaDB is caught by --verify-only.
            raw.execute("UPDATE `sessions` SET `kind` = 'desktop' WHERE `id` = 'sess1'")
            rc_tamper = importer.main(
                ["--hub-db", legacy_path, "--verify-only"],
                env=self._managed_env(),
                connect_fn=fake.connect,
                stdout=io.StringIO(),
                stderr=io.StringIO(),
            )
            self.assertEqual(rc_tamper, 1)
        finally:
            raw.close()

        # 3. A missing NON-optional column (`sessions.account`) must still fail validation cleanly.
        broken_path = os.path.join(self.ext_dir.name, "broken-hub-v4.db")
        conn2 = sqlite3.connect(broken_path)
        try:
            conn2.executescript("""
                CREATE TABLE meta (k TEXT PRIMARY KEY, v INTEGER NOT NULL);
                CREATE TABLE secrets (k TEXT PRIMARY KEY, v BLOB NOT NULL);
                CREATE TABLE lines (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, account TEXT NOT NULL, name TEXT NOT NULL, text TEXT NOT NULL, mod INTEGER NOT NULL DEFAULT 0, deleted INTEGER NOT NULL DEFAULT 0, del_seq INTEGER NOT NULL DEFAULT 0, del_by TEXT);
                CREATE TABLE mutes (account TEXT PRIMARY KEY, until INTEGER NOT NULL, at INTEGER NOT NULL, by TEXT NOT NULL, name TEXT NOT NULL);
                CREATE TABLE bans (account TEXT PRIMARY KEY, at INTEGER NOT NULL, by TEXT NOT NULL, name TEXT NOT NULL);
                CREATE TABLE sessions (id TEXT PRIMARY KEY, name TEXT NOT NULL, created INTEGER NOT NULL, expires INTEGER NOT NULL);
                CREATE TABLE modlog (id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER NOT NULL, actor TEXT NOT NULL, action TEXT NOT NULL, target TEXT NOT NULL, detail TEXT NOT NULL DEFAULT '');
                CREATE TABLE profiles (account TEXT PRIMARY KEY, username TEXT NOT NULL, display TEXT NOT NULL DEFAULT '', pick TEXT NOT NULL, updated INTEGER NOT NULL);
                CREATE TABLE pictures (ref TEXT PRIMARY KEY, show INTEGER NOT NULL DEFAULT 1, name TEXT UNIQUE, png BLOB, until INTEGER NOT NULL DEFAULT 0, at INTEGER NOT NULL);
                CREATE TABLE images (name TEXT PRIMARY KEY, ref TEXT NOT NULL, line INTEGER, x TEXT NOT NULL, w INTEGER NOT NULL, h INTEGER NOT NULL, tw INTEGER NOT NULL, th INTEGER NOT NULL, anim INTEGER NOT NULL DEFAULT 0, bytes INTEGER NOT NULL, at INTEGER NOT NULL);
                CREATE TABLE noimages (ref TEXT PRIMARY KEY, at INTEGER NOT NULL, by TEXT NOT NULL);
                PRAGMA user_version = 4;
            """)
            conn2.commit()
        finally:
            conn2.close()
        rep_bad = importer.validate_sqlite_snapshot("hub", broken_path, raise_on_error=False)
        self.assertFalse(rep_bad.ok)
        self.assertTrue(any("sessions" in e and "account" in e for e in rep_bad.errors))


@unittest.skipUnless(LIVE_MARIADB_URL, "no live MariaDB server configured (set ANTS_MARIADB_TEST_URL to run)")
class LiveMariaDbImporterTests(unittest.TestCase):
    """Opt-in integration test exercising tools/import_sqlite_to_mariadb.py against a live MariaDB server."""

    def test_live_apply_idempotent_rerun_and_verify(self):
        with tempfile.TemporaryDirectory(prefix="ants_live_import_") as tmp:
            an_path = os.path.join(tmp, "live-analytics.db")
            _make_analytics_sqlite(an_path)
            cfg = mariadb_conn.parse_mariadb_url(LIVE_MARIADB_URL)

            res1 = importer.import_schema("analytics", an_path, cfg, create_db=False, verify=True)
            self.assertTrue(res1.ok, res1.verification.mismatches if res1.verification else "")
            res2 = importer.import_schema("analytics", an_path, cfg, create_db=False, verify=True)
            self.assertTrue(res2.ok)
            ver = importer.verify_schema("analytics", an_path, cfg)
            self.assertTrue(ver.ok, ver.mismatches)


if __name__ == "__main__":
    unittest.main()
