"""MariaDB backend for site visit analytics (`hub/analytics_store.py` parity, schema v1).

Uses `hub/store/mariadb_conn.py` (`ConnectionPool`) and `hub/store/mariadb_ddl.py`
(`apply_ddl(conn, "analytics")` against a pre-created database; never runs `CREATE DATABASE`).
Errors inherit from both `StoreError`/`StoreUnavailable` and `OSError` so `hub/analytics.py`
drops failing writes gracefully without interrupting the chat hub.
"""
import functools
import json
import os

from . import analytics_events as events, analytics_sums as sums
from .store.base import StoreError, StoreUnavailable
from .store.mariadb_conn import ConnectionPool, MariaDbConfig, is_db_error, parse_mariadb_url, translate_db_error
from .store.mariadb_ddl import apply_ddl

SCHEMA = 1
RAW_DAYS = 30


class AnalyticsStoreError(StoreError, OSError):
    """Database refusal from the MariaDB analytics backend (caught by StoreError and OSError)."""


class AnalyticsStoreUnavailable(StoreUnavailable, AnalyticsStoreError):
    """Unavailable MariaDB analytics backend (caught by StoreUnavailable, StoreError, and OSError)."""


def _wrap_analytics_error(exc):
    if isinstance(exc, AnalyticsStoreError):
        return exc
    mapped = translate_db_error(exc)
    if isinstance(mapped, StoreUnavailable):
        return AnalyticsStoreUnavailable(str(mapped))
    return AnalyticsStoreError(str(mapped))


def _map_errors(method):
    @functools.wraps(method)
    def wrapped(*args, **kwargs):
        try:
            return method(*args, **kwargs)
        except AnalyticsStoreError:
            raise
        except Exception as exc:
            if is_db_error(exc):
                raise _wrap_analytics_error(exc) from None
            raise
    return wrapped


class MariaDbAnalyticsStore:
    """MariaDB implementation matching `hub/analytics_store.Store`'s public API."""

    def __init__(self, config, clock, *, connect_fn=None):
        if isinstance(config, str):
            config = parse_mariadb_url(config)
        elif not isinstance(config, MariaDbConfig):
            raise TypeError("config must be a MariaDbConfig or MariaDB URL string")
        self.config = config.validate()
        self.clock = clock
        self.log_dirty = False
        self.next_cut = 0.0
        self._pool = ConnectionPool(self.config, connect_fn=connect_fn)
        try:
            self.migrate()
        except BaseException:
            self._pool.close()
            raise

    @_map_errors
    def migrate(self):
        with self._pool.connection() as conn:
            apply_ddl(conn, "analytics")
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("INSERT IGNORE INTO `meta` (`k`, `v`) VALUES ('since', %s)", (str(int(self.clock())),))
            finally:
                cur.close()

    def close(self):
        self._pool.close()

    def _fetchone(self, sql, args=()):
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                cur.execute(sql, args)
                return cur.fetchone()
            finally:
                cur.close()

    def _fetchall(self, sql, args=()):
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                cur.execute(sql, args)
                return list(cur.fetchall())
            finally:
                cur.close()

    # ---- daily visitor salt --------------------------------------------------------------------------

    @_map_errors
    def salt_of(self, day):
        row = self._fetchone("SELECT `salt` FROM `salt` WHERE `day` = %s", (day,))
        stale_row = self._fetchone("SELECT COUNT(*) FROM `salt` WHERE `day` != %s", (day,))
        if row is not None and not int(stale_row[0]):
            return bytes(row[0])
        candidate = bytes(row[0]) if row is not None else os.urandom(32)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `salt` WHERE `day` != %s", (day,))
                cur.execute("INSERT IGNORE INTO `salt` (`day`, `salt`) VALUES (%s, %s)", (day, candidate))
                cur.execute("SELECT `salt` FROM `salt` WHERE `day` = %s", (day,))
                stored = cur.fetchone()
                return bytes(stored[0]) if stored is not None else candidate
            finally:
                cur.close()

    @_map_errors
    def latest_salt_day(self):
        row = self._fetchone("SELECT MAX(`day`) FROM `salt`")
        return row[0] if row else None

    def cut_log(self):
        self.log_dirty = False
        return True

    def settle(self):
        self.log_dirty = False

    @_map_errors
    def used_bytes(self):
        queries = (
            "SELECT COALESCE(SUM(LENGTH(`kind`) + LENGTH(`vis`) + LENGTH(`country`) + LENGTH(`browser`) + LENGTH(`system`) + "
            "LENGTH(`device`) + LENGTH(`lang`) + LENGTH(`path`) + LENGTH(`ref`) + LENGTH(`name`) + LENGTH(`msg`) + LENGTH(`src`) + LENGTH(`ver`) + 96), 0) FROM `events`",
            "SELECT COALESCE(SUM(LENGTH(`day`) + LENGTH(`sums`) + 32), 0) FROM `days`",
            "SELECT COALESCE(SUM(LENGTH(`day`) + LENGTH(`name`) + 24), 0) FROM `counters`",
            "SELECT COALESCE(SUM(LENGTH(`day`) + LENGTH(`salt`) + 24), 0) FROM `salt`",
            "SELECT COALESCE(SUM(LENGTH(`k`) + LENGTH(`v`) + 24), 0) FROM `meta`",
        )
        total = 0
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                for sql in queries:
                    cur.execute(sql)
                    total += int(cur.fetchone()[0] or 0)
            finally:
                cur.close()
        return total

    @_map_errors
    def size(self):
        return self.used_bytes()

    # ---- events and counters -------------------------------------------------------------------------

    @_map_errors
    def add_event(self, at, day, event, vis="", ret=0, vs=0, lb=0, country="", browser="", system="", device=""):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `events` (`at`, `day`, `kind`, `vis`, `ret`, `vs`, `lb`, `country`, `browser`, `system`, "
                    "`device`, `wb`, `lang`, `path`, `ref`, `ms`, `name`, `msg`, `src`, `ver`) "
                    "VALUES (%s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s)",
                    (
                        events.hour_of(at), day, event["kind"], vis, int(ret), int(vs), int(lb), country, browser,
                        system, device, int(event["wb"]), event["lang"], event["path"], event["ref"], int(event["ms"]),
                        event["name"], event["msg"], event["src"], event["ver"],
                    ),
                )
            finally:
                cur.close()

    @_map_errors
    def bump(self, day, name, n=1):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `counters` (`day`, `name`, `n`) VALUES (%s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `n` = `n` + VALUES(`n`)",
                    (day, name, int(n)),
                )
            finally:
                cur.close()

    @_map_errors
    def counter(self, day, name):
        row = self._fetchone("SELECT `n` FROM `counters` WHERE `day` = %s AND `name` = %s", (day, name))
        return int(row[0]) if row else 0

    @_map_errors
    def set_meta(self, key, value):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `meta` (`k`, `v`) VALUES (%s, %s) ON DUPLICATE KEY UPDATE `v` = VALUES(`v`)",
                    (key, str(value)),
                )
            finally:
                cur.close()

    @_map_errors
    def meta(self, key):
        row = self._fetchone("SELECT `v` FROM `meta` WHERE `k` = %s", (key,))
        return row[0] if row else None

    # ---- daily rollups and maintenance ---------------------------------------------------------------

    @_map_errors
    def rows_of(self, day):
        rows = self._fetchall(
            "SELECT `vis`, `ret`, `kind`, `vs`, `lb`, `country`, `browser`, `system`, `device`, `wb`, `lang`, "
            "`path`, `ref`, `ms`, `name`, `msg`, `src`, `ver` FROM `events` WHERE `day` = %s ORDER BY `vis`, `id`",
            (day,),
        )
        return [sums.Row._make(r) for r in rows]

    @_map_errors
    def sums_now(self, day):
        return sums.sums_of_day(day, self.rows_of(day), self.counter(day, "signups"))

    @_map_errors
    def sums_of(self, day, today):
        if day >= today:
            return self.sums_now(day)
        row = self._fetchone("SELECT `sums` FROM `days` WHERE `day` = %s", (day,))
        if row is not None:
            return json.loads(row[0])
        if self._fetchone("SELECT 1 FROM `events` WHERE `day` = %s LIMIT 1", (day,)) is None and not self.counter(day, "signups"):
            return {}
        return self.keep(day)

    @_map_errors
    def keep(self, day):
        made = self.sums_now(day)
        encoded = json.dumps(made, separators=(",", ":"), sort_keys=True)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `days` (`day`, `sums`) VALUES (%s, %s) ON DUPLICATE KEY UPDATE `sums` = VALUES(`sums`)",
                    (day, encoded),
                )
            finally:
                cur.close()
        return made

    @_map_errors
    def maintain(self, today):
        pending_days = self._fetchall(
            "SELECT `day` FROM `events` WHERE `day` < %s AND `day` NOT IN (SELECT `day` FROM `days`) "
            "UNION SELECT `day` FROM `counters` WHERE `name` = 'signups' AND `day` < %s "
            "AND `day` NOT IN (SELECT `day` FROM `days`)",
            (today, today),
        )
        for (day,) in pending_days:
            self.keep(day)
        oldest = events.add_days(today, -RAW_DAYS)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `events` WHERE `day` < %s", (oldest,))
                gone = cur.rowcount
                cur.execute("DELETE FROM `counters` WHERE `day` < %s", (oldest,))
            finally:
                cur.close()
        return gone

    @_map_errors
    def make_room(self, today, target):
        gone = 0
        while self.used_bytes() > target:
            oldest = self.oldest_event_day()
            if oldest is None or oldest >= events.add_days(today, -1):
                break
            if self._fetchone("SELECT 1 FROM `days` WHERE `day` = %s", (oldest,)) is None:
                self.keep(oldest)
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("DELETE FROM `events` WHERE `day` = %s", (oldest,))
                    gone += cur.rowcount
                finally:
                    cur.close()
        return gone

    @_map_errors
    def oldest_event_day(self):
        row = self._fetchone("SELECT MIN(`day`) FROM `events`")
        return row[0] if row else None

    @_map_errors
    def first_day(self):
        row = self._fetchone("SELECT MIN(`day`) FROM (SELECT `day` FROM `days` UNION SELECT `day` FROM `events`) AS `all_days`")
        return row[0] if row else None
