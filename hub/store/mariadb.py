"""MariaDB backend implementing `hub/store/base.py`'s StoreBase contract.

Uses `hub/store/mariadb_conn.py` (`ConnectionPool`, `map_db_errors`) and
`hub/store/mariadb_ddl.py` (`apply_ddl(conn, "hub")` against a pre-created database -- never
issuing `CREATE DATABASE`). Social and AI-key operations live in `hub/store/mariadb_social.py`.
"""
import hmac
import os
import threading
import time

from .base import (
    ACTIVE_MATCH_KEY,
    ACTIVE_MATCH_ROOM,
    IMAGE_NAME,
    IMAGE_TYPES,
    MAX_LINES,
    NOIMAGES_MAX,
    PICKS,
    PICTURE_DAYS,
    PICTURE_NAME,
    PROFILE_DAYS,
    PUBLIC,
    SESSION_KINDS,
    SHOW_BLOCKED,
    SHOW_OFF,
    SHOW_ON,
    Action,
    ActiveMatch,
    Image,
    ImageGone,
    Line,
    Profile,
    StoreBase,
    Usage,
    check_note,
    make_reply,
)
from ..limits import Limits
from .mariadb_conn import ConnectionPool, MariaDbConfig, is_db_error, map_db_errors, parse_mariadb_url, translate_db_error
from .mariadb_ddl import apply_ddl
from .mariadb_social import TRIM_ROWS, MariaDbSocialMixin, _MAX_LIMIT
from ..pseudo import reference

PICTURE_MARKS = 100000
IMAGE_PENDING_SECONDS = 600
SIZE_CACHE_TTL_SECONDS = 5.0


class MariaDbStore(MariaDbSocialMixin, StoreBase):
    """External MariaDB implementation of the hub's StoreBase contract."""

    max_noimages = NOIMAGES_MAX
    max_picture_marks = PICTURE_MARKS

    def __init__(self, config, clock=time.time, retention_days=7, max_lines=MAX_LINES, *, connect_fn=None):
        if isinstance(config, str):
            config = parse_mariadb_url(config)
        elif not isinstance(config, MariaDbConfig):
            raise TypeError("config must be a MariaDbConfig or MariaDB URL string")
        self.config = config.validate()
        self.clock = clock
        self.retention = retention_days * 86400
        self.max_lines = max_lines
        self.unsettled = False
        self.alerts_dropped = 0
        self._secret_cache = None
        self._social_lock = threading.RLock()
        self._size_lock = threading.Lock()
        self._size_cache = None
        self._size_cache_ttl = SIZE_CACHE_TTL_SECONDS
        self._pool = ConnectionPool(self.config, connect_fn=connect_fn)
        try:
            self._init_schema()
        except BaseException:
            self._pool.close()
            raise

    _DC_LOG_MIGRATE_COLS = (
        ("key_name", "VARCHAR(128) NOT NULL DEFAULT ''"),
        ("channel_name", "VARCHAR(128) NOT NULL DEFAULT ''"),
        ("thread_id", "VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT ''"),
        ("thread_name", "VARCHAR(128) NOT NULL DEFAULT ''"),
        ("message_id", "VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT ''"),
        ("status", "VARCHAR(32) CHARACTER SET ascii COLLATE ascii_nopad_bin NOT NULL DEFAULT ''"),
        ("summary", "VARCHAR(1024) NOT NULL DEFAULT ''"),
    )

    def _init_schema(self):
        with self._pool.connection() as conn:
            apply_ddl(conn, "hub")
            cur = conn.cursor()
            try:
                cur.execute("SHOW COLUMNS FROM `guest_bans`")
                altered = "name" not in {str(r[0]).lower() for r in cur.fetchall()}
                if altered:
                    cur.execute("ALTER TABLE `guest_bans` ADD COLUMN `name` VARCHAR(128) NOT NULL DEFAULT ''")
                cur.execute("SHOW COLUMNS FROM `challenge_matches`")
                if "match_format" not in {str(r[0]).lower() for r in cur.fetchall()}:
                    cur.execute("ALTER TABLE `challenge_matches` ADD COLUMN `match_format` VARCHAR(3) NOT NULL DEFAULT '1v1'")
                    altered = True
                cur.execute("SHOW COLUMNS FROM `lines`")
                if "reply_to" not in {str(r[0]).lower() for r in cur.fetchall()}:
                    cur.execute("ALTER TABLE `lines` ADD COLUMN `reply_to` BIGINT NOT NULL DEFAULT 0")
                    altered = True
                cur.execute("SHOW COLUMNS FROM `challenge_players`")
                if "splits_json" not in {str(r[0]).lower() for r in cur.fetchall()}:
                    cur.execute("ALTER TABLE `challenge_players` ADD COLUMN `splits_json` VARCHAR(2048) NOT NULL DEFAULT '{}'")
                    altered = True
                cur.execute("SHOW COLUMNS FROM `discord_bridge_log`")
                existing = {str(r[0]).lower() for r in cur.fetchall()}
                for col, decl in self._DC_LOG_MIGRATE_COLS:
                    if col not in existing:
                        cur.execute("ALTER TABLE `discord_bridge_log` ADD COLUMN `%s` %s" % (col, decl))
                        altered = True
                if altered and hasattr(conn, "commit"):
                    conn.commit()
            finally:
                cur.close()
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("INSERT IGNORE INTO `meta` (`k`, `v`) VALUES ('del_seq', 0)")
                cur.execute("INSERT IGNORE INTO `meta` (`k`, `v`) VALUES ('nick_hold_days', 7)")
                cur.execute("INSERT IGNORE INTO `secrets` (`k`, `v`) VALUES ('account', %s)", (os.urandom(32),))
                cur.execute("SELECT `v` FROM `secrets` WHERE `k` = 'account'")
                self._secret_cache = bytes(cur.fetchone()[0])
            finally:
                cur.close()

    def close(self):
        self._pool.close()

    def checkpoint(self):
        """No-op for MariaDB (kept for SQLite API parity with hub/server.py and hub/admin.py)."""
        self.unsettled = False
        return True

    # ---- low-level query helpers ---------------------------------------------------------------------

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

    @staticmethod
    def _delete_by_ids(cur, table, pk_col, ids):
        total = 0
        # Batch IN clauses to stay well below max_allowed_packet.
        for start in range(0, len(ids), 500):
            batch = ids[start:start + 500]
            placeholders = ", ".join(["%s"] * len(batch))
            cur.execute("DELETE FROM `%s` WHERE `%s` IN (%s)" % (table, pk_col, placeholders), tuple(batch))
            total += cur.rowcount
        return total

    @staticmethod
    def _bump_counter(cur, key):
        cur.execute("INSERT INTO `meta` (`k`, `v`) VALUES (%s, 1) ON DUPLICATE KEY UPDATE `v` = `v` + 1", (key,))
        cur.execute("SELECT `v` FROM `meta` WHERE `k` = %s", (key,))
        return int(cur.fetchone()[0])

    def _ref(self, account):
        return reference(self.secret(), account)

    def ref(self, account):
        """Return the 16-hex pseudonymous reference of `account`."""
        return self._ref(account)

    def _write_note(self, cur, note):
        if note is None:
            return
        actor, action, target, detail = check_note(note)
        cur.execute(
            "INSERT INTO `modlog` (`at`, `actor`, `action`, `target`, `detail`) VALUES (%s, %s, %s, %s, %s)",
            (int(self.clock()), actor, action, target, detail),
        )
        cur.execute("SELECT `id` FROM `modlog` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (int(self.max_modlog),))
        edge = cur.fetchone()
        if edge is not None:
            cur.execute("SELECT `id` FROM `modlog` WHERE `id` <= %s ORDER BY `id` ASC LIMIT %s", (edge[0], TRIM_ROWS))
            drop_ids = [r[0] for r in cur.fetchall()]
            if drop_ids:
                self._delete_by_ids(cur, "modlog", "id", drop_ids)

    def _mark_deleted(self, cur, line_id, by):
        seq = self._bump_counter(cur, "del_seq")
        cur.execute("UPDATE `lines` SET `deleted` = 1, `del_seq` = %s, `del_by` = %s WHERE `id` = %s", (seq, by, line_id))
        cur.execute("DELETE FROM `reactions` WHERE `line_id` = %s", (line_id,))

    def _count_picture_change(self, cur):
        self._bump_counter(cur, "pic_seq")

    def _count_noimages_change(self, cur):
        self._bump_counter(cur, "noimg_seq")

    def _count_restriction(self, cur):
        self._bump_counter(cur, "restrict_seq")

    # ---- lines ---------------------------------------------------------------------------------------

    def add_line(self, account, name, text, mod, image=None, tag="", reply_to=0):
        at = int(self.clock())
        picture = None
        reply = None
        target_id = reply_to if type(reply_to) is int and 0 < reply_to < 2 ** 62 else 0
        mark = 2 if mod == 2 else 1 if mod else 0
        ref = self._ref(account) if image is not None else None
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                if image is not None:
                    row = None
                    if isinstance(image, str) and IMAGE_NAME.match(image):
                        cur.execute(
                            "SELECT `x`, `w`, `h`, `tw`, `th`, `anim` FROM `images` "
                            "WHERE `name` = %s AND `ref` = %s AND `line` IS NULL AND `at` >= %s FOR UPDATE",
                            (image, ref, at - IMAGE_PENDING_SECONDS),
                        )
                        row = cur.fetchone()
                    if row is None:
                        raise ImageGone()
                    picture = Image(image, row[0], row[1], row[2], row[3], row[4], bool(row[5]))
                if target_id and account:
                    cur.execute(
                        "SELECT l.`id`, l.`name`, l.`text`, i.`name`, l.`at` "
                        "FROM `lines` l LEFT JOIN `images` i ON i.`line` = l.`id` "
                        "WHERE l.`id` = %s AND l.`deleted` = 0 AND l.`account` != '' AND l.`at` >= %s",
                        (target_id, at - self.retention),
                    )
                    trow = cur.fetchone()
                    if trow is not None:
                        reply = make_reply(trow[0], trow[1], trow[2], trow[3] is not None, trow[4])
                    if reply is None:
                        target_id = 0
                else:
                    target_id = 0
                cur.execute(
                    "INSERT INTO `lines` (`at`, `account`, `name`, `text`, `mod`, `tag`, `reply_to`) VALUES (%s, %s, %s, %s, %s, %s, %s)",
                    (at, account, name, text, mark, tag, target_id),
                )
                line_id = int(cur.lastrowid)
                if image is not None:
                    cur.execute("UPDATE `images` SET `line` = %s WHERE `name` = %s AND `line` IS NULL", (line_id, image))
                    if cur.rowcount != 1:
                        raise ImageGone()
                cur.execute("SELECT `id` FROM `lines` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (int(self.max_lines),))
                edge = cur.fetchone()
                trimmed = False
                if edge is not None:
                    cur.execute("SELECT `id` FROM `lines` WHERE `id` <= %s ORDER BY `id` ASC LIMIT %s", (edge[0], TRIM_ROWS))
                    drop_ids = [r[0] for r in cur.fetchall()]
                    if drop_ids:
                        self._delete_by_ids(cur, "lines", "id", drop_ids)
                        trimmed = True
            finally:
                cur.close()
        if trimmed:
            self._invalidate_size_cache()
        else:
            delta = (
                len(account.encode("utf-8"))
                + len(name.encode("utf-8"))
                + len(text.encode("utf-8"))
                + len((tag or "").encode("utf-8"))
                + 64
            )
            self._bump_size_cache(delta)
        return Line(line_id, at, account, name, text, mark, picture, tag, reply)

    def recent_lines(self, count):
        cutoff = int(self.clock()) - self.retention
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT `id` FROM `lines` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (int(self.max_lines),))
                edge = cur.fetchone()
                floor_id = int(edge[0]) if edge is not None else 0
                cur.execute(
                    "SELECT l.`id`, l.`at`, l.`account`, l.`name`, l.`text`, l.`mod`, "
                    "i.`name`, i.`x`, i.`w`, i.`h`, i.`tw`, i.`th`, i.`anim`, l.`tag`, "
                    "r.`id`, r.`name`, r.`text`, ri.`name`, r.`at` "
                    "FROM `lines` l "
                    "LEFT JOIN `images` i ON i.`line` = l.`id` "
                    "LEFT JOIN `lines` r ON l.`reply_to` > 0 AND r.`id` = l.`reply_to` AND r.`deleted` = 0 AND r.`account` != '' AND r.`at` >= %s "
                    "LEFT JOIN `images` ri ON ri.`line` = r.`id` "
                    "WHERE l.`deleted` = 0 AND l.`at` >= %s AND l.`id` > %s ORDER BY l.`id` DESC LIMIT %s",
                    (cutoff, cutoff, floor_id, int(count)),
                )
                rows = cur.fetchall()
            finally:
                cur.close()
        return [
            Line(
                *r[:6],
                Image(*r[6:12], bool(r[12])) if r[6] is not None else None,
                r[13],
                make_reply(r[14], r[15], r[16], r[17] is not None, r[18]) if r[14] is not None else None,
            )
            for r in reversed(rows)
        ]

    def account_of_line(self, line_id):
        row = self._fetchone("SELECT `account` FROM `lines` WHERE `id` = %s AND `deleted` = 0", (line_id,))
        return row[0] if row else None

    def delete_line(self, line_id, by, note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `lines` SET `deleted` = 1, `del_by` = %s WHERE `id` = %s AND `deleted` = 0", (by, line_id))
                if cur.rowcount == 0:
                    return False
                seq = self._bump_counter(cur, "del_seq")
                cur.execute("UPDATE `lines` SET `del_seq` = %s WHERE `id` = %s", (seq, line_id))
                cur.execute("DELETE FROM `reactions` WHERE `line_id` = %s", (line_id,))
                self._write_note(cur, note)
                return True
            finally:
                cur.close()

    def delete_lines_since(self, account, since, by, note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "SELECT `id` FROM `lines` WHERE `account` = %s AND `deleted` = 0 AND `at` >= %s ORDER BY `id` FOR UPDATE",
                    (account, int(since)),
                )
                ids = [r[0] for r in cur.fetchall()]
                for line_id in ids:
                    self._mark_deleted(cur, line_id, by)
                if ids:
                    self._write_note(cur, note)
                return len(ids)
            finally:
                cur.close()

    def deletions_since(self, seq):
        return self._fetchall("SELECT `del_seq`, `id` FROM `lines` WHERE `del_seq` > %s ORDER BY `del_seq`", (seq,))

    def last_deletion(self):
        row = self._fetchone("SELECT `v` FROM `meta` WHERE `k` = 'del_seq'")
        return int(row[0]) if row else 0

    def last_name(self, account):
        row = self._fetchone("SELECT `name` FROM `lines` WHERE `account` = %s ORDER BY `id` DESC LIMIT 1", (account,))
        return row[0] if row else ""

    def lines(self, count):
        return self._fetchall(
            "SELECT `id`, `at`, `account`, `name`, `text`, `deleted` FROM `lines` ORDER BY `id` DESC LIMIT %s",
            (int(count),),
        )

    def purge(self, chunk=2000):
        now = int(self.clock())
        chunk = max(1, int(chunk))
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT `id` FROM `lines` WHERE `at` < %s ORDER BY `id` ASC LIMIT %s", (now - self.retention, chunk))
                old_ids = [r[0] for r in cur.fetchall()]
                gone = self._delete_by_ids(cur, "lines", "id", old_ids) if old_ids else 0
                if gone < chunk:
                    cur.execute("SELECT `id` FROM `lines` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (int(self.max_lines),))
                    edge = cur.fetchone()
                    if edge is not None:
                        cur.execute("SELECT `id` FROM `lines` WHERE `id` <= %s ORDER BY `id` ASC LIMIT %s", (edge[0], chunk - gone))
                        over_ids = [r[0] for r in cur.fetchall()]
                        if over_ids:
                            gone += self._delete_by_ids(cur, "lines", "id", over_ids)
                cur.execute("DELETE FROM `mutes` WHERE `until` <= %s", (now,))
                cur.execute("DELETE FROM `guest_bans` WHERE `until` > 0 AND `until` <= %s", (now,))
                cur.execute("SELECT DISTINCT `account` FROM `sessions` WHERE `expires` <= %s", (now,))
                ended = [r[0] for r in cur.fetchall()]
                cur.execute("DELETE FROM `sessions` WHERE `expires` <= %s", (now,))
                self._drop_pictures_without_login(cur, ended, now)
                cur.execute("DELETE FROM `profiles` WHERE `updated` < %s", (now - PROFILE_DAYS * 86400,))
                cur.execute(
                    "DELETE FROM `pictures` WHERE (`show` = %s AND `until` <= %s) OR (`show` = %s AND `at` < %s)",
                    (SHOW_ON, now, SHOW_OFF, now - PICTURE_DAYS * 86400),
                )
                if cur.rowcount:
                    self._count_picture_change(cur)
                cur.execute("DELETE FROM `modlog` WHERE `at` < %s", (now - int(self.modlog_days * 86400),))
                cur.execute("SELECT `id` FROM `modlog` ORDER BY `id` DESC LIMIT %s OFFSET %s", (_MAX_LIMIT, int(self.max_modlog)))
                mod_extra = [r[0] for r in cur.fetchall()]
                if mod_extra:
                    self._delete_by_ids(cur, "modlog", "id", mod_extra)
                dropped_alerts = self._cut_alerts(cur, now)
                cur.execute("DELETE FROM `dms` WHERE `at` < %s", (now - int(self.dm_days * 86400),))
                cur.execute(
                    "DELETE FROM `reports` WHERE (`closed` > 0 AND `closed` < %s) OR (`closed` = 0 AND `at` < %s)",
                    (now - int(self.report_closed_days * 86400), now - int(self.report_open_days * 86400)),
                )
                ai_cut = now - int(self.ai_ended_days * 86400)
                cur.execute("DELETE FROM `ai_keys` WHERE `ends` < %s OR (`revoked` > 0 AND `revoked` < %s)", (ai_cut, ai_cut))
                cur.execute("DELETE FROM `ai_log` WHERE `at` < %s", (now - int(self.ai_log_days * 86400),))
                cur.execute("SELECT `id` FROM `ai_log` ORDER BY `id` DESC LIMIT %s OFFSET %s", (_MAX_LIMIT, int(self.ai_log_rows)))
                ai_extra = [r[0] for r in cur.fetchall()]
                if ai_extra:
                    self._delete_by_ids(cur, "ai_log", "id", ai_extra)
                dc_cut = now - int(Limits.discord_bridge_ended_days * 86400)
                cur.execute("DELETE FROM `discord_bridge_keys` WHERE `ends` < %s OR (`revoked` > 0 AND `revoked` < %s)", (dc_cut, dc_cut))
                cur.execute("DELETE FROM `discord_bridge_log` WHERE `at` < %s", (now - int(Limits.discord_bridge_log_days * 86400),))
                cur.execute("SELECT `id` FROM `discord_bridge_log` ORDER BY `id` DESC LIMIT %s OFFSET %s", (_MAX_LIMIT, int(Limits.discord_bridge_log_rows)))
                dc_extra = [r[0] for r in cur.fetchall()]
                if dc_extra:
                    self._delete_by_ids(cur, "discord_bridge_log", "id", dc_extra)
                cur.execute("DELETE FROM `nick_hold` WHERE `until` <= %s", (now,))
                cur.execute("DELETE FROM `login_claim` WHERE `until` <= %s", (now,))
                cur.execute("DELETE FROM `active_matches` WHERE `expires` <= %s", (now,))
                self._drop_orphan_reactions(cur)
            finally:
                cur.close()
        self.alerts_dropped += dropped_alerts
        self._invalidate_size_cache()
        return gone

    def _invalidate_size_cache(self):
        with self._size_lock:
            self._size_cache = None

    def _bump_size_cache(self, delta):
        with self._size_lock:
            if self._size_cache is not None:
                val, at = self._size_cache
                self._size_cache = (max(0, val + int(delta)), at)

    def _used_bytes(self, cur):
        """Immediate logical byte count across kept rows (shrinks deterministically on delete)."""
        queries = (
            "SELECT COALESCE(SUM(LENGTH(`account`) + LENGTH(`name`) + LENGTH(`text`) + LENGTH(`tag`) + 64), 0) FROM `lines`",
            "SELECT COALESCE(SUM(LENGTH(`account`) + LENGTH(`username`) + LENGTH(`display`) + 48), 0) FROM `profiles`",
            "SELECT COALESCE(SUM(LENGTH(`id`) + LENGTH(`account`) + LENGTH(`name`) + 48), 0) FROM `sessions`",
            "SELECT COALESCE(SUM(COALESCE(LENGTH(`png`), 0) + 64), 0) FROM `pictures`",
            "SELECT COALESCE(SUM(LENGTH(`account`) + LENGTH(`by`) + LENGTH(`name`) + 48), 0) FROM `mutes`",
            "SELECT COALESCE(SUM(LENGTH(`account`) + LENGTH(`by`) + LENGTH(`name`) + 48), 0) FROM `bans`",
            "SELECT COALESCE(SUM(LENGTH(`detail`) + 96), 0) FROM `modlog`",
            "SELECT COALESCE(SUM(LENGTH(`body`) + 96), 0) FROM `alerts`",
            "SELECT COALESCE(SUM(LENGTH(`text`) + LENGTH(`frm_name`) + LENGTH(`to_name`) + 96), 0) FROM `dms`",
            "SELECT COALESCE(SUM(LENGTH(`copy`) + LENGTH(`reporter_name`) + LENGTH(`reported_name`) + 96), 0) FROM `reports`",
        )
        total = 0
        for sql in queries:
            cur.execute(sql)
            total += int(cur.fetchone()[0] or 0)
        return total

    def size(self):
        now = float(self.clock())
        with self._size_lock:
            cached = self._size_cache
            if cached is not None and 0.0 <= (now - cached[1]) < self._size_cache_ttl:
                return cached[0]
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                total = self._used_bytes(cur)
            finally:
                cur.close()
        with self._size_lock:
            self._size_cache = (total, now)
        return total

    def make_room(self, target, chunk=2000, keep=1000):
        chunk, keep = max(1, int(chunk)), max(0, int(keep))
        self._invalidate_size_cache()
        if self.size() <= target:
            return 0
        edge = self._fetchone("SELECT `id` FROM `lines` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (keep,))
        if edge is None:
            return 0
        edge_id = int(edge[0])
        gone = 0
        dropped_alerts = 0
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                for kept in (0, 1):
                    cond = "`mod` = 0 AND `deleted` = 0" if kept == 0 else "(`mod` != 0 OR `deleted` != 0)"
                    cur.execute(
                        "SELECT `id` FROM `lines` WHERE `id` <= %s AND " + cond + " ORDER BY `id` ASC LIMIT %s",
                        (edge_id, chunk - gone),
                    )
                    drop_ids = [r[0] for r in cur.fetchall()]
                    if drop_ids:
                        gone += self._delete_by_ids(cur, "lines", "id", drop_ids)
                    if gone >= chunk:
                        break
                if gone:
                    dropped_alerts = self._drop_orphan_alerts(cur)
                    self._drop_orphan_reactions(cur)
            finally:
                cur.close()
        self.alerts_dropped += dropped_alerts
        self._invalidate_size_cache()
        return gone

    def usage(self):
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT COUNT(*), COALESCE(MIN(`at`), 0) FROM `lines`")
                line_count, oldest = cur.fetchone()
                used = self._used_bytes(cur)
            finally:
                cur.close()
        with self._size_lock:
            self._size_cache = (used, float(self.clock()))
        return Usage(used, 0, int(line_count), int(oldest or 0), 0)

    # ---- sessions ------------------------------------------------------------------------------------

    def add_session(self, key, account, name, seconds, keep, total, kind="web"):
        if kind not in SESSION_KINDS:
            raise ValueError("not a session kind")
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `sessions` (`id`, `account`, `name`, `created`, `expires`, `kind`) "
                    "VALUES (%s, %s, %s, %s, %s, %s)",
                    (key, account, name, now, now + int(seconds), kind),
                )
                cur.execute(
                    "SELECT `id` FROM `sessions` WHERE `account` = %s ORDER BY `created` DESC, (`id` = %s) DESC, `id` DESC LIMIT %s OFFSET %s",
                    (account, key, _MAX_LIMIT, int(keep)),
                )
                acct_over = [r[0] for r in cur.fetchall()]
                if acct_over:
                    self._delete_by_ids(cur, "sessions", "id", acct_over)
                cur.execute(
                    "SELECT `id`, `account` FROM `sessions` ORDER BY `created` DESC, (`id` = %s) DESC, `id` DESC LIMIT %s OFFSET %s",
                    (key, _MAX_LIMIT, int(total)),
                )
                cut = cur.fetchall()
                if cut:
                    self._delete_by_ids(cur, "sessions", "id", [r[0] for r in cut])
                    self._drop_pictures_without_login(cur, {r[1] for r in cut}, now)
            finally:
                cur.close()

    def session(self, key, kind=None):
        if kind is not None:
            if kind not in SESSION_KINDS:
                raise ValueError("not a session kind")
            row = self._fetchone(
                "SELECT `account`, `name`, `expires` FROM `sessions` WHERE `id` = %s AND `expires` > %s AND `kind` = %s",
                (key, int(self.clock()), kind),
            )
        else:
            row = self._fetchone(
                "SELECT `account`, `name`, `expires` FROM `sessions` WHERE `id` = %s AND `expires` > %s",
                (key, int(self.clock())),
            )
        return tuple(row) if row else None

    def delete_session(self, key, kind=None):
        if kind is not None and kind not in SESSION_KINDS:
            raise ValueError("not a session kind")
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                if kind is not None:
                    cur.execute("SELECT `account` FROM `sessions` WHERE `id` = %s AND `kind` = %s", (key, kind))
                    row = cur.fetchone()
                    cur.execute("DELETE FROM `sessions` WHERE `id` = %s AND `kind` = %s", (key, kind))
                else:
                    cur.execute("SELECT `account` FROM `sessions` WHERE `id` = %s", (key,))
                    row = cur.fetchone()
                    cur.execute("DELETE FROM `sessions` WHERE `id` = %s", (key,))
                gone = cur.rowcount == 1
                if row is not None:
                    self._drop_pictures_without_login(cur, [row[0]], int(self.clock()))
                return gone
            finally:
                cur.close()

    def end_sessions(self, account, note=None):
        ref = self._ref(account)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `sessions` WHERE `account` = %s", (account,))
                gone = cur.rowcount
                self._drop_picture(cur, ref)
                self._write_note(cur, note)
                return gone
            finally:
                cur.close()

    def logins(self, account):
        row = self._fetchone("SELECT COUNT(*) FROM `sessions` WHERE `account` = %s AND `expires` > %s", (account, int(self.clock())))
        return int(row[0]) if row else 0

    def has_login(self, account):
        return self._fetchone("SELECT 1 FROM `sessions` WHERE `account` = %s AND `expires` > %s LIMIT 1", (account, int(self.clock()))) is not None

    def forget(self, account, since=0):
        ref = self._ref(account)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "SELECT `id` FROM `lines` WHERE `account` = %s AND (`deleted` = 0 OR `del_seq` > %s)",
                    (account, int(since)),
                )
                ids = [int(r[0]) for r in cur.fetchall()]
                cur.execute("DELETE FROM `email_accounts` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `email_tokens` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `discord_links` WHERE `account` = %s OR `discord_id` = %s", (account, account))
                cur.execute("DELETE FROM `discord_unlinked` WHERE `account` = %s OR `discord_id` = %s", (account, account))
                cur.execute("DELETE FROM `account_merge_tokens` WHERE `target_account` = %s OR `source_account` = %s", (account, account))
                cur.execute("DELETE FROM `sessions` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM challenge_names WHERE account = %s", (account,))
                cur.execute("DELETE FROM challenge_players WHERE account = %s", (account,))
                cur.execute("DELETE FROM `profiles` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `pictures` WHERE `ref` = %s AND `show` != %s", (ref, SHOW_BLOCKED))
                if cur.rowcount:
                    self._count_picture_change(cur)
                cur.execute("DELETE FROM `lines` WHERE `account` = %s", (account,))
                cur.execute("UPDATE `images` SET `at` = 0 WHERE `ref` = %s AND `line` IS NULL", (ref,))
                cur.execute("UPDATE `mutes` SET `name` = '' WHERE `account` = %s", (account,))
                cur.execute("UPDATE `bans` SET `name` = '' WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `alerts` WHERE `ref` = %s OR `from_ref` = %s", (ref, ref))
                cur.execute("DELETE FROM `ignores` WHERE `ref` = %s OR `other` = %s", (ref, ref))
                cur.execute("DELETE FROM `nicknames` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `nick_hold` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `login_claim` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `follows` WHERE `ref` = %s OR `other` = %s", (ref, ref))
                cur.execute("DELETE FROM `dms` WHERE `frm` = %s OR `tor` = %s", (ref, ref))
                cur.execute("UPDATE `reports` SET `reporter` = '', `reporter_name` = '' WHERE `reporter` = %s", (ref,))
                cur.execute("UPDATE `reports` SET `reported_name` = '' WHERE `reported` = %s", (ref,))
                cur.execute("DELETE FROM `user_settings` WHERE `account` = %s", (account,))
                self._drop_ai(cur, ref)
                cur.execute("DELETE FROM `active_matches` WHERE `account` = %s", (account,))
                cur.execute("DELETE FROM `reactions` WHERE `ref` = %s", (ref,))
                self._drop_orphan_reactions(cur)
            finally:
                cur.close()
        return ids

    # ---- profiles ------------------------------------------------------------------------------------

    def set_profile(self, account, username, display, total):
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT `display`, `pick` FROM `profiles` WHERE `account` = %s FOR UPDATE", (account,))
                existing = cur.fetchone()
                if existing is None:
                    pick = "display" if display else "username"
                    cur.execute(
                        "INSERT INTO `profiles` (`account`, `username`, `display`, `pick`, `updated`) VALUES (%s, %s, %s, %s, %s)",
                        (account, username, display, pick, now),
                    )
                else:
                    old_display, old_pick = existing
                    pick = "display" if (old_display == "" and display != "") else old_pick
                    cur.execute(
                        "UPDATE `profiles` SET `username` = %s, `display` = %s, `pick` = %s, `updated` = %s WHERE `account` = %s",
                        (username, display, pick, now, account),
                    )
                cur.execute(
                    "SELECT `account` FROM `profiles` ORDER BY `updated` DESC, (`account` = %s) DESC, `account` DESC LIMIT %s OFFSET %s",
                    (account, _MAX_LIMIT, int(total)),
                )
                extra = [r[0] for r in cur.fetchall()]
                if extra:
                    self._delete_by_ids(cur, "profiles", "account", extra)
            finally:
                cur.close()
        self._invalidate_size_cache()

    def profile(self, account):
        row = self._fetchone("SELECT `username`, `display`, `pick` FROM `profiles` WHERE `account` = %s", (account,))
        return Profile(*row) if row else None

    def set_pick(self, account, pick):
        if pick not in PICKS:
            return False
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `profiles` SET `pick` = %s WHERE `account` = %s AND `display` != ''", (pick, account))
                if cur.rowcount > 0:
                    return True
                cur.execute("SELECT 1 FROM `profiles` WHERE `account` = %s AND `display` != ''", (account,))
                return cur.fetchone() is not None
            finally:
                cur.close()

    def usernames_by_reference(self, references):
        wanted = set(references)
        secret = self.secret()
        rows = self._fetchall("SELECT `account`, `username` FROM `profiles`")
        return {ref: username for ref, username in ((reference(secret, account), username) for account, username in rows) if ref in wanted}

    def account_of_reference(self, ref):
        secret = self.secret()
        rows = self._fetchall(
            "SELECT `account` FROM `profiles` UNION SELECT `account` FROM `lines` "
            "UNION SELECT `account` FROM `bans` UNION SELECT `account` FROM `mutes` "
            "UNION SELECT `account` FROM `sessions`"
        )
        found = {account for (account,) in rows if reference(secret, account) == ref}
        return next(iter(found)) if len(found) == 1 else None

    def account_of_username(self, username):
        rows = self._fetchall("SELECT `account` FROM `profiles` WHERE `username` = %s LIMIT 2", (username,))
        return rows[0][0] if len(rows) == 1 else None

    # ---- images and noimages -------------------------------------------------------------------------

    def add_image(self, account, name, image, nbytes):
        if not (isinstance(name, str) and IMAGE_NAME.match(name) and image.x in IMAGE_TYPES and isinstance(nbytes, int) and nbytes > 0):
            raise ValueError("not an image")
        ref = self._ref(account)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `images` (`name`, `ref`, `line`, `x`, `w`, `h`, `tw`, `th`, `anim`, `bytes`, `at`) "
                    "VALUES (%s, %s, NULL, %s, %s, %s, %s, %s, %s, %s, %s)",
                    (name, ref, image.x, image.w, image.h, image.tw, image.th, 1 if image.anim else 0, nbytes, int(self.clock())),
                )
            finally:
                cur.close()

    def pending_images(self, account):
        row = self._fetchone(
            "SELECT COUNT(*) FROM `images` WHERE `ref` = %s AND `line` IS NULL AND `at` >= %s",
            (self._ref(account), int(self.clock()) - IMAGE_PENDING_SECONDS),
        )
        return int(row[0]) if row else 0

    def image_of_line(self, line_id):
        row = self._fetchone(
            "SELECT i.`name`, i.`x`, i.`w`, i.`h`, i.`tw`, i.`th`, i.`anim` "
            "FROM `images` i JOIN `lines` l ON l.`id` = i.`line` WHERE l.`id` = %s AND l.`deleted` = 0",
            (line_id,),
        )
        return Image(*row[:6], bool(row[6])) if row else None

    def images_gone(self, stale_before):
        rows = self._fetchall(
            "SELECT i.`name`, i.`x` FROM `images` i "
            "WHERE (i.`line` IS NULL AND i.`at` < %s) "
            "OR (i.`line` IS NOT NULL AND NOT EXISTS (SELECT 1 FROM `lines` l WHERE l.`id` = i.`line` AND l.`deleted` = 0))",
            (int(stale_before),),
        )
        return [tuple(r) for r in rows]

    def drop_images(self, names):
        names = list(names)
        if not names:
            return
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                self._delete_by_ids(cur, "images", "name", names)
            finally:
                cur.close()

    def image_usage(self):
        row = self._fetchone("SELECT COUNT(*), COALESCE(SUM(`bytes`), 0) FROM `images`")
        return int(row[0]), int(row[1] or 0)

    def image_names(self):
        return {r[0] for r in self._fetchall("SELECT `name` FROM `images`")}

    def last_image_at(self):
        row = self._fetchone("SELECT MAX(`at`) FROM `images`")
        return None if (row is None or row[0] is None) else int(row[0])

    def _set_flag(self, ref, on, by, note):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                if on:
                    cur.execute("INSERT IGNORE INTO `noimages` (`ref`, `at`, `by`) VALUES (%s, %s, %s)", (ref, int(self.clock()), by))
                    changed = cur.rowcount == 1
                    if changed:
                        cur.execute(
                            "SELECT `ref` FROM `noimages` ORDER BY `at` DESC, (`ref` = %s) DESC, `ref` DESC LIMIT %s OFFSET %s",
                            (ref, _MAX_LIMIT, int(self.max_noimages)),
                        )
                        extra = [r[0] for r in cur.fetchall()]
                        if extra:
                            self._delete_by_ids(cur, "noimages", "ref", extra)
                else:
                    cur.execute("DELETE FROM `noimages` WHERE `ref` = %s", (ref,))
                    changed = cur.rowcount == 1
                if changed:
                    self._count_noimages_change(cur)
                    self._write_note(cur, note)
                return changed
            finally:
                cur.close()

    def set_noimages(self, account, on, by, note=None):
        return self._set_flag(self._ref(account), on, by, note)

    def set_noimages_by_reference(self, reference, on, by, note=None):
        if on is False and not self.noimages_state_by_reference(reference):
            return None
        return self._set_flag(reference, on, by, note)

    def noimages_marks(self):
        return {ref: (int(at), by) for ref, at, by in self._fetchall("SELECT `ref`, `at`, `by` FROM `noimages`")}

    def noimages_state_by_reference(self, reference):
        return self._fetchone("SELECT 1 FROM `noimages` WHERE `ref` = %s", (reference,)) is not None

    def last_noimages_change(self):
        row = self._fetchone("SELECT `v` FROM `meta` WHERE `k` = 'noimg_seq'")
        return int(row[0]) if row else 0

    # ---- pictures ------------------------------------------------------------------------------------

    def _drop_picture(self, cur, ref):
        cur.execute("SELECT `show`, `png` IS NOT NULL FROM `pictures` WHERE `ref` = %s", (ref,))
        row = cur.fetchone()
        if row is None:
            return False
        if row[0] == SHOW_ON:
            cur.execute("DELETE FROM `pictures` WHERE `ref` = %s", (ref,))
        else:
            cur.execute("UPDATE `pictures` SET `name` = NULL, `png` = NULL, `until` = 0 WHERE `ref` = %s", (ref,))
        if row[1]:
            self._count_picture_change(cur)
        return bool(row[1])

    def _drop_pictures_without_login(self, cur, accounts, now):
        for account in accounts:
            cur.execute("SELECT MAX(`expires`) FROM `sessions` WHERE `account` = %s AND `expires` > %s", (account, now))
            live = cur.fetchone()[0]
            ref = self._ref(account)
            if live is None:
                self._drop_picture(cur, ref)
            else:
                cur.execute("UPDATE `pictures` SET `until` = %s WHERE `ref` = %s AND `until` > %s", (live, ref, live))
                if cur.rowcount:
                    self._count_picture_change(cur)

    def set_picture(self, account, png, name, until, rows_max, bytes_max):
        if not (isinstance(png, bytes) and 0 < len(png) <= bytes_max and isinstance(name, str) and PICTURE_NAME.match(name)):
            return False
        ref, now = self._ref(account), int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT `show` FROM `pictures` WHERE `ref` = %s", (ref,))
                row = cur.fetchone()
                if row is not None and row[0] != SHOW_ON:
                    return False
                cur.execute("SELECT MAX(`expires`) FROM `sessions` WHERE `account` = %s AND `expires` > %s", (account, now))
                live = cur.fetchone()[0]
                if live is None:
                    return False
                cur.execute("SELECT 1 FROM `bans` WHERE `account` = %s", (account,))
                if cur.fetchone() is not None:
                    return False
                until = min(int(until), int(live))
                cur.execute(
                    "INSERT INTO `pictures` (`ref`, `show`, `name`, `png`, `until`, `at`) VALUES (%s, 1, %s, %s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `name` = VALUES(`name`), `png` = VALUES(`png`), `until` = VALUES(`until`), `at` = VALUES(`at`)",
                    (ref, name, png, until, now),
                )
                while True:
                    cur.execute("SELECT COUNT(*), COALESCE(SUM(LENGTH(`png`)), 0) FROM `pictures` WHERE `png` IS NOT NULL")
                    rows, size = cur.fetchone()
                    if int(rows) <= rows_max and int(size or 0) <= bytes_max:
                        break
                    cur.execute("SELECT `ref` FROM `pictures` WHERE `png` IS NOT NULL AND `ref` != %s ORDER BY `at` ASC, `ref` ASC LIMIT 1", (ref,))
                    victim = cur.fetchone()
                    if victim is None:
                        break
                    cur.execute("DELETE FROM `pictures` WHERE `ref` = %s", (victim[0],))
                self._count_picture_change(cur)
            finally:
                cur.close()
        return True

    def clear_picture(self, account):
        ref = self._ref(account)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                return self._drop_picture(cur, ref)
            finally:
                cur.close()

    def _set_show(self, ref, show, operator, note):
        if show not in (SHOW_ON, SHOW_OFF, SHOW_BLOCKED):
            raise ValueError("not a state of a picture")
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT `show` FROM `pictures` WHERE `ref` = %s", (ref,))
                row = cur.fetchone()
                now_in = int(row[0]) if row else SHOW_ON
                if now_in == SHOW_BLOCKED and show != SHOW_BLOCKED and not operator:
                    return SHOW_BLOCKED
                if show == now_in:
                    return show
                self._drop_picture(cur, ref)
                if show == SHOW_ON:
                    cur.execute("DELETE FROM `pictures` WHERE `ref` = %s", (ref,))
                else:
                    cur.execute(
                        "INSERT INTO `pictures` (`ref`, `show`, `name`, `png`, `until`, `at`) VALUES (%s, %s, NULL, NULL, 0, %s) "
                        "ON DUPLICATE KEY UPDATE `show` = VALUES(`show`), `at` = VALUES(`at`)",
                        (ref, show, now),
                    )
                    cur.execute(
                        "SELECT `ref` FROM `pictures` WHERE `show` = %s ORDER BY `at` DESC, (`ref` = %s) DESC, `ref` DESC LIMIT %s OFFSET %s",
                        (SHOW_OFF, ref, _MAX_LIMIT, int(self.max_picture_marks)),
                    )
                    extra = [r[0] for r in cur.fetchall()]
                    if extra:
                        self._delete_by_ids(cur, "pictures", "ref", extra)
                self._count_picture_change(cur)
                self._write_note(cur, note)
                return show
            finally:
                cur.close()

    def set_picture_show(self, account, show, operator=False, note=None):
        return self._set_show(self._ref(account), show, operator, note)

    def set_picture_show_by_reference(self, reference, show, operator=False, note=None):
        if self.picture_state_by_reference(reference) is None:
            return None
        return self._set_show(reference, show, operator, note)

    def picture_state_by_reference(self, reference):
        row = self._fetchone("SELECT `show` FROM `pictures` WHERE `ref` = %s", (reference,))
        return int(row[0]) if row else None

    def picture_look(self):
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("SELECT `v` FROM `meta` WHERE `k` = 'pic_seq'")
                seq_row = cur.fetchone()
                seq = int(seq_row[0]) if seq_row else 0
                cur.execute("SELECT `ref`, `name` FROM `pictures` WHERE `show` = %s AND `until` > %s AND `png` IS NOT NULL", (SHOW_ON, now))
                names = {r[0]: r[1] for r in cur.fetchall()}
                cur.execute("SELECT `ref`, `show` FROM `pictures` WHERE `show` != %s", (SHOW_ON,))
                marks = {r[0]: int(r[1]) for r in cur.fetchall()}
                cur.execute("SELECT MIN(`until`) FROM `pictures` WHERE `show` = %s AND `until` > %s AND `png` IS NOT NULL", (SHOW_ON, now))
                end_row = cur.fetchone()
                end = None if (end_row is None or end_row[0] is None) else int(end_row[0])
                return seq, names, marks, end
            finally:
                cur.close()

    def picture_state(self, account, touch=False):
        ref = self._ref(account)
        row = self._fetchone("SELECT `show` FROM `pictures` WHERE `ref` = %s", (ref,))
        if row is None:
            return SHOW_ON
        state = int(row[0])
        if touch and state == SHOW_OFF:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("UPDATE `pictures` SET `at` = %s WHERE `ref` = %s", (int(self.clock()), ref))
                finally:
                    cur.close()
        return state

    def has_picture(self, account):
        return self._fetchone("SELECT 1 FROM `pictures` WHERE `ref` = %s AND `png` IS NOT NULL", (self._ref(account),)) is not None

    def picture(self, name):
        if not isinstance(name, str) or not PICTURE_NAME.match(name):
            return None
        row = self._fetchone(
            "SELECT `png` FROM `pictures` WHERE `name` = %s AND `show` = %s AND `until` > %s AND `png` IS NOT NULL",
            (name, SHOW_ON, int(self.clock())),
        )
        return bytes(row[0]) if row else None

    def picture_names(self):
        rows = self._fetchall("SELECT `ref`, `name` FROM `pictures` WHERE `show` = %s AND `until` > %s AND `png` IS NOT NULL", (SHOW_ON, int(self.clock())))
        return {r[0]: r[1] for r in rows}

    def picture_marks(self):
        return {r[0]: int(r[1]) for r in self._fetchall("SELECT `ref`, `show` FROM `pictures` WHERE `show` != %s", (SHOW_ON,))}

    def picture_end(self):
        row = self._fetchone("SELECT MIN(`until`) FROM `pictures` WHERE `show` = %s AND `until` > %s AND `png` IS NOT NULL", (SHOW_ON, int(self.clock())))
        return None if (row is None or row[0] is None) else int(row[0])

    def last_picture_change(self):
        row = self._fetchone("SELECT `v` FROM `meta` WHERE `k` = 'pic_seq'")
        return int(row[0]) if row else 0

    def picture_usage(self):
        row = self._fetchone("SELECT COUNT(*), COALESCE(SUM(LENGTH(`png`)), 0) FROM `pictures` WHERE `png` IS NOT NULL")
        return int(row[0]), int(row[1] or 0)

    # ---- mutes, bans, secret, modlog -----------------------------------------------------------------

    def mute(self, account, minutes, by, name="", note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                self._count_restriction(cur)
                if minutes <= 0:
                    cur.execute("DELETE FROM `mutes` WHERE `account` = %s", (account,))
                    if cur.rowcount == 1:
                        self._write_note(cur, note)
                    return 0
                now = int(self.clock())
                until = now + int(minutes) * 60
                cur.execute(
                    "INSERT INTO `mutes` (`account`, `until`, `at`, `by`, `name`) VALUES (%s, %s, %s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `until` = VALUES(`until`), `at` = VALUES(`at`), `by` = VALUES(`by`), `name` = VALUES(`name`)",
                    (account, until, now, by, name),
                )
                self._write_note(cur, note)
                return until
            finally:
                cur.close()

    def muted_until(self, account):
        row = self._fetchone("SELECT `until` FROM `mutes` WHERE `account` = %s", (account,))
        return int(row[0]) if row and row[0] > self.clock() else 0

    def ban(self, account, by, name="", note=None, *, address=None):
        ref = self._ref(account)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                self._count_restriction(cur)
                if address:
                    self._write_ip_ban(cur, address, name)
                cur.execute(
                    "INSERT INTO `bans` (`account`, `at`, `by`, `name`) VALUES (%s, %s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `at` = VALUES(`at`), `by` = VALUES(`by`), `name` = VALUES(`name`)",
                    (account, int(self.clock()), by, name),
                )
                self._drop_picture(cur, ref)
                self._drop_ai(cur, ref)
                cur.execute("DELETE FROM `reactions` WHERE `ref` = %s", (ref,))
                self._drop_orphan_reactions(cur)
                self._write_note(cur, note)
            finally:
                cur.close()

    def unban(self, account, note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                self._count_restriction(cur)
                cur.execute("DELETE FROM `bans` WHERE `account` = %s", (account,))
                done = cur.rowcount == 1
                if done:
                    self._write_note(cur, note)
                return done
            finally:
                cur.close()

    def ip_bans(self):
        return self._fetchall("SELECT address, name FROM ip_bans")

    @staticmethod
    def _write_ip_ban(cur, address, name):
        if name is None:
            cur.execute("DELETE FROM ip_bans WHERE address = %s", (address,))
        else:
            cur.execute("INSERT INTO ip_bans (address, name) VALUES (%s, %s) ON DUPLICATE KEY UPDATE name = VALUES(name)", (address, name))

    def set_ip_ban(self, address, name, note):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                self._write_ip_ban(cur, address, name)
                self._write_note(cur, note)
            finally:
                cur.close()

    def guest_bans(self):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM guest_bans WHERE `until` > 0 AND `until` <= %s", (int(self.clock()),))
                cur.execute("SELECT address, `until`, `name` FROM guest_bans")
                return cur.fetchall()
            finally:
                cur.close()

    def set_guest_ban(self, address, until, note, name=""):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM guest_bans WHERE address = %s OR (`until` > 0 AND `until` <= %s)", (address, int(self.clock())))
                if until is not None:
                    cur.execute("INSERT INTO guest_bans (address, `until`, `name`) VALUES (%s, %s, %s)", (address, until, name))
                self._write_note(cur, note)
            finally:
                cur.close()

    def is_banned(self, account):
        return self._fetchone("SELECT 1 FROM `bans` WHERE `account` = %s", (account,)) is not None

    def mutes(self):
        return self._fetchall("SELECT `account`, `name`, `until`, `by` FROM `mutes` WHERE `until` > %s ORDER BY `until`", (int(self.clock()),))

    def bans(self):
        return self._fetchall("SELECT `account`, `name`, `at`, `by` FROM `bans` ORDER BY `at`")

    def last_restriction(self):
        row = self._fetchone("SELECT `v` FROM `meta` WHERE `k` = 'restrict_seq'")
        return int(row[0]) if row else 0

    def user_settings(self, account):
        row = self._fetchone("SELECT `data`, `updated` FROM `user_settings` WHERE `account` = %s", (account,))
        return (row[0], int(row[1])) if row is not None else None

    def save_user_settings(self, account, data):
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `user_settings` (`account`, `data`, `updated`) VALUES (%s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `data` = VALUES(`data`), `updated` = VALUES(`updated`)",
                    (account, str(data), now),
                )
            finally:
                cur.close()
        return now

    def delete_user_settings(self, account):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `user_settings` WHERE `account` = %s", (account,))
                return bool(cur.rowcount)
            finally:
                cur.close()

    def secret(self):
        if self._secret_cache is None:
            row = self._fetchone("SELECT `v` FROM `secrets` WHERE `k` = 'account'")
            self._secret_cache = bytes(row[0])
        return self._secret_cache

    def log_action(self, note):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                self._write_note(cur, note)
            finally:
                cur.close()

    def actions(self, since=0, limit=1000):
        rows = self._fetchall(
            "SELECT `id`, `at`, `actor`, `action`, `target`, `detail` FROM `modlog` WHERE `at` >= %s ORDER BY `id` DESC LIMIT %s",
            (int(since), int(limit)),
        )
        return [Action(*r) for r in rows]

    # ---- account-tied active match rejoin records (hub/activematch.py) ---------------------------------

    def active_match_get(self, account):
        if not isinstance(account, str) or not account:
            return None
        row = self._fetchone(
            "SELECT `room`, `seat`, `seat_key`, `server`, `map`, `updated`, `expires` FROM `active_matches` WHERE `account` = %s AND `expires` > %s",
            (account, int(self.clock())),
        )
        return ActiveMatch(row[0], int(row[1]), row[2], row[3], row[4], int(row[5]), int(row[6])) if row else None

    def active_match_set(self, account, room, seat, seat_key, server, map_name, ttl_seconds):
        if not isinstance(account, str) or not account:
            raise ValueError("account")
        if not isinstance(room, str) or not ACTIVE_MATCH_ROOM.match(room):
            raise ValueError("room")
        if type(seat) is not int or not (0 <= seat <= 3):
            raise ValueError("seat")
        if not isinstance(seat_key, str) or not ACTIVE_MATCH_KEY.match(seat_key) or seat_key == "0" * 32:
            raise ValueError("seat_key")
        srv = str(server or "")[:255]
        mp = str(map_name or "")[:64]
        ttl = max(1, int(ttl_seconds))
        now = int(self.clock())
        expires = now + ttl
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `active_matches` (`account`, `room`, `seat`, `seat_key`, `server`, `map`, `updated`, `expires`) "
                    "VALUES (%s, %s, %s, %s, %s, %s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `room` = VALUES(`room`), `seat` = VALUES(`seat`), `seat_key` = VALUES(`seat_key`), "
                    "`server` = VALUES(`server`), `map` = VALUES(`map`), `updated` = VALUES(`updated`), `expires` = VALUES(`expires`)",
                    (account, room, seat, seat_key, srv, mp, now, expires),
                )
            finally:
                cur.close()
        return ActiveMatch(room, seat, seat_key, srv, mp, now, expires)

    def active_match_delete(self, account, room=None, seat_key=None):
        if not isinstance(account, str) or not account:
            return False
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                if room is None and seat_key is None:
                    cur.execute("DELETE FROM `active_matches` WHERE `account` = %s", (account,))
                    return cur.rowcount > 0
                cur.execute("SELECT `room`, `seat_key` FROM `active_matches` WHERE `account` = %s FOR UPDATE", (account,))
                row = cur.fetchone()
                if row is None:
                    return False
                if room is not None and row[0] != room:
                    return False
                if seat_key is not None and not hmac.compare_digest(row[1], seat_key):
                    return False
                cur.execute("DELETE FROM `active_matches` WHERE `account` = %s", (account,))
                return cur.rowcount > 0
            finally:
                cur.close()


for _name in PUBLIC + ("checkpoint",):
    setattr(MariaDbStore, _name, map_db_errors(getattr(MariaDbStore, _name)))


def _init_mapped(orig):
    def wrapped(self, *args, **kwargs):
        try:
            return orig(self, *args, **kwargs)
        except (TypeError, ValueError):
            raise
        except Exception as exc:
            if is_db_error(exc):
                raise translate_db_error(exc) from None
            raise
    return wrapped


MariaDbStore.__init__ = _init_mapped(MariaDbStore.__init__)
