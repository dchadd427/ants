#!/usr/bin/env python3
"""Offline tests for the MariaDB connection layer, DDL specs, and MariaDB hub/analytics backends."""
import asyncio
import contextlib
import io
import json
import os
import re
import sqlite3
import ssl
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SCRIPTS_DIR = os.path.dirname(os.path.abspath(__file__))
if REPO not in sys.path:
    sys.path.insert(0, REPO)
if SCRIPTS_DIR not in sys.path:
    sys.path.insert(0, SCRIPTS_DIR)

import fake_mariadb  # noqa: E402
import test_hub_store_contract as contract_mod  # noqa: E402
from hub import (  # noqa: E402
    admin as adminmod,
    analytics as analyticsmod,
    analytics_mariadb,
    analytics_store,
    config as configmod,
    geodata,
    log as logmod,
    server as servermod,
    session as sessionmod,
    store as storemod,
)
from hub.store import base, mariadb, mariadb_conn, mariadb_ddl, sqlite as sqlite_store  # noqa: E402


def _parse_server_migrations_cpp():
    """Extract all SQL migration strings from src/ants_server/db_schema.cpp in order."""
    path = os.path.join(REPO, "src", "ants_server", "db_schema.cpp")
    with open(path, encoding="utf-8") as fh:
        src = fh.read()
    # Collect `const char* const kFooSql = "..." "..." ;` definitions.
    defs = {}
    for m in re.finditer(
        r'const\s+char\*\s+const\s+(k\w+Sql)\s*=\s*((?:\s*"(?:[^"\\]|\\.)*")+)\s*;',
        src,
        re.DOTALL,
    ):
        name, body = m.group(1), m.group(2)
        parts = re.findall(r'"((?:[^"\\]|\\.)*)"', body)
        defs[name] = "".join(bytes(p, "utf-8").decode("unicode_escape") for p in parts)
    # Extract the ordered list from `db_migrations()`.
    m_fn = re.search(r"db_migrations\s*\(\s*\).*?list\s*=\s*\{(.*?)\};", src, re.DOTALL)
    assert m_fn, "db_migrations() not found in src/ants_server/db_schema.cpp"
    ordered = []
    for entry in re.finditer(r"\{\s*(\d+)\s*,\s*\"([^\"]+)\"\s*,\s*(k\w+Sql)", m_fn.group(1)):
        ordered.append((int(entry.group(1)), entry.group(2), defs[entry.group(3)]))
    return ordered


def _sqlite_schema_info(conn):
    """Return `{table: (columns_tuple, pk_tuple)}` for every user table in a SQLite connection."""
    tables = [
        r[0] for r in conn.execute(
            "SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' ORDER BY name"
        ).fetchall()
    ]
    out = {}
    for tbl in tables:
        info = conn.execute("PRAGMA table_info(`%s`)" % tbl).fetchall()
        cols = tuple(r[1] for r in info)
        pk_pairs = sorted(((r[5], r[1]) for r in info if r[5] > 0), key=lambda pair: pair[0])
        out[tbl] = (cols, tuple(col for _, col in pk_pairs))
    return out


def _index_key_bytes(ddl):
    """Compute `(index_name, max_bytes)` for every PRIMARY/UNIQUE/KEY index in a DDL statement."""
    m = re.match(r"^\s*CREATE\s+TABLE\s+[^(]+\((.*)\)\s*ENGINE", ddl, re.IGNORECASE | re.DOTALL)
    assert m, "unexpected DDL format"
    items = fake_mariadb._split_top_level(m.group(1))
    col_bytes = {}
    indexes = []
    for item in items:
        up = item.lstrip().upper()
        if up.startswith("PRIMARY KEY"):
            cols = [c.strip().strip("`").split()[0].strip("`") for c in re.search(r"\(([^)]+)\)", item).group(1).split(",")]
            indexes.append(("PRIMARY", cols))
        elif up.startswith(("UNIQUE KEY", "KEY ")):
            m_idx = re.match(r"(?:UNIQUE\s+)?KEY\s+`([^`]+)`\s*\(([^)]+)\)", item.strip(), re.IGNORECASE)
            assert m_idx, "unparsed index: %r" % item
            cols = [c.strip().split()[0].strip("`") for c in m_idx.group(2).split(",")]
            indexes.append((m_idx.group(1), cols))
        elif up.startswith(("CONSTRAINT", "FOREIGN KEY", "CHECK")):
            continue
        else:
            m_col = re.match(r"^\s*`([^`]+)`\s+(.*)$", item)
            assert m_col, "unparsed column: %r" % item
            cname, rest = m_col.group(1), m_col.group(2)
            up_rest = rest.upper()
            m_vc = re.search(r"VARCHAR\s*\(\s*(\d+)\s*\)", up_rest)
            if m_vc:
                chars = int(m_vc.group(1))
                bpc = 1 if "CHARACTER SET ASCII" in up_rest else 4
                col_bytes[cname] = chars * bpc + 2
            elif "BIGINT" in up_rest:
                col_bytes[cname] = 8
            elif "TINYINT" in up_rest:
                col_bytes[cname] = 1
            elif "INT" in up_rest:
                col_bytes[cname] = 4
            else:
                col_bytes[cname] = 4096  # TEXT/BLOB should never be indexed without prefix
    return [(idx_name, sum(col_bytes[c] for c in cols)) for idx_name, cols in indexes]


class MariaDbConfigAndUrlTests(unittest.TestCase):
    """Configuration parsing, URL redaction, validation, and TLS context tests."""

    SECRET = "Sup3r-S3cr3t!Pass_99"

    def test_config_from_env_optional_and_required(self):
        self.assertIsNone(mariadb_conn.config_from_env({}, schema="hub"))
        self.assertIsNone(mariadb_conn.config_from_env({"ANTS_DB_HOST": "   "}, schema="analytics"))
        with self.assertRaises(ValueError):
            mariadb_conn.config_from_env({}, schema="hub", required=True)
        with self.assertRaises(ValueError):
            mariadb_conn.config_from_env({"ANTS_DB_HOST": "db.example"}, schema="unknown")

    def test_config_from_env_parses_all_schemas_and_overrides(self):
        base_env = {
            "ANTS_DB_HOST": "db.internal",
            "ANTS_DB_PORT": "3307",
            "ANTS_DB_USER": "ants_app",
            "ANTS_DB_PASSWORD": self.SECRET,
            "ANTS_DB_TLS": "required",
            "ANTS_DB_POOL_SIZE": "12",
            "ANTS_DB_POOL_WAIT": "4.5",
            "ANTS_DB_CONNECT_TIMEOUT": "2.5",
            "ANTS_DB_READ_TIMEOUT": "6.5",
            "ANTS_DB_WRITE_TIMEOUT": "7.5",
        }
        for schema, default_db in (("hub", "ants_hub"), ("analytics", "ants_analytics"), ("server", "ants_server")):
            cfg = mariadb_conn.config_from_env(base_env, schema=schema)
            self.assertEqual(cfg.host, "db.internal")
            self.assertEqual(cfg.port, 3307)
            self.assertEqual(cfg.user, "ants_app")
            self.assertEqual(cfg.password, self.SECRET)
            self.assertEqual(cfg.database, default_db)
            self.assertEqual(cfg.tls, "required")
            self.assertEqual(cfg.pool_size, 12)
            self.assertEqual(cfg.pool_wait, 4.5)
            self.assertEqual(cfg.connect_timeout, 2.5)
            self.assertEqual(cfg.read_timeout, 6.5)
            self.assertEqual(cfg.write_timeout, 7.5)

        overrides = dict(base_env, ANTS_DB_HUB="managed_hub_1", ANTS_DB_ANALYTICS="managed_an_2", ANTS_DB_SERVER="managed_srv_3")
        self.assertEqual(mariadb_conn.config_from_env(overrides, "hub").database, "managed_hub_1")
        self.assertEqual(mariadb_conn.config_from_env(overrides, "analytics").database, "managed_an_2")
        self.assertEqual(mariadb_conn.config_from_env(overrides, "server").database, "managed_srv_3")

    def test_config_from_env_managed_per_schema_credentials_and_fallback(self):
        env = {
            "ANTS_DB_HOST": "managed.internal",
            "ANTS_DB_USER": "shared_user",
            "ANTS_DB_PASSWORD": "shared_pw",
            "ANTS_DB_USER_SERVER": "ants_server_user",
            "ANTS_DB_PASSWORD_SERVER": " srv_pw_with_spaces ",
            "ANTS_DB_USER_HUB": "ants_hub_user",
            "ANTS_DB_PASS_HUB": "hub_alias_pw",
            "ANTS_DB_USER_ANALYTICS": "",        # empty compose default falls back to shared user
            "ANTS_DB_PASSWORD_ANALYTICS": "",    # empty compose default falls back to shared password
        }
        srv = mariadb_conn.config_from_env(env, "server")
        hub = mariadb_conn.config_from_env(env, "hub")
        an = mariadb_conn.config_from_env(env, "analytics")

        self.assertEqual((srv.user, srv.password), ("ants_server_user", " srv_pw_with_spaces "))
        self.assertEqual((hub.user, hub.password), ("ants_hub_user", "hub_alias_pw"))
        self.assertEqual((an.user, an.password), ("shared_user", "shared_pw"))
        for cfg, secret in ((srv, "srv_pw_with_spaces"), (hub, "hub_alias_pw"), (an, "shared_pw")):
            self.assertNotIn(secret, repr(cfg))
            self.assertNotIn(secret, repr(cfg.summary()))

    def test_config_validation_rejects_bad_values_without_leaking_password(self):
        good = {
            "ANTS_DB_HOST": "db.internal",
            "ANTS_DB_USER": "ants",
            "ANTS_DB_PASSWORD": self.SECRET,
        }
        bad_cases = [
            {"ANTS_DB_HOST": "bad host!"},
            {"ANTS_DB_PORT": "0"},
            {"ANTS_DB_PORT": "70000"},
            {"ANTS_DB_PORT": "notaport"},
            {"ANTS_DB_USER": ""},
            {"ANTS_DB_USER": "bad\nuser"},
            {"ANTS_DB_HUB": "bad`db"},
            {"ANTS_DB_TLS": "insecure"},
            {"ANTS_DB_POOL_SIZE": "0"},
            {"ANTS_DB_POOL_SIZE": "999"},
            {"ANTS_DB_CONNECT_TIMEOUT": "0"},
            {"ANTS_DB_CONNECT_TIMEOUT": "nan"},
            {"ANTS_DB_READ_TIMEOUT": "-1"},
            {"ANTS_DB_READ_TIMEOUT": "inf"},
            {"ANTS_DB_WRITE_TIMEOUT": "abc"},
            {"ANTS_DB_WRITE_TIMEOUT": "-inf"},
            {"ANTS_DB_POOL_WAIT": "-0.5"},
            {"ANTS_DB_POOL_WAIT": "NaN"},
        ]
        for patch in bad_cases:
            env = dict(good, **patch)
            with self.assertRaises(ValueError) as ctx:
                mariadb_conn.config_from_env(env, "hub")
            self.assertNotIn(self.SECRET, str(ctx.exception), patch)

        # Direct MariaDbConfig.validate() also rejects bools and non-finite floats.
        valid_kw = dict(host="db.internal", port=3306, user="ants", password=self.SECRET, database="ants_hub")
        for bad_kw in (
            dict(port=True),
            dict(pool_size=True),
            dict(connect_timeout=True),
            dict(connect_timeout=float("nan")),
            dict(read_timeout=float("inf")),
            dict(write_timeout=float("-inf")),
            dict(pool_wait=float("nan")),
        ):
            with self.assertRaises(ValueError, msg=bad_kw):
                mariadb_conn.MariaDbConfig(**dict(valid_kw, **bad_kw)).validate()
        with self.assertRaises(ValueError):
            mariadb_conn.parse_mariadb_url("mariadb://u:%s@db.internal/ants_hub?connect_timeout=nan" % self.SECRET)

    def test_password_redaction_in_repr_summary_and_url_errors(self):
        cfg = mariadb_conn.MariaDbConfig(
            host="managed.host.example", port=3306, user="u_prod", password=self.SECRET, database="ants_hub"
        ).validate()
        self.assertNotIn(self.SECRET, repr(cfg))
        summary = cfg.summary()
        self.assertNotIn(self.SECRET, repr(summary))
        self.assertNotIn("managed.host.example", repr(summary))
        self.assertNotIn("u_prod", repr(summary))
        self.assertEqual(summary, {"port": 3306, "database": "ants_hub", "tls": "verify_identity", "has_ca": 0, "pool_size": 8})

        cfg2 = cfg.with_database("ants_analytics")
        self.assertEqual(cfg2.database, "ants_analytics")
        self.assertEqual(cfg2.password, self.SECRET)
        self.assertNotIn(self.SECRET, repr(cfg2))

        url_with_secret = "mariadb://u_prod:%s@managed.host.example:3307/ants_hub?tls=required&pool_size=4" % self.SECRET
        redacted = mariadb_conn.redact_url(url_with_secret)
        self.assertEqual(redacted, "mariadb://<host>:3307/ants_hub")
        self.assertNotIn(self.SECRET, redacted)
        self.assertNotIn("u_prod", redacted)
        self.assertNotIn("managed.host.example", redacted)
        self.assertEqual(mariadb_conn.redact_url("mariadb://user:pw@[::invalid:bad"), "mariadb://<invalid>")

        for bad_url in (
            "",
            "postgres://u:%s@host/db" % self.SECRET,
            "mariadb://u:%s@host/db/extra" % self.SECRET,
            "mariadb://u:%s@host:99999/db" % self.SECRET,
            "mariadb://u:%s@host/db?tls=bogus" % self.SECRET,
        ):
            with self.assertRaises(ValueError) as ctx:
                mariadb_conn.parse_mariadb_url(bad_url)
            self.assertNotIn(self.SECRET, str(ctx.exception), bad_url)

    def test_parse_mariadb_url_schemes_percent_encoding_and_query_params(self):
        for scheme in ("mariadb", "mysql", "mariadb+pymysql", "mysql+pymysql"):
            url = (
                "%s://user%%401:p%%3Aa%%2Fs%%3F@db.example:3308/my_hub"
                "?ssl_mode=required&connect_timeout=2&read_timeout=4&write_timeout=6&pool_size=5&pool_wait=1.5"
                % scheme
            )
            cfg = mariadb_conn.parse_mariadb_url(url)
            self.assertEqual(cfg.host, "db.example")
            self.assertEqual(cfg.port, 3308)
            self.assertEqual(cfg.user, "user@1")
            self.assertEqual(cfg.password, "p:a/s?")
            self.assertEqual(cfg.database, "my_hub")
            self.assertEqual(cfg.tls, "required")
            self.assertEqual((cfg.connect_timeout, cfg.read_timeout, cfg.write_timeout), (2.0, 4.0, 6.0))
            self.assertEqual((cfg.pool_size, cfg.pool_wait), (5, 1.5))

    def test_tls_modes_and_connect_kwargs(self):
        base_kw = dict(host="db.example", port=3306, user="u", password=self.SECRET, database="ants_hub")

        cfg_off = mariadb_conn.MariaDbConfig(tls="off", **base_kw)
        self.assertIsNone(cfg_off.ssl_context())
        kw_off = cfg_off.connect_kwargs()
        self.assertNotIn("ssl", kw_off)
        self.assertEqual(kw_off["charset"], "utf8mb4")
        self.assertFalse(kw_off["autocommit"])

        cfg_verify = mariadb_conn.MariaDbConfig(tls="verify_identity", **base_kw)
        ctx_verify = cfg_verify.ssl_context()
        self.assertIsInstance(ctx_verify, ssl.SSLContext)
        self.assertEqual(ctx_verify.minimum_version, ssl.TLSVersion.TLSv1_2)
        self.assertTrue(ctx_verify.check_hostname)
        self.assertEqual(ctx_verify.verify_mode, ssl.CERT_REQUIRED)
        self.assertIn("ssl", cfg_verify.connect_kwargs())

        cfg_req = mariadb_conn.MariaDbConfig(tls="required", **base_kw)
        ctx_req = cfg_req.ssl_context()
        self.assertEqual(ctx_req.minimum_version, ssl.TLSVersion.TLSv1_2)
        self.assertFalse(ctx_req.check_hostname)
        self.assertEqual(ctx_req.verify_mode, ssl.CERT_REQUIRED)

        # `required` with a pinned CA file verifies the cert chain without hostname check.
        real_create = ssl.create_default_context
        seen_ca = []

        def fake_create(cafile=None):
            seen_ca.append(cafile)
            return real_create()

        cfg_req_ca = mariadb_conn.MariaDbConfig(tls="required", ca_file="/etc/ssl/custom-ca.pem", **base_kw)
        self.assertEqual(cfg_req_ca.summary()["has_ca"], 1)
        with mock.patch("ssl.create_default_context", side_effect=fake_create):
            ctx_req_ca = cfg_req_ca.ssl_context()
        self.assertEqual(seen_ca, ["/etc/ssl/custom-ca.pem"])
        self.assertFalse(ctx_req_ca.check_hostname)
        self.assertEqual(ctx_req_ca.verify_mode, ssl.CERT_REQUIRED)


class MariaDbErrorsAndPoolTests(unittest.TestCase):
    """Error translation, ConnectionPool lifecycle, fault recovery, and AsyncStoreAdapter tests."""

    def setUp(self):
        self.server = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(self.server.close)
        self.cfg = mariadb_conn.MariaDbConfig(
            host="127.0.0.1", port=3306, user="u", password="secret_value_123",
            database="ants_hub", tls="off", pool_size=2, pool_wait=0.15,
        )

    def test_translate_db_error_and_map_db_errors_never_leak_secrets(self):
        secret = "pw_super_secret_xyz"
        for exc in (
            fake_mariadb.OperationalError(2006, "gone away for " + secret),
            fake_mariadb.InterfaceError(0, "socket closed " + secret),
            fake_mariadb.DatabaseError(1205, "lock wait " + secret),
            fake_mariadb.DatabaseError(1213, "deadlock " + secret),
            TimeoutError("timed out " + secret),
            OSError("connection refused " + secret),
        ):
            mapped = mariadb_conn.translate_db_error(exc)
            self.assertIsInstance(mapped, base.StoreUnavailable, exc)
            self.assertNotIn(secret, str(mapped))

        for exc in (
            fake_mariadb.ProgrammingError(1064, "syntax error " + secret),
            fake_mariadb.DataError(1406, "too long " + secret),
            fake_mariadb.IntegrityError(1062, "dup key " + secret),
        ):
            mapped = mariadb_conn.translate_db_error(exc)
            self.assertIsInstance(mapped, base.StoreError, exc)
            self.assertNotIsInstance(mapped, base.StoreUnavailable, exc)
            self.assertNotIn(secret, str(mapped))

        existing = base.StoreError("custom")
        self.assertIs(mariadb_conn.translate_db_error(existing), existing)
        self.assertTrue(mariadb_conn.is_integrity_error(fake_mariadb.IntegrityError(1062, "dup")))
        self.assertTrue(mariadb_conn.is_integrity_error(fake_mariadb.DatabaseError(1452, "fk")))
        self.assertFalse(mariadb_conn.is_integrity_error(fake_mariadb.OperationalError(2006, "gone")))
        self.assertEqual(mariadb_conn.mysql_errno(fake_mariadb.OperationalError(1205, "lock")), 1205)
        self.assertIsNone(mariadb_conn.mysql_errno(ValueError("no errno")))

        @mariadb_conn.map_db_errors
        def boom(err):
            raise err

        with self.assertRaises(base.StoreUnavailable):
            boom(fake_mariadb.OperationalError(2003, "refused"))
        with self.assertRaises(base.StoreError):
            boom(fake_mariadb.ProgrammingError(1064, "bad sql"))
        with self.assertRaises(ValueError):
            boom(ValueError("caller bug must pass through"))

    def test_lazy_pymysql_missing_raises_store_unavailable(self):
        with mock.patch.dict(sys.modules, {"pymysql": None}):
            with self.assertRaises(base.StoreUnavailable):
                mariadb_conn._load_pymysql()

    def test_pool_checkout_sql_mode_lifo_reuse_and_ping_eviction(self):
        pool = mariadb_conn.ConnectionPool(self.cfg, connect_fn=self.server.connect)
        self.addCleanup(pool.close)

        with pool.connection() as c1:
            self.assertIn("NO_AUTO_VALUE_ON_ZERO", mariadb_conn.STRICT_SQL_MODE)
            self.assertEqual(c1.sql_mode, mariadb_conn.STRICT_SQL_MODE)
            self.assertEqual(c1.ping_count, 0)
            self.assertEqual(pool.stats()["in_use"], 1)

        self.assertEqual(pool.stats(), {"pool_size": 2, "in_use": 0, "idle": 1, "closed": False})
        self.assertEqual(c1.rollback_count, 1)

        # Re-checking out reuses the idle connection and pings it.
        with pool.connection() as c2:
            self.assertIs(c2, c1)
            self.assertEqual(c2.ping_count, 1)

        # Marking the idle connection dead causes eviction on next checkout.
        c1.fail_ping = True
        with pool.connection() as c3:
            self.assertIsNot(c3, c1)
            self.assertTrue(c1._closed)
            self.assertEqual(len(self.server.connections), 2)
            self.assertEqual(pool.stats()["in_use"], 1)

    def test_pool_evicts_on_unavailable_error_and_rolls_back_on_app_error(self):
        pool = mariadb_conn.ConnectionPool(self.cfg, connect_fn=self.server.connect)
        self.addCleanup(pool.close)

        with pool.connection() as conn:
            mariadb_ddl.apply_ddl(conn, "hub")

        # Application error inside transaction rolls back changes and keeps healthy conn in pool.
        with self.assertRaises(RuntimeError):
            with pool.transaction() as conn:
                cur = conn.cursor()
                cur.execute("INSERT INTO `meta` (`k`, `v`) VALUES (%s, %s)", ("rolled_back", 42))
                cur.close()
                raise RuntimeError("abort tx")

        self.assertEqual(pool.stats()["idle"], 1)
        with pool.connection() as conn:
            cur = conn.cursor()
            cur.execute("SELECT `v` FROM `meta` WHERE `k` = %s", ("rolled_back",))
            self.assertIsNone(cur.fetchone())
            cur.close()

        # Unavailable DB error inside connection() evicts that connection instead of returning it idle.
        with self.assertRaises(fake_mariadb.OperationalError):
            with pool.connection() as bad_conn:
                raise fake_mariadb.OperationalError(2006, "gone away")
        self.assertTrue(bad_conn._closed)
        self.assertEqual(pool.stats()["idle"], 0)

        # Commit failure inside transaction() maps to StoreUnavailable and rolls back.
        self.server.commit_error = fake_mariadb.OperationalError(2013, "lost during commit")
        try:
            with self.assertRaises(base.StoreUnavailable):
                with pool.transaction() as conn:
                    cur = conn.cursor()
                    cur.execute("INSERT INTO `meta` (`k`, `v`) VALUES (%s, %s)", ("commit_fail", 7))
                    cur.close()
        finally:
            self.server.commit_error = None
        with pool.connection() as conn:
            cur = conn.cursor()
            cur.execute("SELECT `v` FROM `meta` WHERE `k` = %s", ("commit_fail",))
            self.assertIsNone(cur.fetchone())
            cur.close()

    def test_pool_exhaustion_waiter_wakeup_and_close(self):
        pool = mariadb_conn.ConnectionPool(self.cfg, connect_fn=self.server.connect)
        self.addCleanup(pool.close)

        # Hold both slots so a third checkout times out with StoreUnavailable.
        with pool.connection(), pool.connection():
            self.assertEqual(pool.stats()["in_use"], 2)
            with self.assertRaises(base.StoreUnavailable):
                with pool.connection():
                    pass

        # A blocked waiter succeeds when one slot is released before pool_wait expires.
        acquired = threading.Event()
        release = threading.Event()
        waiter_ok = []

        def holder():
            with pool.connection():
                acquired.set()
                release.wait(timeout=2.0)

        t1 = threading.Thread(target=holder)
        t1.start()
        acquired.wait(timeout=2.0)
        with pool.connection():
            def waiter():
                with pool.connection():
                    waiter_ok.append(True)

            t2 = threading.Thread(target=waiter)
            t2.start()
            time.sleep(0.03)
            release.set()
            t1.join(timeout=2.0)
            t2.join(timeout=2.0)
        self.assertEqual(waiter_ok, [True])

        # Closing pool closes idle sockets and refuses subsequent checkouts.
        idle_conns = list(self.server.connections)
        pool.close()
        self.assertTrue(pool.stats()["closed"])
        self.assertEqual(pool.stats()["idle"], 0)
        self.assertTrue(all(c._closed for c in idle_conns))
        with self.assertRaises(base.StoreUnavailable):
            with pool.connection():
                pass

    def test_async_store_adapter_offloads_off_event_loop_without_blocking(self):
        class DummyStore:
            tag = "sync-store"

            def __init__(self):
                self.closed = False

            def slow_echo(self, val, delay=0.05):
                time.sleep(delay)
                return (val, threading.get_ident())

            def close(self):
                self.closed = True

        with self.assertRaises(ValueError):
            mariadb_conn.AsyncStoreAdapter(DummyStore(), max_workers=0)

        store = DummyStore()
        adapter = mariadb_conn.AsyncStoreAdapter(store, max_workers=2)
        self.assertEqual(adapter.tag, "sync-store")

        async def exercise():
            loop_tid = threading.get_ident()
            ticks = 0

            async def ticker():
                nonlocal ticks
                for _ in range(4):
                    await asyncio.sleep(0.01)
                    ticks += 1

            (res1, worker_tid1), (res2, worker_tid2), _ = await asyncio.gather(
                adapter.slow_echo("alpha", 0.05),
                adapter.call("slow_echo", "beta", delay=0.05),
                ticker(),
            )
            return loop_tid, res1, worker_tid1, res2, worker_tid2, ticks

        loop_tid, res1, tid1, res2, tid2, ticks = asyncio.run(exercise())
        self.assertEqual((res1, res2), ("alpha", "beta"))
        self.assertNotEqual(tid1, loop_tid)
        self.assertNotEqual(tid2, loop_tid)
        self.assertEqual(ticks, 4)

        adapter.close(close_store=True)
        self.assertTrue(store.closed)
        with self.assertRaises(base.StoreUnavailable):
            asyncio.run(adapter.call("slow_echo", "after-close"))


class MariaDbDdlSchemaFidelityTests(unittest.TestCase):
    """1:1 DDL & TABLE_SPECS verification against live SQLite schemas and InnoDB invariants."""

    def test_hub_table_specs_match_live_sqlite_store_all_37_tables(self):
        self.assertEqual(len(mariadb_ddl.HUB_TABLE_SPECS), 37)
        self.assertEqual(mariadb_ddl.SCHEMA_VERSIONS["hub"], sqlite_store.SCHEMA)

        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "hub.db")
            st = sqlite_store.Store(path, clock=lambda: 1_700_000_000.0)
            try:
                # Materialize every lazy additive table through the real public Store API.
                st.ensure_accounts()
                st.ensure_challenges()
                ref_a = st.ref("1001")
                ref_b = st.ref("1002")
                line = st.add_line("1001", "alice", "hello", False)
                st.add_alert(ref_a, "mention", '{"by":"bob"}', from_ref=ref_b, line=None)
                st.ignore_add(ref_a, ref_b, "bob")
                st.nick_put("1001", "Alice", "alice", "alice", 1_700_000_000, "", 1_700_000_100)
                st.nick_put("1001", "Alicia", "alicia", "alicia", 1_700_000_001, "", 1_700_000_200)
                st.login_claim("1002", "bob", 1_700_000_500)
                st.follow_add(ref_a, ref_b, "bob")
                msg = st.dm_add(ref_b, ref_a, "bob", "alice", "hello")
                st.report_add(ref_a, ref_b, "alice", "bob", "spam", msg.id)
                st.ai_key_add("1001", "00000001", "bot", "read", "a" * 64, 3600, 5, 10)
                st.ai_log_add("00000001", ref_a, "map_info", 0, True, 1)
                st.discord_bridge_key_add("00000002", "claude", "read", "b" * 64, 3600, 10, 20)
                st.discord_bridge_channel_set("123456789012345678", "general", False, 50)
                st.discord_bridge_log_add("00000002", "list_channels", "", True, 1)
                st.active_match_set("1001", "room-1", 0, "ab" * 16, "wss://play.playants.org/ws", "TREASURE.LVL", 2100)
                st.save_user_settings("1001", '{"theme":"colony-obsidian"}')
                st.reaction_toggle(line.id, ref_a, "alice", "\U0001f44d")
                st.pinned_set("Welcome to Ants!", "alice", ref_a)
                st.set_guest_ban("bucket", 0, None, "Juniper (Guest)")
                st.set_ip_ban("address", "alice", None)
                live = _sqlite_schema_info(st.db)
            finally:
                st.close()

        expected = {spec.name: (spec.columns, spec.primary_key) for spec in mariadb_ddl.HUB_TABLE_SPECS}
        self.assertEqual(set(live.keys()), set(expected.keys()))
        for name, (cols, pk) in expected.items():
            self.assertEqual(live[name], (cols, pk), "hub table mismatch: %s" % name)

    def test_analytics_table_specs_match_live_sqlite_store_all_5_tables(self):
        self.assertEqual(len(mariadb_ddl.ANALYTICS_TABLE_SPECS), 5)
        self.assertEqual(mariadb_ddl.SCHEMA_VERSIONS["analytics"], analytics_store.SCHEMA)

        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "analytics.db")
            st = analytics_store.Store(path, clock=lambda: 1_700_000_000.0)
            try:
                live = _sqlite_schema_info(st.db)
            finally:
                st.close()

        expected = {spec.name: (spec.columns, spec.primary_key) for spec in mariadb_ddl.ANALYTICS_TABLE_SPECS}
        self.assertEqual(live, expected)

    def test_server_table_specs_match_live_sqlite_v14_migrations_all_17_tables(self):
        self.assertEqual(len(mariadb_ddl.SERVER_TABLE_SPECS), 17)
        migrations = _parse_server_migrations_cpp()
        self.assertEqual(len(migrations), mariadb_ddl.SCHEMA_VERSIONS["server"])

        conn = sqlite3.connect(":memory:")
        try:
            conn.execute("PRAGMA foreign_keys = ON")
            conn.execute("CREATE TABLE schema_version (version INTEGER PRIMARY KEY, name TEXT NOT NULL, applied_at TEXT NOT NULL)")
            for ver, name, sql in migrations:
                conn.executescript(sql)
                conn.execute("INSERT INTO schema_version (version, name, applied_at) VALUES (?, ?, '2026-01-01T00:00:00Z')", (ver, name))
            live = _sqlite_schema_info(conn)
        finally:
            conn.close()

        expected = {spec.name: (spec.columns, spec.primary_key) for spec in mariadb_ddl.SERVER_TABLE_SPECS}
        self.assertEqual(set(live.keys()), set(expected.keys()))
        # Retired v6 tables must not appear in SERVER_TABLE_SPECS.
        for retired in ("admin_users", "admin_revoked", "admin_locks", "admin_known_addr"):
            self.assertNotIn(retired, expected)
        for name, (cols, pk) in expected.items():
            self.assertEqual(live[name], (cols, pk), "server table mismatch: %s" % name)

    def test_ddl_invariants_collations_key_lengths_fk_order_and_special_tables(self):
        for schema, specs in mariadb_ddl.TABLE_SPECS.items():
            pos = {spec.name: idx for idx, spec in enumerate(specs)}
            for spec in specs:
                ddl = spec.ddl
                # Never emit CREATE DATABASE in shared DDL.
                self.assertNotIn("CREATE DATABASE", ddl.upper())
                self.assertIn("ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin", ddl, (schema, spec.name))
                # Every ASCII column uses non-padding binary ascii collation.
                for m in re.finditer(r"CHARACTER\s+SET\s+(\w+)\s+COLLATE\s+(\w+)", ddl, re.IGNORECASE):
                    self.assertEqual((m.group(1), m.group(2)), ("ascii", "ascii_nopad_bin"), (schema, spec.name))
                # Table and every target column are backtick-quoted.
                self.assertIn("CREATE TABLE IF NOT EXISTS `%s`" % spec.name, ddl)
                for col in spec.target_columns:
                    self.assertIn("`%s`" % col, ddl, (schema, spec.name, col))
                # Every InnoDB index key length stays strictly <= 3072 bytes.
                for idx_name, nbytes in _index_key_bytes(ddl):
                    self.assertLessEqual(nbytes, 3072, "%s.%s index %s exceeds 3072 bytes (%d)" % (schema, spec.name, idx_name, nbytes))
                # Foreign keys strictly reference earlier parent tables in TABLE_SPECS.
                for m_fk in re.finditer(r"REFERENCES\s+`([^`]+)`", ddl, re.IGNORECASE):
                    parent = m_fk.group(1)
                    self.assertIn(parent, pos, "%s.%s references unknown %s" % (schema, spec.name, parent))
                    self.assertLess(pos[parent], pos[spec.name], "%s: parent %s must precede child %s" % (schema, parent, spec.name))

        # `ignores` and `follows` carry `seq` for rowid ordering preservation.
        for tbl in ("ignores", "follows"):
            spec = mariadb_ddl.spec_by_name("hub", tbl)
            self.assertEqual(spec.rowid_column, "seq")
            self.assertEqual(spec.autoincrement, "seq")
            self.assertEqual(spec.target_columns, spec.columns + ("seq",))
            self.assertIn("`seq` BIGINT NOT NULL AUTO_INCREMENT", spec.ddl)
            self.assertIn("UNIQUE KEY `%s_seq` (`seq`)" % tbl, spec.ddl)

        # `map_submissions` enforces unique non-NULL `final_key` while permitting multiple NULLs.
        ms_spec = mariadb_ddl.spec_by_name("server", "map_submissions")
        self.assertIn("UNIQUE KEY `map_submissions_final` (`final_key`)", ms_spec.ddl)

        # Error paths for helpers.
        with self.assertRaises(KeyError):
            mariadb_ddl.spec_by_name("bogus", "meta")
        with self.assertRaises(KeyError):
            mariadb_ddl.spec_by_name("hub", "does_not_exist")

    def test_apply_ddl_idempotency_fk_cascade_and_map_submissions_null_uniqueness(self):
        srv = fake_mariadb.FakeMariaDbServer()
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(host="127.0.0.1", user="u", password="p", database="ants_server", tls="off")
        pool = mariadb_conn.ConnectionPool(cfg, connect_fn=srv.connect)
        self.addCleanup(pool.close)

        with pool.connection() as conn:
            mariadb_ddl.apply_ddl(conn, "server")
            mariadb_ddl.apply_ddl(conn, "server")  # idempotent
            with self.assertRaises(ValueError):
                mariadb_ddl.apply_ddl(conn, "invalid_schema")

            # Verify multiple NULL final_key rows succeed while duplicate non-NULL final_key fails.
            cur = conn.cursor()
            base_row = (
                "waiting", "classic", "Arena", "arena", None, None, 0, "maker", "", "",
                16, 16, 10, 2, "desc", 1024, "0123456789abcdef", "[]", "f1.lvl", 1, 100, None, "",
            )
            ins = (
                "INSERT INTO `map_submissions` (`id`,`token_hash`,`state`,`kind`,`name`,`name_key`,"
                "`final_name`,`final_key`,`renamed`,`maker`,`note`,`owner_message`,`width`,`height`,"
                "`minutes`,`players`,`description`,`size`,`hash`,`findings`,`file`,`file_kept`,"
                "`created_at`,`decided_at`,`decided_by`) VALUES (" + ",".join(["%s"] * 25) + ")"
            )
            cur.execute(ins, ("a" * 32, "1" * 64) + base_row)
            cur.execute(ins, ("b" * 32, "2" * 64) + base_row)

            approved = (
                "approved", "classic", "Arena", "arena", "Arena", "arena", 0, "maker", "", "",
                16, 16, 10, 2, "desc", 1024, "0123456789abcdef", "[]", "f3.lvl", 1, 100, 101, "admin",
            )
            cur.execute(ins, ("c" * 32, "3" * 64) + approved)
            with self.assertRaises(fake_mariadb.IntegrityError):
                cur.execute(ins, ("d" * 32, "4" * 64) + approved)
            conn.commit()

            # Verify parent-child FK enforcement and ON DELETE CASCADE.
            with self.assertRaises(fake_mariadb.IntegrityError):
                cur.execute(
                    "INSERT INTO `site_stats_hours` (`kind`, `hour`, `games`) VALUES (%s, %s, %s)",
                    ("online", 1000, 3),
                )
            cur.execute("INSERT INTO `site_stats` (`kind`, `total`) VALUES (%s, %s)", ("online", 3))
            cur.execute("INSERT INTO `site_stats_hours` (`kind`, `hour`, `games`) VALUES (%s, %s, %s)", ("online", 1000, 3))
            cur.execute("DELETE FROM `site_stats` WHERE `kind` = %s", ("online",))
            cur.execute("SELECT COUNT(*) FROM `site_stats_hours`")
            self.assertEqual(cur.fetchone()[0], 0)
            cur.close()
            conn.commit()


class MariaDbStoreContractTests(contract_mod.Contract):
    """Runs the entire Hub StoreBase Contract offline against MariaDbStore + FakeMariaDbServer."""

    def make_store(self, clock):
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(
            host="127.0.0.1", port=3306, user="u", password="p", database="ants_hub", tls="off", pool_size=4,
        )
        st = mariadb.MariaDbStore(cfg, clock=clock, connect_fn=srv.connect)
        st._fake_srv = srv
        return st

    @contextlib.contextmanager
    def refusing_writes(self, store):
        with store._fake_srv.refusing_writes():
            yield

    def test_mariadb_store_never_emits_create_database_and_validates_init(self):
        self.assertEqual(self.store._fake_srv.sql_matching(r"CREATE\s+(?:DATABASE|SCHEMA)"), [])
        self.assertTrue(self.store.checkpoint())
        self.assertFalse(self.store.unsettled)

        with self.assertRaises(TypeError):
            mariadb.MariaDbStore(12345)

        srv = fake_mariadb.FakeMariaDbServer(precreated=("url_hub",))
        self.addCleanup(srv.close)
        st = mariadb.MariaDbStore("mariadb://u:p@127.0.0.1:3306/url_hub?tls=off", clock=self.clock, connect_fn=srv.connect)
        self.addCleanup(st.close)
        self.assertEqual(st.config.database, "url_hub")
        self.assertEqual(srv.sql_matching(r"CREATE\s+(?:DATABASE|SCHEMA)"), [])

    def test_mariadb_store_preserves_seq_order_on_same_second_ignores_and_follows(self):
        ref_a = self.store.ref("1001")
        others = [self.store.ref(str(2000 + i)) for i in range(4)]
        for i, ref_o in enumerate(others):
            self.assertTrue(self.store.follow_add(ref_a, ref_o, "User%d" % i))
            self.assertTrue(self.store.ignore_add(ref_a, ref_o, "User%d" % i))
        self.assertEqual([r for r, _ in self.store.follows(ref_a)], others)
        # Updating an existing follow keeps its original position.
        self.assertTrue(self.store.follow_add(ref_a, others[1], "Renamed1"))
        self.assertEqual(self.store.follows(ref_a)[1], (others[1], "Renamed1"))

    def test_mariadb_store_maps_operational_errors_without_leaking_password(self):
        secret = "StoreSecret_8899"
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        cfg = mariadb_conn.MariaDbConfig(host="127.0.0.1", user="u", password=secret, database="ants_hub", tls="off")
        st = mariadb.MariaDbStore(cfg, clock=self.clock, connect_fn=srv.connect)
        self.addCleanup(st.close)
        with srv.refusing_writes(fake_mariadb.OperationalError(2006, "gone away " + secret)):
            with self.assertRaises(base.StoreUnavailable) as ctx:
                st.add_line("1001", "alice", "hi", 0)
        self.assertNotIn(secret, str(ctx.exception))

    def test_mariadb_store_same_second_cap_eviction_preserves_newly_written_row(self):
        # Sessions: same-second per-account keep=1 and global total=1 keep the brand-new key even when lexicographically smaller.
        self.store.add_session("ffff", "1001", "alice", 3600, keep=1, total=10)
        self.store.add_session("0000", "1001", "alice", 3600, keep=1, total=10)
        self.assertIsNotNone(self.store.session("0000"))
        self.assertIsNone(self.store.session("ffff"))

        self.store.add_session("eeee", "1002", "bob", 3600, keep=5, total=1)
        self.store.add_session("0001", "1003", "carol", 3600, keep=5, total=1)
        self.assertIsNotNone(self.store.session("0001"))
        self.assertIsNone(self.store.session("eeee"))

        # Profiles: same-second cap preserves the newly written account even when account ID is lexicographically smaller.
        self.store.set_profile("2000", "bob", "", total=1)
        self.store.set_profile("1000", "alice", "", total=1)
        self.assertIsNotNone(self.store.profile("1000"))
        self.assertIsNone(self.store.profile("2000"))

        # No-images & picture-off marks: find two accounts where ref(newer) < ref(older) and verify newer survives cap=1.
        refs = sorted((self.store.ref(str(3000 + i)), str(3000 + i)) for i in range(6))
        small_ref, small_acc = refs[0]
        big_ref, big_acc = refs[-1]
        self.assertLess(small_ref, big_ref)

        self.store.max_noimages = 1
        self.store.set_noimages(big_acc, True, "mod")
        self.store.set_noimages(small_acc, True, "mod")
        self.assertEqual(set(self.store.noimages_marks().keys()), {small_ref})

        self.store.max_picture_marks = 1
        self.store.set_picture_show(big_acc, base.SHOW_OFF)
        self.store.set_picture_show(small_acc, base.SHOW_OFF)
        self.assertEqual(self.store.picture_marks(), {small_ref: base.SHOW_OFF})


class MariaDbAnalyticsStoreTests(unittest.TestCase):
    """Full public API parity, Collector integration, and error mapping for MariaDbAnalyticsStore."""

    def setUp(self):
        self.now = [1_796_000_000.0]
        self.clock = lambda: self.now[0]
        self.srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_analytics",))
        self.addCleanup(self.srv.close)
        self.cfg = mariadb_conn.MariaDbConfig(
            host="127.0.0.1", port=3306, user="u", password="an_secret_pw", database="ants_analytics", tls="off",
        )
        self.store = analytics_mariadb.MariaDbAnalyticsStore(self.cfg, self.clock, connect_fn=self.srv.connect)
        self.addCleanup(self.store.close)

    def test_open_store_dispatch_and_no_create_database(self):
        self.assertEqual(self.srv.sql_matching(r"CREATE\s+(?:DATABASE|SCHEMA)"), [])
        # MariaDbConfig and mariadb:// URL open MariaDbAnalyticsStore.
        st_url = analytics_store.open_store(
            "mariadb://u:p@127.0.0.1:3306/ants_analytics?tls=off", self.clock, connect_fn=self.srv.connect,
        )
        self.addCleanup(st_url.close)
        self.assertIsInstance(st_url, analytics_mariadb.MariaDbAnalyticsStore)

        # File path continues to open SQLite analytics_store.Store by default.
        with tempfile.TemporaryDirectory() as tmp:
            sq = analytics_store.open_store(os.path.join(tmp, "analytics.db"), self.clock)
            self.addCleanup(sq.close)
            self.assertIsInstance(sq, analytics_store.Store)

        with self.assertRaises(TypeError):
            analytics_mariadb.MariaDbAnalyticsStore(999, self.clock)

    def test_salt_rollover_events_counters_sums_maintain_and_make_room(self):
        # Salt creation, stability within day, and deletion of prior day's salt on rollover.
        s1 = self.store.salt_of("2026-11-28")
        self.assertEqual((type(s1), len(s1)), (bytes, 32))
        self.assertEqual(self.store.salt_of("2026-11-28"), s1)
        self.assertEqual(self.store.latest_salt_day(), "2026-11-28")
        s2 = self.store.salt_of("2026-11-29")
        self.assertNotEqual(s2, s1)
        self.assertEqual(self.store.latest_salt_day(), "2026-11-29")
        self.assertTrue(self.store.cut_log())
        self.store.settle()

        # Meta and counters.
        self.assertIsNotNone(self.store.meta("since"))
        self.store.set_meta("last", "1796000000")
        self.assertEqual(self.store.meta("last"), "1796000000")
        self.store.bump("2026-10-01", "signups", 2)
        self.store.bump("2026-10-01", "signups", 3)
        self.assertEqual(self.store.counter("2026-10-01", "signups"), 5)
        self.assertEqual(self.store.counter("2026-10-01", "missing"), 0)

        # Events across an old day (>30d), a finished recent day, and today.
        ev = {"kind": "view", "wb": 2, "lang": "en", "path": "/", "ref": "", "ms": 20, "name": "", "msg": "", "src": "", "ver": "1"}
        self.store.add_event(self.now[0] - 40 * 86400, "2026-10-01", ev, vis="v1", vs=1, country="US", browser="Chrome", system="Linux", device="desktop")
        self.store.add_event(self.now[0] - 3 * 86400, "2026-11-26", ev, vis="v2", vs=1, country="AU", browser="Firefox", system="macOS", device="desktop")
        self.store.add_event(self.now[0], "2026-11-29", ev, vis="v3", vs=1, country="DE", browser="Safari", system="iOS", device="phone")

        self.assertEqual(self.store.oldest_event_day(), "2026-10-01")
        self.assertEqual(self.store.first_day(), "2026-10-01")
        self.assertGreater(self.store.size(), 0)
        self.assertEqual(self.store.size(), self.store.used_bytes())

        # sums_of() for today computes live; empty day returns {}; finished day caches into `days`.
        self.assertEqual(self.store.sums_of("2026-11-29", "2026-11-29")["visits"], 1)
        self.assertEqual(self.store.sums_of("2026-11-20", "2026-11-29"), {})
        old_sum = self.store.sums_of("2026-10-01", "2026-11-29")
        self.assertEqual((old_sum["visits"], old_sum["signups"]), (1, 5))

        # maintain() rolls up unfinished days and purges raw events/counters older than RAW_DAYS (30).
        gone = self.store.maintain("2026-11-29")
        self.assertEqual(gone, 1)
        self.assertEqual(self.store.oldest_event_day(), "2026-11-26")
        self.assertEqual(self.store.first_day(), "2026-10-01")  # kept in `days`
        self.assertEqual(self.store.counter("2026-10-01", "signups"), 0)

        # make_room() drops 2026-11-26 (keeping its summary) but never drops yesterday or today.
        dropped = self.store.make_room("2026-11-29", target=1)
        self.assertEqual(dropped, 1)
        self.assertEqual(self.store.oldest_event_day(), "2026-11-29")
        self.assertEqual(self.store.sums_of("2026-11-26", "2026-11-29")["visits"], 1)

    def test_collector_integration_and_oserror_compatible_error_mapping(self):
        geo = geodata.Geo(geodata.build(["8.8.8.0,8.8.8.255,US\n"], "2026-11"))
        col = analyticsmod.Collector(self.store, geo, "https://playants.org", self.clock)
        self.addCleanup(col.stop)
        ua = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/124.0.0.0 Safari/537.36"
        self.assertEqual(col.accept("8.8.8.8", ua, False, {"t": "view", "p": "/", "w": 1280, "l": "en"}), "ok")
        self.assertEqual(len(list(self.store.rows_of(col.today()))), 1)

        # Refused writes raise AnalyticsStoreUnavailable (which is both StoreUnavailable and OSError)
        # so Collector degrades cleanly to "busy" instead of crashing the hub.
        with self.srv.refusing_writes(fake_mariadb.OperationalError(2006, "gone away")):
            with self.assertRaises(analytics_mariadb.AnalyticsStoreUnavailable) as ctx:
                self.store.bump("2026-11-29", "accepted", 1)
            self.assertIsInstance(ctx.exception, base.StoreUnavailable)
            self.assertIsInstance(ctx.exception, OSError)
            self.assertEqual(col.accept("8.8.8.8", ua, False, {"t": "view", "p": "/game", "w": 1280, "l": "en"}), "busy")


class HubConfigAdminAndServerMariaDbTests(unittest.TestCase):
    """Managed MariaDB host env var wiring in hub/config.py, hub/admin.py, and async offloading in hub/server.py."""

    def test_config_sqlite_default_and_managed_mariadb_env_vars(self):
        # Default (ANTS_DB_HOST unset): 100% SQLite behavior preserved.
        cfg_sq = configmod.load({})
        self.assertIsNone(cfg_sq.mariadb_hub)
        self.assertIsNone(cfg_sq.mariadb_analytics)
        self.assertNotIn("db_backend", cfg_sq.summary())

        # External managed MariaDB settings parsed without leaking credentials.
        secret = "ManagedHubPass!42"
        env = {
            "ANTS_DB_HOST": "managed-db.internal",
            "ANTS_DB_PORT": "3306",
            "ANTS_DB_USER": "hub_user",
            "ANTS_DB_PASSWORD": secret,
            "ANTS_DB_HUB": "managed_hub_prod",
            "ANTS_DB_ANALYTICS": "managed_an_prod",
            "ANTS_DB_TLS": "verify_identity",
            "ANTS_DB_POOL_SIZE": "6",
        }
        cfg_my = configmod.load(env)
        self.assertEqual(cfg_my.mariadb_hub.database, "managed_hub_prod")
        self.assertEqual(cfg_my.mariadb_analytics.database, "managed_an_prod")
        self.assertEqual(cfg_my.mariadb_hub.pool_size, 6)
        self.assertEqual(cfg_my.summary()["db_backend"], "mariadb")
        self.assertEqual(cfg_my.summary()["db_tls"], "verify_identity")
        self.assertNotIn(secret, repr(cfg_my))
        self.assertNotIn(secret, repr(cfg_my.summary()))
        self.assertNotIn("managed-db.internal", repr(cfg_my.summary()))

        # Invalid MariaDB env raises ConfigError without echoing password.
        with self.assertRaises(configmod.ConfigError) as ctx:
            configmod.load(dict(env, ANTS_DB_PORT="99999"))
        self.assertNotIn(secret, str(ctx.exception))

        # ANTS_HUB_ANALYTICS=off with least-privilege per-schema hub creds (no analytics creds) must load cleanly.
        cfg_no_an = configmod.load({
            "ANTS_HUB_ANALYTICS": "off",
            "ANTS_DB_HOST": "managed-db.internal",
            "ANTS_DB_USER_HUB": "ants_hub_user",
            "ANTS_DB_PASSWORD_HUB": secret,
        })
        self.assertFalse(cfg_no_an.analytics)
        self.assertEqual(cfg_no_an.mariadb_hub.user, "ants_hub_user")
        self.assertIsNone(cfg_no_an.mariadb_analytics)

    def test_admin_cli_selects_mariadb_when_configured_and_sqlite_when_db_flag_passed(self):
        srv = fake_mariadb.FakeMariaDbServer(precreated=("managed_hub",))
        self.addCleanup(srv.close)
        env = {
            "ANTS_DB_HOST": "127.0.0.1",
            "ANTS_DB_USER": "u",
            "ANTS_DB_PASSWORD": "p",
            "ANTS_DB_HUB": "managed_hub",
            "ANTS_DB_TLS": "off",
        }
        real_cls = storemod.MariaDbStore

        def fake_store_factory(cfg, *args, **kwargs):
            return real_cls(cfg, *args, connect_fn=srv.connect, **kwargs)

        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(storemod, "MariaDbStore", side_effect=fake_store_factory):
            rc = adminmod.run(["status"], out=out, err=err, env=env)
        self.assertEqual(rc, 0, err.getvalue())
        self.assertIn("lines", out.getvalue())

        # Invalid ANTS_DB_PORT returns exit code 2.
        out_bad, err_bad = io.StringIO(), io.StringIO()
        rc_bad = adminmod.run(["status"], out=out_bad, err=err_bad, env=dict(env, ANTS_DB_PORT="notanumber"))
        self.assertEqual(rc_bad, 2)

        # Explicit --db overrides ANTS_DB_HOST and opens local SQLite.
        with tempfile.TemporaryDirectory() as tmp:
            db_path = os.path.join(tmp, "local.db")
            st = sqlite_store.Store(db_path)
            st.close()
            out_sq, err_sq = io.StringIO(), io.StringIO()
            rc_sq = adminmod.run(["--db", db_path, "status"], out=out_sq, err=err_sq, env=env)
            self.assertEqual(rc_sq, 0, err_sq.getvalue())

    def test_hub_server_offloads_mariadb_store_and_analytics_off_asyncio_loop(self):
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub", "ants_analytics"))
        self.addCleanup(srv.close)

        # 1. SQLite mode creates no db_adapter or analytics executor.
        with tempfile.TemporaryDirectory() as tmp:
            cfg_sq = configmod.load({"ANTS_HUB_DB": os.path.join(tmp, "hub.db"), "ANTS_HUB_ANALYTICS": "off"})
            sq_store = sqlite_store.Store(cfg_sq.db)
            self.addCleanup(sq_store.close)
            hub_sq = servermod.Hub(cfg_sq, sq_store, sessionmod.make(cfg_sq), logmod.Log(io.StringIO()))
            self.assertIsNone(hub_sq.db_adapter)
            self.assertIsNone(hub_sq._analytics_executor)

        # 2. MariaDB mode creates AsyncStoreAdapter + serialized analytics executor and runs off-loop.
        env = {
            "ANTS_DB_HOST": "127.0.0.1",
            "ANTS_DB_USER": "u",
            "ANTS_DB_PASSWORD": "p",
            "ANTS_DB_TLS": "off",
            "ANTS_DB_POOL_SIZE": "3",
            "ANTS_HUB_PUBLIC_URL": "https://playants.org",
        }
        cfg_my = configmod.load(env)
        my_store = mariadb.MariaDbStore(cfg_my.mariadb_hub, connect_fn=srv.connect)
        self.addCleanup(my_store.close)

        real_open = analytics_store.open_store

        def open_with_fake(target, clock):
            return real_open(target, clock, connect_fn=srv.connect)

        with mock.patch.object(analytics_store, "open_store", side_effect=open_with_fake):
            hub_my = servermod.Hub(cfg_my, my_store, sessionmod.make(cfg_my), logmod.Log(io.StringIO()))

        self.assertIsInstance(hub_my.db_adapter, mariadb_conn.AsyncStoreAdapter)
        self.assertIsNotNone(hub_my._analytics_executor)
        self.assertIsInstance(hub_my.analytics, servermod._AsyncAnalyticsDoor)

        async def exercise_offload():
            loop_tid = threading.get_ident()
            ticks = 0

            async def ticker():
                nonlocal ticks
                for _ in range(3):
                    await asyncio.sleep(0.01)
                    ticks += 1

            def slow_db_work():
                time.sleep(0.04)
                return (threading.get_ident(), my_store.size())

            def slow_analytics_work():
                time.sleep(0.04)
                return (threading.get_ident(), hub_my.analytics.collector.today())

            # Verify admit() and refuse() stay off the blocking analytics DB lock while a slow DB call holds it.
            admit_results = []

            async def probe_fast_analytics():
                await asyncio.sleep(0.01)
                t0 = time.monotonic()
                admit_results.append(hub_my.analytics.collector.admit())
                hub_my.analytics.collector.refuse()
                admit_results.append(time.monotonic() - t0)

            (db_tid, size_val), (an_tid, day_val), _, _ = await asyncio.gather(
                hub_my.run_db(slow_db_work),
                hub_my.run_analytics(slow_analytics_work),
                probe_fast_analytics(),
                ticker(),
            )
            # Verify report() and signup() run off-loop via run_analytics without stalling, and pending refused drains.
            await hub_my.run_analytics(hub_my.analytics.collector.signup)
            rep = await hub_my.run_analytics(hub_my.analytics.collector.report, day_val, day_val)
            await hub_my.on_tick_async(time.monotonic())
            await hub_my.stop()
            return loop_tid, db_tid, an_tid, size_val, day_val, ticks, admit_results, rep

        loop_tid, db_tid, an_tid, size_val, day_val, ticks, admit_results, rep = asyncio.run(exercise_offload())
        self.assertNotEqual(db_tid, loop_tid)
        self.assertNotEqual(an_tid, loop_tid)
        self.assertGreaterEqual(size_val, 0)
        self.assertRegex(day_val, r"^\d{4}-\d{2}-\d{2}$")
        self.assertEqual(ticks, 3)
        self.assertTrue(admit_results[0])
        self.assertLess(admit_results[1], 0.025)
        self.assertIn("days", rep)


class _FakePeer:
    """Minimal peer stub matching hub/chat.py's peer interface for async regression tests."""

    def __init__(self, identity):
        self.identity = identity
        self.closed = False
        self.sent = []
        self.closed_with = None
        self.strikes = 0
        self.charges = 0

    def send_text(self, data):
        self.sent.append(json.loads(data.decode("utf-8")))

    def close(self, code=1000, reason=""):
        self.closed = True
        self.closed_with = (code, reason)

    def strike(self):
        self.strikes += 1

    def charge(self):
        self.charges += 1


class MariaDbAsyncOffloadRegressionTests(unittest.TestCase):
    """Focused regression tests for MariaDB async concurrency and off-loop invariants."""

    def _make_hub(self, extra_env=None):
        srv = fake_mariadb.FakeMariaDbServer(precreated=("ants_hub",))
        self.addCleanup(srv.close)
        env = {
            "ANTS_DB_HOST": "127.0.0.1",
            "ANTS_DB_USER": "u",
            "ANTS_DB_PASSWORD": "p",
            "ANTS_DB_TLS": "off",
            "ANTS_DB_POOL_SIZE": "3",
            "ANTS_HUB_ANALYTICS": "off",
        }
        if extra_env:
            env.update(extra_env)
        cfg = configmod.load(env)
        store = mariadb.MariaDbStore(cfg.mariadb_hub, connect_fn=srv.connect)
        self.addCleanup(store.close)
        hub = servermod.Hub(cfg, store, sessionmod.make(cfg), logmod.Log(io.StringIO()))
        self.addCleanup(lambda: asyncio.run(hub.stop()))
        return hub, store

    def test_presence_flush_async_handles_forget_and_join_during_rtt(self):
        hub, _ = self._make_hub()
        chat = hub.chat
        presence = chat.presence
        peer_a = _FakePeer(sessionmod.Identity("1001", "Alice", False))
        peer_b = _FakePeer(sessionmod.Identity("2002", "Bob", False))
        chat.peers.add(peer_a)

        async def exercise():
            await hub.ensure_secret_async()
            await presence.flush_async(100.0, hub.run_db)
            self.assertIn("1001", presence.known)

            # Peer A disconnects, then during the DB RTT of flush_async() account 1001 is
            # forgotten (/hub/logout, /ban, /kick, expiry) and Peer B joins.
            peer_a.closed = True
            injected = False

            async def rtt_run_db(fn, *args, **kwargs):
                nonlocal injected
                res = await hub.run_db(fn, *args, **kwargs)
                if not injected and getattr(fn, "__name__", "") == "last_restriction":
                    injected = True
                    presence.forget("1001")
                    chat.peers.add(peer_b)
                return res

            await presence.flush_async(101.0, rtt_run_db)
            self.assertTrue(injected)
            self.assertNotIn("1001", presence.known)
            self.assertNotIn("1001", presence.away)
            self.assertIn("2002", presence.known)

            # A normal disconnect (without forget) still moves Peer B to Away cleanly.
            peer_b.closed = True
            await presence.flush_async(102.0, hub.run_db)
            self.assertNotIn("2002", presence.known)
            self.assertIn("2002", presence.away)

        asyncio.run(exercise())

    def test_unignore_async_handles_concurrent_unignore_and_forget_without_keyerror(self):
        hub, _ = self._make_hub()
        chat = hub.chat
        peer_tab1 = _FakePeer(sessionmod.Identity("1001", "Alice", False))
        peer_tab2 = _FakePeer(sessionmod.Identity("1001", "Alice", False))
        peer_target = _FakePeer(sessionmod.Identity("2002", "Target", False))
        chat.peers.update((peer_tab1, peer_tab2, peer_target))

        async def exercise():
            await hub.ensure_secret_async()
            me_ref = chat.ref("1001")
            await chat.commands.run_async(peer_tab1, "/ignore Target", hub.run_db)
            self.assertIn(me_ref, chat.commands.ignores)

            # Pause two concurrent /unignore calls inside run_db(_remove) so both read the
            # same entry before either mutates self.ignores.
            entered = 0
            both_entered = asyncio.Event()

            async def barrier_run_db(fn, *args, **kwargs):
                nonlocal entered
                if getattr(fn, "__name__", "") == "_remove":
                    entered += 1
                    if entered == 2:
                        both_entered.set()
                    await both_entered.wait()
                return await hub.run_db(fn, *args, **kwargs)

            peer_tab1.sent.clear()
            peer_tab2.sent.clear()
            await asyncio.gather(
                chat.commands.unignore_async(peer_tab1, "Target", barrier_run_db),
                chat.commands.unignore_async(peer_tab2, "Target", barrier_run_db),
            )
            self.assertNotIn(me_ref, chat.commands.ignores)
            for tab in (peer_tab1, peer_tab2):
                replies = [m for m in tab.sent if m.get("t") == "reply" and m.get("c") == "unignore"]
                self.assertEqual(len(replies), 1)
                self.assertEqual(replies[0]["r"], "ok")
                self.assertEqual(replies[0]["n"], 0)

            # Also verify /hub/forget during unignore_async RTT does not raise KeyError.
            await chat.commands.run_async(peer_tab1, "/ignore Target", hub.run_db)
            peer_tab1.sent.clear()

            async def forget_during_remove(fn, *args, **kwargs):
                res = await hub.run_db(fn, *args, **kwargs)
                if getattr(fn, "__name__", "") == "_remove":
                    chat.commands.forget("1001")
                return res

            await chat.commands.unignore_async(peer_tab1, "Target", forget_during_remove)
            self.assertNotIn(me_ref, chat.commands.ignores)
            replies = [m for m in peer_tab1.sent if m.get("t") == "reply" and m.get("c") == "unignore"]
            self.assertEqual(replies[-1]["r"], "ok")
            self.assertEqual(replies[-1]["n"], 0)

        asyncio.run(exercise())

    def test_images_sync_async_serializes_concurrent_calls_and_updates_on_loop(self):
        with tempfile.TemporaryDirectory() as img_dir:
            hub, store = self._make_hub({
                "ANTS_HUB_IMAGE_CONVERTER_URL": "http://127.0.0.1:4050",
                "ANTS_HUB_IMAGE_DIR": img_dir,
            })
            images = hub.images
            self.assertTrue(images.on)

            async def exercise():
                await hub.ensure_secret_async()
                loop_tid = threading.get_ident()
                ref_a = hub.chat.ref("1001")
                ref_b = hub.chat.ref("2002")
                self.assertTrue(store.set_noimages("1001", True, "admin"))

                in_first_marks = asyncio.Event()
                release_first = asyncio.Event()
                active_calls = 0
                max_concurrent = 0
                worker_tids = []
                apply_tids = []

                orig_apply = images._apply_sync

                def track_apply(seq, marks):
                    apply_tids.append(threading.get_ident())
                    return orig_apply(seq, marks)

                images._apply_sync = track_apply

                async def tracked_run_db(fn, *args, **kwargs):
                    nonlocal active_calls, max_concurrent
                    active_calls += 1
                    max_concurrent = max(max_concurrent, active_calls)
                    try:
                        if fn == store.noimages_marks and not in_first_marks.is_set():
                            in_first_marks.set()
                            await release_first.wait()
                        res = await hub.run_db(lambda: (threading.get_ident(), fn(*args, **kwargs)))
                        worker_tids.append(res[0])
                        return res[1]
                    finally:
                        active_calls -= 1

                first_task = asyncio.create_task(images.sync_async(tracked_run_db))
                await in_first_marks.wait()
                # Admin blocks ref_b while the first sync_async is in flight, then starts a second sync_async.
                await hub.run_db(store.set_noimages, "2002", True, "admin")
                second_task = asyncio.create_task(images.sync_async(tracked_run_db))
                await asyncio.sleep(0.01)
                # Second call must be queued on _sync_lock, never overlapping the first.
                self.assertEqual(max_concurrent, 1)
                release_first.set()

                c1, c2 = await asyncio.gather(first_task, second_task)
                self.assertEqual(max_concurrent, 1)
                self.assertTrue(images.loaded)
                self.assertEqual(images.blocked, {ref_a, ref_b})
                self.assertTrue(worker_tids and all(tid != loop_tid for tid in worker_tids))
                self.assertTrue(apply_tids and all(tid == loop_tid for tid in apply_tids))
                # First reading notifies everybody; second reading catches the newer change (or sees both).
                self.assertTrue(c1 or c2)

            asyncio.run(exercise())

    def test_h_handle_commands_never_call_store_profile_on_event_loop(self):
        hub, store = self._make_hub()
        chat = hub.chat
        peer_me = _FakePeer(sessionmod.Identity("1001", "Alice", False))
        chat.peers.add(peer_me)

        # Offline recent speaker in chat.ring (no open socket for account 3003).
        store.set_profile("3003", "bob_user", "BobDisplay", 1000)
        entry = store.add_line("3003", "OldBob", "hello from earlier", 0)
        chat.ring.append(entry)

        async def exercise():
            await hub.ensure_secret_async()
            loop_tid = threading.get_ident()
            ref_bob = chat.ref("3003")
            handle_bob = chat.follows.teach("1001", ref_bob, "OldBob")
            word = "h:" + handle_bob

            profile_tids = []
            orig_profile = store.profile

            def spy_profile(account):
                profile_tids.append(threading.get_ident())
                return orig_profile(account)

            with mock.patch.object(store, "profile", side_effect=spy_profile):
                for cmd in (
                    f"/follow {word}",
                    f"/msg {word}",
                    f"/ignore {word}",
                    f"/unignore {word}",
                    f"/unfollow {word}",
                ):
                    peer_me.sent.clear()
                    await chat.commands.run_async(peer_me, cmd, hub.run_db)
                    replies = [m for m in peer_me.sent if m.get("t") == "reply"]
                    self.assertEqual(len(replies), 1, f"expected reply for {cmd}, got {peer_me.sent}")
                    self.assertIn(replies[0]["r"], ("ok", "open"), f"unexpected refusal for {cmd}: {replies[0]}")
                    if replies[0]["c"] in ("follow", "msg"):
                        self.assertEqual(replies[0]["to"], "BobDisplay")

                # Also verify unknown-account handle (there is None) returns Person cleanly with zero DB calls.
                ref_ghost = chat.ref("9999")
                handle_ghost = chat.follows.teach("1001", ref_ghost, "Ghost")
                before = len(profile_tids)
                person = await chat.follows.by_handle_async("1001", handle_ghost, hub.run_db)
                self.assertEqual(person.ref, ref_ghost)
                self.assertIsNone(person.account)
                self.assertEqual(person.name, "Ghost")
                self.assertEqual(len(profile_tids), before)

            # All 5 commands must have looked up the offline profile strictly off the event loop.
            self.assertEqual(len(profile_tids), 5)
            self.assertTrue(all(tid != loop_tid for tid in profile_tids))

        asyncio.run(exercise())

    def test_you_of_and_welcome_with_nick_row_none_never_requery_store(self):
        hub, store = self._make_hub()
        chat = hub.chat
        who = sessionmod.Identity("1001", "Zoe", False, username="zoe_u", nick="Zoe", tag="ANT")
        peer = _FakePeer(who)
        chat.peers.add(peer)

        async def exercise():
            await hub.ensure_secret_async()
            calls = 0
            orig_nick_row = store.nick_row

            def spy_nick_row(account):
                nonlocal calls
                calls += 1
                return orig_nick_row(account)

            with mock.patch.object(store, "nick_row", side_effect=spy_nick_row):
                you = chat.you_of(who, nick_row=None)
                self.assertNotIn("nick", you)
                welcome = chat.welcome(peer, names={}, nick_row=None, want_picture=False)
                self.assertNotIn("nick", welcome["you"])
                self.assertEqual(calls, 0)

                # Omitted nick_row (sync callers) still queries store.nick_row once.
                chat.you_of(who)
                self.assertEqual(calls, 1)

        asyncio.run(exercise())

    def test_async_mute_notifies_only_the_target_account(self):
        hub, _ = self._make_hub({"ANTS_HUB_OWNER": "9001"})
        admin = _FakePeer(sessionmod.Identity("9001", "admin", False))
        target = _FakePeer(sessionmod.Identity("2002", "player", False))
        hub.chat.peers.update((admin, target))

        async def exercise():
            await hub.ensure_secret_async()
            await hub.chat.carry_out_async(admin, ("mute", "player", 5), hub.run_db)
            notice = {"t": "account_mute", "seconds": 300}
            self.assertIn(notice, target.sent)
            self.assertNotIn(notice, admin.sent)
            self.assertFalse(target.closed)
            await hub.chat.carry_out_async(admin, ("unmute", "player", 0), hub.run_db)
            self.assertIn({"t": "account_mute", "seconds": 0}, target.sent)

        asyncio.run(exercise())

    def test_kick_async_closes_socket_opened_during_rtt(self):
        hub, _ = self._make_hub({"ANTS_HUB_OWNER": "9001"})
        chat = hub.chat
        admin_peer = _FakePeer(sessionmod.Identity("9001", "admin", False))
        victim_1 = _FakePeer(sessionmod.Identity("2002", "victim", False))
        victim_2 = _FakePeer(sessionmod.Identity("2002", "victim", False))
        chat.peers.update((admin_peer, victim_1))

        async def exercise():
            await hub.ensure_secret_async()

            async def rtt_run_db(fn, *args, **kwargs):
                res = await hub.run_db(fn, *args, **kwargs)
                if getattr(fn, "__name__", "") == "end_sessions":
                    chat.peers.add(victim_2)
                return res

            await chat.carry_out_async(admin_peer, ("kick", "victim", None), rtt_run_db)
            for sock in (victim_1, victim_2):
                self.assertTrue(sock.closed)
                self.assertEqual(sock.closed_with, (1000, "kicked"))
                self.assertIn({"t": "bye", "why": "kicked", "guest": False, "seconds": 60}, sock.sent)

        asyncio.run(exercise())

    def test_size_cache_avoids_repeated_scans_and_invalidates_on_make_room(self):
        now = [1000.0]
        backend = fake_mariadb.FakeMariaDbServer(precreated=("hub",))
        cfg = mariadb_conn.MariaDbConfig(host="db.internal", port=3306, user="u", password="p", database="hub", tls="off")
        store = mariadb.MariaDbStore(cfg, clock=lambda: now[0], connect_fn=backend.connect)
        try:
            scans = 0
            orig_used_bytes = store._used_bytes

            def counting_used_bytes(cur):
                nonlocal scans
                scans += 1
                return orig_used_bytes(cur)

            with mock.patch.object(store, "_used_bytes", side_effect=counting_used_bytes):
                s0 = store.size()
                self.assertEqual(scans, 1)
                self.assertEqual(store.size(), s0)
                self.assertEqual(scans, 1)

                store.add_line("acct1", "Alice", "hello world", 0)
                s1 = store.size()
                self.assertGreater(s1, s0)
                self.assertEqual(scans, 1)

                # Advancing past TTL triggers a fresh scan.
                now[0] += mariadb.SIZE_CACHE_TTL_SECONDS + 0.1
                self.assertEqual(store.size(), s1)
                self.assertEqual(scans, 2)

                # make_room invalidates the cache immediately.
                store.make_room(0, chunk=10, keep=0)
                self.assertEqual(scans, 3)
                self.assertLess(store.size(), s1)
                self.assertEqual(scans, 4)
        finally:
            store.close()

    def test_db_errors_suppress_pymysql_cause_chain(self):
        @mariadb_conn.map_db_errors
        def failing():
            raise fake_mariadb.OperationalError(2006, "host=secret.internal user=admin sql=SELECT 1")

        with self.assertRaises(base.StoreError) as cm:
            failing()
        self.assertIsNone(cm.exception.__cause__)
        self.assertTrue(cm.exception.__suppress_context__)

    def test_legacy_discord_bridge_log_table_migrates_additively_on_init(self):
        backend = fake_mariadb.FakeMariaDbServer(precreated=("hub",))
        self.addCleanup(backend.close)
        cfg = mariadb_conn.MariaDbConfig(host="db.internal", port=3306, user="u", password="p", database="hub", tls="off")
        # Simulate an existing MariaDB database with the legacy 7-column discord_bridge_log schema.
        conn = backend.connect(cfg)
        try:
            cur = conn.cursor()
            cur.execute(
                "CREATE TABLE `discord_bridge_log` ("
                "`id` BIGINT NOT NULL AUTO_INCREMENT, "
                "`at` BIGINT NOT NULL, "
                "`key_id` VARCHAR(16) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL, "
                "`tool` VARCHAR(64) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL, "
                "`channel_id` VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT '', "
                "`ok` TINYINT NOT NULL, "
                "`ms` BIGINT NOT NULL, "
                "PRIMARY KEY (`id`), "
                "KEY `discord_bridge_log_at` (`at`)"
                ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_nopad_bin"
            )
            cur.execute(
                "INSERT INTO `discord_bridge_log` (`at`, `key_id`, `tool`, `channel_id`, `ok`, `ms`) "
                "VALUES (1700000000, 'a1b2c3d4', 'list_channels', '', 1, 15)"
            )
            conn.commit()
            cur.close()
        finally:
            conn.close()

        store = mariadb.MariaDbStore(cfg, clock=lambda: 1700000100.0, connect_fn=backend.connect)
        self.addCleanup(store.close)
        store.discord_bridge_log_add(
            "a1b2c3d4", "post_message", "333444555666777888", True, 88,
            key_name="Antigravity", channel_name="whats-new", message_id="810000000000000001",
            status="ok", summary="Posted release notes",
        )
        rows, total = store.discord_bridge_log_query(limit=10)
        self.assertEqual(total, 2)
        self.assertEqual(rows[0].tool, "post_message")
        self.assertEqual(rows[0].channel_name, "whats-new")
        self.assertEqual(rows[0].message_id, "810000000000000001")
        self.assertEqual(rows[1].tool, "list_channels")
        self.assertEqual(rows[1].status, "ok")
        self.assertTrue(rows[1].ok)


if __name__ == "__main__":
    unittest.main()
