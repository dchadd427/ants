"""Social and AI-key operations for MariaDbStore (alerts, ignores, nicknames, follows, DMs, reports, AI keys).

Split out from `hub/store/mariadb.py` so every module stays concise and well under size limits.
All identifiers are backtick-quoted, all values use `%s` placeholders, and all multi-row deletes
avoid MariaDB's self-referencing subquery error (errno 1093).
"""
import json
import re

from .base import (
    AI_DIGEST,
    AI_KEY_ID,
    AI_SCOPES,
    ALERT_BODY_MAX,
    ALERT_KINDS,
    DISCORD_BRIDGE_LOG_NAME_MAX,
    DISCORD_BRIDGE_LOG_STATUS,
    DISCORD_BRIDGE_LOG_SUMMARY_MAX,
    DISCORD_BRIDGE_SCOPES,
    DISCORD_SNOWFLAKE,
    REFERENCE,
    REPORT_REASONS,
    AiKey,
    Alert,
    DiscordBridgeChannel,
    DiscordBridgeKey,
    DiscordBridgeLogEntry,
    Message,
    Nick,
    Report,
    clean_discord_log_text,
    escape_sql_like,
)
from ..limits import Limits
from .mariadb_conn import is_integrity_error

AI_TOOL = re.compile(r"[a-z_]{1,32}\Z")
TRIM_ROWS = 8
_MAX_LIMIT = 1000000000

_COLUMNS_DM = "`id`, `at`, `frm`, `tor`, `text`, `frm_name`, `to_name`"
_VISIBLE_DM = "((`frm` = %s AND `tor` = %s AND `gone_frm` = 0) OR (`frm` = %s AND `tor` = %s AND `gone_to` = 0 AND `hide` = 0))"
_COLUMNS_AI = "`id`, `ref`, `name`, `scope`, `digest`, `made`, `ends`, `used`, `calls`, `revoked`"
_COLUMNS_DC = "`id`, `name`, `scope`, `digest`, `made`, `ends`, `used`, `calls`, `revoked`"


class MariaDbSocialMixin:
    """Mixin implementing alerts, ignores, nicknames, follows, DMs, reports, and AI keys."""

    ai_log_days = 30
    ai_log_rows = 10000
    ai_ended_days = 7

    # ---- alerts --------------------------------------------------------------------------------------

    def _cut_alerts(self, cur, now):
        cur.execute("DELETE FROM `alerts` WHERE `at` < %s", (now - int(self.alert_days * 86400),))
        return self._drop_orphan_alerts(cur)

    def _drop_orphan_alerts(self, cur):
        cur.execute(
            "SELECT a.`id` FROM `alerts` a LEFT JOIN `lines` l ON l.`id` = a.`line` "
            "WHERE a.`line` IS NOT NULL AND l.`id` IS NULL"
        )
        drop_ids = [r[0] for r in cur.fetchall()]
        if drop_ids:
            return self._delete_by_ids(cur, "alerts", "id", drop_ids)
        return 0

    def add_alert(self, ref, kind, body, from_ref="", line=None, keep=30, days=7, unread=1, replace=False):
        if kind not in ALERT_KINDS or not isinstance(body, str) or len(body.encode("utf-8")) > ALERT_BODY_MAX:
            raise ValueError("not an alert")
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                if replace and from_ref:
                    cur.execute(
                        "DELETE FROM `alerts` WHERE `ref` = %s AND `kind` = %s AND `from_ref` = %s",
                        (ref, kind, from_ref),
                    )
                cur.execute(
                    "INSERT INTO `alerts` (`ref`, `at`, `kind`, `body`, `from_ref`, `line`, `unread`) "
                    "VALUES (%s, %s, %s, %s, %s, %s, %s)",
                    (ref, now, kind, body, from_ref, line, 1 if unread else 0),
                )
                alert_id = int(cur.lastrowid)
                cur.execute("DELETE FROM `alerts` WHERE `ref` = %s AND `at` < %s", (ref, now - int(days * 86400)))
                cur.execute(
                    "SELECT `id` FROM `alerts` WHERE `ref` = %s ORDER BY `id` DESC LIMIT %s OFFSET %s",
                    (ref, _MAX_LIMIT, int(keep)),
                )
                extra = [r[0] for r in cur.fetchall()]
                if extra:
                    self._delete_by_ids(cur, "alerts", "id", extra)
            finally:
                cur.close()
        return Alert(alert_id, now, kind, body, line, 1 if unread else 0)

    def drop_alerts_from(self, ref, from_ref, kind):
        if not from_ref:
            return 0
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "DELETE FROM `alerts` WHERE `ref` = %s AND `kind` = %s AND `from_ref` = %s",
                    (ref, kind, from_ref),
                )
                return cur.rowcount
            finally:
                cur.close()

    def alerts(self, ref, keep=30, days=7):
        rows = self._fetchall(
            "SELECT `id`, `at`, `kind`, `body`, `line`, `unread` FROM `alerts` "
            "WHERE `ref` = %s AND `at` >= %s ORDER BY `id` DESC LIMIT %s",
            (ref, int(self.clock()) - int(days * 86400), int(keep)),
        )
        return [Alert(*r) for r in rows]

    def read_alerts(self, ref, upto):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "UPDATE `alerts` SET `unread` = 0 WHERE `ref` = %s AND `id` <= %s AND `unread` = 1",
                    (ref, int(upto)),
                )
                return cur.rowcount
            finally:
                cur.close()

    def clear_alerts(self, ref):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `alerts` WHERE `ref` = %s", (ref,))
                return cur.rowcount
            finally:
                cur.close()

    def change_alert(self, ref, alert_id, body):
        if not isinstance(body, str) or len(body.encode("utf-8")) > ALERT_BODY_MAX:
            raise ValueError("not an alert")
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `alerts` SET `body` = %s WHERE `ref` = %s AND `id` = %s", (body, ref, int(alert_id)))
                if cur.rowcount > 0:
                    return True
                cur.execute("SELECT 1 FROM `alerts` WHERE `ref` = %s AND `id` = %s", (ref, int(alert_id)))
                return cur.fetchone() is not None
            finally:
                cur.close()

    def drop_alerts_of_lines(self, line_ids):
        refs = set()
        line_ids = [int(line_id) for line_id in line_ids]
        if not line_ids:
            return refs
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                for line_id in line_ids:
                    cur.execute("SELECT DISTINCT `ref` FROM `alerts` WHERE `line` = %s", (line_id,))
                    for (ref,) in cur.fetchall():
                        refs.add(ref)
                    cur.execute("DELETE FROM `alerts` WHERE `line` = %s", (line_id,))
            finally:
                cur.close()
        return refs

    # ---- ignores -------------------------------------------------------------------------------------

    def ignores(self):
        out = {}
        for ref, other, name in self._fetchall("SELECT `ref`, `other`, `name` FROM `ignores` ORDER BY `at`, `seq`"):
            out.setdefault(ref, {})[other] = name
        return out

    def ignore_add(self, ref, other, name, most=50):
        if not (isinstance(ref, str) and isinstance(other, str) and isinstance(name, str)):
            raise ValueError("not an ignore")
        now = int(self.clock())
        with self._social_lock:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("SELECT 1 FROM `ignores` WHERE `ref` = %s AND `other` = %s", (ref, other))
                    exists = cur.fetchone() is not None
                    if not exists:
                        cur.execute("SELECT COUNT(*) FROM `ignores` WHERE `ref` = %s", (ref,))
                        if cur.fetchone()[0] >= int(most):
                            return False
                    cur.execute(
                        "INSERT INTO `ignores` (`ref`, `other`, `name`, `at`) VALUES (%s, %s, %s, %s) "
                        "ON DUPLICATE KEY UPDATE `name` = VALUES(`name`), `at` = VALUES(`at`)",
                        (ref, other, name, now),
                    )
                finally:
                    cur.close()
        return True

    def ignore_remove(self, ref, other):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `ignores` WHERE `ref` = %s AND `other` = %s", (ref, other))
                return cur.rowcount > 0
            finally:
                cur.close()

    # ---- nicknames and tags --------------------------------------------------------------------------

    def nick_row(self, account):
        row = self._fetchone("SELECT `nick`, `key`, `nick_at`, `tag` FROM `nicknames` WHERE `account` = %s", (account,))
        return Nick(*row) if row else None

    def nick_owner(self, key):
        row = self._fetchone("SELECT `account`, `folded` FROM `nicknames` WHERE `key` = %s", (key,))
        if row is None:
            row = self._fetchone(
                "SELECT `account`, `folded` FROM `nick_hold` WHERE `key` = %s AND `until` > %s",
                (key, int(self.clock())),
            )
        return (row[0], row[1]) if row else None

    def nick_put(self, account, nick, folded, key, nick_at, tag, hold_until):
        for value in (account, nick, folded, key, tag):
            if not isinstance(value, str):
                raise ValueError("not a nickname")
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `nick_hold` WHERE `until` <= %s", (now,))
                cur.execute("SELECT `folded` FROM `nicknames` WHERE `key` = %s AND `account` != %s FOR UPDATE", (key, account))
                other = cur.fetchone()
                if other is None:
                    cur.execute("SELECT `folded` FROM `nick_hold` WHERE `key` = %s AND `account` != %s FOR UPDATE", (key, account))
                    other = cur.fetchone()
                if other is not None:
                    return other[0]
                cur.execute("SELECT `key`, `folded` FROM `nicknames` WHERE `account` = %s FOR UPDATE", (account,))
                old = cur.fetchone()
                if old is not None and old[0] != key and hold_until > now:
                    cur.execute(
                        "INSERT INTO `nick_hold` (`key`, `folded`, `account`, `until`) VALUES (%s, %s, %s, %s) "
                        "ON DUPLICATE KEY UPDATE `folded` = VALUES(`folded`), `account` = VALUES(`account`), `until` = VALUES(`until`)",
                        (old[0], old[1], account, int(hold_until)),
                    )
                cur.execute("DELETE FROM `nick_hold` WHERE `key` = %s AND `account` = %s", (key, account))
                try:
                    if old is not None:
                        cur.execute(
                            "UPDATE `nicknames` SET `nick` = %s, `folded` = %s, `key` = %s, `nick_at` = %s, `tag` = %s "
                            "WHERE `account` = %s",
                            (nick, folded, key, int(nick_at), tag, account),
                        )
                    else:
                        cur.execute(
                            "INSERT INTO `nicknames` (`account`, `nick`, `folded`, `key`, `nick_at`, `tag`) "
                            "VALUES (%s, %s, %s, %s, %s, %s)",
                            (account, nick, folded, key, int(nick_at), tag),
                        )
                    cur.execute("DELETE FROM `login_claim` WHERE `account` = %s OR `key` = %s", (account, key))
                except Exception as exc:
                    if not is_integrity_error(exc):
                        raise
                    conn.rollback()
                    cur.execute("SELECT `folded` FROM `nicknames` WHERE `key` = %s AND `account` != %s", (key, account))
                    conflict = cur.fetchone()
                    if conflict is not None:
                        return conflict[0]
                    raise
            finally:
                cur.close()
        return None

    def login_claim(self, account, key, until):
        if not isinstance(account, str) or not isinstance(key, str):
            raise ValueError("not a claim")
        now = int(self.clock())
        row = self._fetchone("SELECT `key`, `until` FROM `login_claim` WHERE `account` = %s", (account,))
        if row is not None and row[0] == key and row[1] > int(until) - 3600 and row[1] > now:
            return True
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `login_claim` WHERE `until` <= %s", (now,))
                cur.execute("SELECT 1 FROM `login_claim` WHERE `key` = %s AND `account` != %s FOR UPDATE", (key, account))
                if cur.fetchone() is not None:
                    return False
                cur.execute("SELECT 1 FROM `login_claim` WHERE `account` = %s FOR UPDATE", (account,))
                exists = cur.fetchone() is not None
                try:
                    if exists:
                        cur.execute(
                            "UPDATE `login_claim` SET `key` = %s, `until` = %s WHERE `account` = %s",
                            (key, int(until), account),
                        )
                    else:
                        cur.execute(
                            "INSERT INTO `login_claim` (`account`, `key`, `until`) VALUES (%s, %s, %s)",
                            (account, key, int(until)),
                        )
                except Exception as exc:
                    if not is_integrity_error(exc):
                        raise
                    conn.rollback()
                    return False
            finally:
                cur.close()
        return True

    def nick_drop(self, account, note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `nicknames` WHERE `account` = %s", (account,))
                gone = cur.rowcount
                cur.execute("DELETE FROM `nick_hold` WHERE `account` = %s", (account,))
                gone += cur.rowcount
                if gone:
                    self._write_note(cur, note)
            finally:
                cur.close()
        return gone > 0

    # ---- follows -------------------------------------------------------------------------------------

    def follows(self, ref):
        rows = self._fetchall("SELECT `other`, `name` FROM `follows` WHERE `ref` = %s ORDER BY `at`, `seq`", (ref,))
        return [(other, name) for other, name in rows]

    def follow_add(self, ref, other, name, most=100):
        if not (isinstance(ref, str) and isinstance(other, str) and isinstance(name, str)):
            raise ValueError("not a follow")
        with self._social_lock:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("SELECT 1 FROM `follows` WHERE `ref` = %s AND `other` = %s", (ref, other))
                    if cur.fetchone() is not None:
                        cur.execute("UPDATE `follows` SET `name` = %s WHERE `ref` = %s AND `other` = %s", (name, ref, other))
                        return True
                    cur.execute("SELECT COUNT(*) FROM `follows` WHERE `ref` = %s", (ref,))
                    if cur.fetchone()[0] >= int(most):
                        return False
                    cur.execute(
                        "INSERT INTO `follows` (`ref`, `other`, `name`, `at`) VALUES (%s, %s, %s, %s)",
                        (ref, other, name, int(self.clock())),
                    )
                finally:
                    cur.close()
        return True

    def follow_remove(self, ref, other):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `follows` WHERE `ref` = %s AND `other` = %s", (ref, other))
                return cur.rowcount > 0
            finally:
                cur.close()

    def followers(self, other):
        return [r for (r,) in self._fetchall("SELECT `ref` FROM `follows` WHERE `other` = %s ORDER BY `at`, `seq`", (other,))]

    # ---- private messages and reports ----------------------------------------------------------------

    def dm_add(self, frm, to, frm_name, to_name, text, hide=False, keep=300):
        if not (isinstance(frm, str) and isinstance(to, str) and isinstance(frm_name, str) and isinstance(to_name, str) and isinstance(text, str)) or frm == to:
            raise ValueError("not a message")
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `dms` (`at`, `frm`, `tor`, `frm_name`, `to_name`, `text`, `hide`) "
                    "VALUES (%s, %s, %s, %s, %s, %s, %s)",
                    (now, frm, to, frm_name, to_name, text, 1 if hide else 0),
                )
                msg_id = int(cur.lastrowid)
                if hide:
                    cur.execute(
                        "SELECT `id` FROM `dms` WHERE `frm` = %s AND `tor` = %s AND `hide` = 1 "
                        "ORDER BY `id` DESC LIMIT %s OFFSET %s",
                        (frm, to, _MAX_LIMIT, int(keep)),
                    )
                else:
                    cur.execute(
                        "SELECT `id` FROM `dms` WHERE ((`frm` = %s AND `tor` = %s) OR (`frm` = %s AND `tor` = %s)) "
                        "AND `hide` = 0 ORDER BY `id` DESC LIMIT %s OFFSET %s",
                        (frm, to, to, frm, _MAX_LIMIT, int(keep)),
                    )
                extra = [r[0] for r in cur.fetchall()]
                if extra:
                    self._delete_by_ids(cur, "dms", "id", extra)
            finally:
                cur.close()
        return Message(msg_id, now, frm, to, text, frm_name, to_name)

    def dm_thread(self, ref, other, limit=100):
        cut = int(self.clock()) - int(self.dm_days * 86400)
        rows = self._fetchall(
            "SELECT " + _COLUMNS_DM + " FROM `dms` WHERE `at` >= %s AND " + _VISIBLE_DM + " ORDER BY `id` DESC LIMIT %s",
            (cut, ref, other, other, ref, int(limit)),
        )
        return [Message(*r) for r in reversed(rows)]

    def dm_conversations(self, ref, limit=50):
        cut = int(self.clock()) - int(self.dm_days * 86400)
        with self._pool.connection() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "SELECT CASE WHEN `frm` = %s THEN `tor` ELSE `frm` END AS `other`, "
                    "MAX(`id`) AS `last_id`, "
                    "SUM(CASE WHEN `tor` = %s AND `unread` = 1 THEN 1 ELSE 0 END) AS `unread` "
                    "FROM `dms` WHERE `at` >= %s AND ((`frm` = %s AND `gone_frm` = 0) OR (`tor` = %s AND `gone_to` = 0 AND `hide` = 0)) "
                    "GROUP BY `other` ORDER BY `last_id` DESC LIMIT %s",
                    (ref, ref, cut, ref, ref, int(limit)),
                )
                found = cur.fetchall()
                out = []
                for other, last_id, unread in found:
                    cur.execute("SELECT " + _COLUMNS_DM + " FROM `dms` WHERE `id` = %s", (last_id,))
                    row = cur.fetchone()
                    if row is not None:
                        out.append((other, Message(*row), int(unread or 0)))
                return out
            finally:
                cur.close()

    def dm_unread(self, ref, other):
        row = self._fetchone(
            "SELECT COUNT(*) FROM `dms` WHERE `tor` = %s AND `frm` = %s AND `unread` = 1 AND `gone_to` = 0 AND `hide` = 0",
            (ref, other),
        )
        return int(row[0]) if row else 0

    def dm_read(self, ref, other):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "UPDATE `dms` SET `unread` = 0 WHERE `tor` = %s AND `frm` = %s AND `unread` = 1 AND `hide` = 0",
                    (ref, other),
                )
                return cur.rowcount
            finally:
                cur.close()

    def dm_delete(self, ref, other):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `dms` SET `gone_frm` = 1 WHERE `frm` = %s AND `tor` = %s AND `gone_frm` = 0", (ref, other))
                mine = cur.rowcount
                cur.execute(
                    "UPDATE `dms` SET `gone_to` = 1 WHERE `tor` = %s AND `frm` = %s AND `gone_to` = 0 AND `hide` = 0",
                    (ref, other),
                )
                seen = cur.rowcount
                cur.execute("UPDATE `dms` SET `gone_to` = 1 WHERE `tor` = %s AND `frm` = %s AND `hide` = 1", (ref, other))
                cur.execute(
                    "DELETE FROM `dms` WHERE `gone_frm` = 1 AND `gone_to` = 1 "
                    "AND ((`frm` = %s AND `tor` = %s) OR (`frm` = %s AND `tor` = %s))",
                    (ref, other, other, ref),
                )
                return mine + seen
            finally:
                cur.close()

    def dm_get(self, ref, other, message_id):
        row = self._fetchone(
            "SELECT " + _COLUMNS_DM + " FROM `dms` "
            "WHERE `id` = %s AND `frm` = %s AND `tor` = %s AND `gone_to` = 0 AND `hide` = 0 AND `at` >= %s",
            (int(message_id), other, ref, int(self.clock()) - int(self.dm_days * 86400)),
        )
        return Message(*row) if row else None

    def dm_partners(self, ref):
        rows = self._fetchall(
            "SELECT DISTINCT CASE WHEN `frm` = %s THEN `tor` ELSE `frm` END FROM `dms` "
            "WHERE (`frm` = %s AND `gone_frm` = 0) OR (`tor` = %s AND `gone_to` = 0 AND `hide` = 0)",
            (ref, ref, ref),
        )
        return [o for (o,) in rows]

    def dm_usage(self):
        d_row = self._fetchone(
            "SELECT COUNT(*), COALESCE(SUM(LENGTH(`text`) + LENGTH(`frm_name`) + LENGTH(`to_name`) + 96), 0) FROM `dms`"
        )
        r_row = self._fetchone(
            "SELECT COUNT(*), COALESCE(SUM(LENGTH(`copy`) + LENGTH(`reporter_name`) + LENGTH(`reported_name`) + 96), 0) FROM `reports`"
        )
        rows, nbytes = int(d_row[0]), int(d_row[1] or 0)
        reports, more = int(r_row[0]), int(r_row[1] or 0)
        return rows, reports, nbytes + more

    def report_add(self, reporter, reported, reporter_name, reported_name, why, message_id, context=5):
        if why not in REPORT_REASONS or not (isinstance(reporter, str) and isinstance(reported, str) and isinstance(reporter_name, str) and isinstance(reported_name, str)):
            raise ValueError("not a report")
        now = int(self.clock())
        cut = now - int(self.dm_days * 86400)
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "SELECT 1 FROM `dms` WHERE `id` = %s AND `frm` = %s AND `tor` = %s AND `gone_to` = 0 AND `hide` = 0 AND `at` >= %s",
                    (int(message_id), reported, reporter, cut),
                )
                if cur.fetchone() is None:
                    return None
                cur.execute("SELECT `id` FROM `reports` WHERE `reporter` = %s AND `msg` = %s FOR UPDATE", (reporter, int(message_id)))
                old = cur.fetchone()
                if old is not None:
                    return int(old[0])
                cur.execute(
                    "SELECT `at`, `frm`, `text` FROM `dms` WHERE `id` <= %s AND `at` >= %s AND " + _VISIBLE_DM + " ORDER BY `id` DESC LIMIT %s",
                    (int(message_id), cut, reporter, reported, reported, reporter, int(context) + 1),
                )
                rows = cur.fetchall()
                copy = json.dumps(
                    [[at, "r" if frm == reporter else "d", text] for at, frm, text in reversed(rows)],
                    ensure_ascii=False,
                    separators=(",", ":"),
                )
                cur.execute(
                    "INSERT INTO `reports` (`at`, `reporter`, `reported`, `reporter_name`, `reported_name`, `why`, `msg`, `copy`) "
                    "VALUES (%s, %s, %s, %s, %s, %s, %s, %s)",
                    (now, reporter, reported, reporter_name, reported_name, why, int(message_id), copy),
                )
                return int(cur.lastrowid)
            finally:
                cur.close()

    def report_find(self, reporter, message_id):
        row = self._fetchone("SELECT `id` FROM `reports` WHERE `reporter` = %s AND `msg` = %s", (reporter, int(message_id)))
        return int(row[0]) if row else None

    def reports(self, closed=False):
        clause = "" if closed else "WHERE `closed` = 0 "
        rows = self._fetchall(
            "SELECT `id`, `at`, `reporter`, `reported`, `reporter_name`, `reported_name`, `why`, `closed`, `copy` "
            "FROM `reports` " + clause + "ORDER BY `id` DESC"
        )
        return [Report(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], [tuple(m) for m in json.loads(r[8])]) for r in rows]

    def report_close(self, report_id, note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "UPDATE `reports` SET `closed` = %s WHERE `id` = %s AND `closed` = 0",
                    (max(1, int(self.clock())), int(report_id)),
                )
                if cur.rowcount == 0:
                    return False
                self._write_note(cur, note)
                return True
            finally:
                cur.close()

    # ---- AI keys and call log ------------------------------------------------------------------------

    def _drop_ai(self, cur, ref):
        cur.execute("DELETE FROM `ai_keys` WHERE `ref` = %s", (ref,))
        gone = cur.rowcount
        cur.execute("DELETE FROM `ai_log` WHERE `ref` = %s", (ref,))
        return gone

    def ai_key_add(self, account, key_id, name, scope, digest, seconds, live_max, day_max):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id) and scope in AI_SCOPES and isinstance(digest, str) and AI_DIGEST.match(digest) and isinstance(name, str)):
            raise ValueError("not a key")
        ref, now = self._ref(account), int(self.clock())
        ends = now + int(seconds)
        with self._social_lock:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("SELECT COUNT(*) FROM `ai_keys` WHERE `ref` = %s AND `revoked` = 0 AND `ends` > %s", (ref, now))
                    if cur.fetchone()[0] >= live_max:
                        return "live"
                    cur.execute("SELECT COUNT(*) FROM `ai_keys` WHERE `ref` = %s AND `made` > %s", (ref, now - 86400))
                    if cur.fetchone()[0] >= day_max:
                        return "day"
                    cur.execute(
                        "INSERT IGNORE INTO `ai_keys` (`id`, `ref`, `name`, `scope`, `digest`, `made`, `ends`) "
                        "VALUES (%s, %s, %s, %s, %s, %s, %s)",
                        (key_id, ref, name, scope, digest, now, ends),
                    )
                    if cur.rowcount != 1:
                        return "id"
                finally:
                    cur.close()
        return AiKey(key_id, ref, name, scope, digest, now, ends, 0, 0, 0)

    def ai_keys(self, account):
        rows = self._fetchall(
            "SELECT " + _COLUMNS_AI + " FROM `ai_keys` WHERE `ref` = %s AND `revoked` = 0 AND `ends` > %s ORDER BY `made`, `seq`",
            (self._ref(account), int(self.clock())),
        )
        return [AiKey(*r) for r in rows]

    def ai_key(self, key_id):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id)):
            return None
        row = self._fetchone("SELECT " + _COLUMNS_AI + " FROM `ai_keys` WHERE `id` = %s", (key_id,))
        return AiKey(*row) if row else None

    def ai_key_use(self, key_id):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `ai_keys` SET `used` = %s, `calls` = `calls` + 1 WHERE `id` = %s", (int(self.clock()), key_id))
            finally:
                cur.close()

    def _revoke_where(self, clause, args):
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `ai_keys` SET `revoked` = %s WHERE `revoked` = 0 AND `ends` > %s AND " + clause, (max(now, 1), now) + args)
                return cur.rowcount
            finally:
                cur.close()

    def ai_key_revoke(self, account, key_id):
        return bool(self._revoke_where("`ref` = %s AND `id` = %s", (self._ref(account), key_id)))

    def ai_key_revoke_id(self, key_id):
        return bool(self._revoke_where("`id` = %s", (key_id,)))

    def ai_keys_revoke_ref(self, reference):
        return self._revoke_where("`ref` = %s", (reference,))

    def ai_keys_drop(self, account):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                return self._drop_ai(cur, self._ref(account))
            finally:
                cur.close()

    def ai_keys_working(self, limit=1000):
        rows = self._fetchall(
            "SELECT " + _COLUMNS_AI + " FROM `ai_keys` WHERE `revoked` = 0 AND `ends` > %s ORDER BY `used` DESC, `made` DESC LIMIT %s",
            (int(self.clock()), int(limit)),
        )
        return [AiKey(*r) for r in rows]

    def ai_log_add(self, key_id, ref, tool, cells, ok, millis):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id) and isinstance(ref, str) and REFERENCE.match(ref) and isinstance(tool, str) and AI_TOOL.match(tool)):
            raise ValueError("not a row of the calls' log")
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `ai_log` (`at`, `key`, `ref`, `tool`, `cells`, `ok`, `ms`) VALUES (%s, %s, %s, %s, %s, %s, %s)",
                    (int(self.clock()), key_id, ref, tool, int(cells), 1 if ok else 0, int(millis)),
                )
                cur.execute("SELECT `id` FROM `ai_log` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (int(self.ai_log_rows),))
                edge = cur.fetchone()
                if edge is not None:
                    cur.execute("SELECT `id` FROM `ai_log` WHERE `id` <= %s ORDER BY `id` ASC LIMIT %s", (edge[0], TRIM_ROWS))
                    drop_ids = [r[0] for r in cur.fetchall()]
                    if drop_ids:
                        self._delete_by_ids(cur, "ai_log", "id", drop_ids)
            finally:
                cur.close()

    def ai_log_recent(self, limit=100):
        return self._fetchall(
            "SELECT `at`, `key`, `ref`, `tool`, `cells`, `ok`, `ms` FROM `ai_log` ORDER BY `id` DESC LIMIT %s",
            (int(limit),),
        )

    # ---- Owner-only Discord MCP/REST bridge ----------------------------------------------------------

    def discord_bridge_enabled(self):
        row = self._fetchone("SELECT `v` FROM `meta` WHERE `k` = 'discord_bridge_off'")
        return not (row and int(row[0]) == 1)

    def discord_bridge_set_enabled(self, enabled):
        val = 0 if enabled else 1
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `meta` (`k`, `v`) VALUES ('discord_bridge_off', %s) ON DUPLICATE KEY UPDATE `v` = VALUES(`v`)",
                    (val,),
                )
            finally:
                cur.close()

    def discord_bridge_key_add(self, key_id, name, scope, digest, seconds, live_max, day_max):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id) and scope in DISCORD_BRIDGE_SCOPES and isinstance(digest, str) and AI_DIGEST.match(digest) and isinstance(name, str)):
            raise ValueError("not a discord bridge key")
        now = int(self.clock())
        ends = now + int(seconds)
        with self._social_lock:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("SELECT COUNT(*) FROM `discord_bridge_keys` WHERE `revoked` = 0 AND `ends` > %s", (now,))
                    if cur.fetchone()[0] >= live_max:
                        return "live"
                    cur.execute("SELECT COUNT(*) FROM `discord_bridge_keys` WHERE `made` > %s", (now - 86400,))
                    if cur.fetchone()[0] >= day_max:
                        return "day"
                    cur.execute(
                        "INSERT IGNORE INTO `discord_bridge_keys` (`id`, `name`, `scope`, `digest`, `made`, `ends`) VALUES (%s, %s, %s, %s, %s, %s)",
                        (key_id, name, scope, digest, now, ends),
                    )
                    if cur.rowcount != 1:
                        return "id"
                finally:
                    cur.close()
        return DiscordBridgeKey(key_id, name, scope, digest, now, ends, 0, 0, 0)

    def discord_bridge_keys(self):
        rows = self._fetchall(
            "SELECT " + _COLUMNS_DC + " FROM `discord_bridge_keys` WHERE `revoked` = 0 AND `ends` > %s ORDER BY `made`, `seq`",
            (int(self.clock()),),
        )
        return [DiscordBridgeKey(*r) for r in rows]

    def discord_bridge_key(self, key_id):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id)):
            return None
        row = self._fetchone("SELECT " + _COLUMNS_DC + " FROM `discord_bridge_keys` WHERE `id` = %s", (key_id,))
        return DiscordBridgeKey(*row) if row else None

    def discord_bridge_key_use(self, key_id):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `discord_bridge_keys` SET `used` = %s, `calls` = `calls` + 1 WHERE `id` = %s", (int(self.clock()), key_id))
            finally:
                cur.close()

    def discord_bridge_key_revoke(self, key_id):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id)):
            return False
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("UPDATE `discord_bridge_keys` SET `revoked` = %s WHERE `revoked` = 0 AND `ends` > %s AND `id` = %s", (max(now, 1), now, key_id))
                return cur.rowcount > 0
            finally:
                cur.close()

    def discord_bridge_channels(self):
        rows = self._fetchall("SELECT `channel_id`, `label`, `allow_write`, `added` FROM `discord_bridge_channels` ORDER BY `channel_id`")
        return [DiscordBridgeChannel(r[0], r[1], bool(r[2]), int(r[3])) for r in rows]

    def discord_bridge_channel_set(self, channel_id, label, allow_write, max_channels):
        if not (isinstance(channel_id, str) and DISCORD_SNOWFLAKE.match(channel_id) and isinstance(label, str)):
            raise ValueError("not a discord channel")
        now = int(self.clock())
        with self._social_lock:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("SELECT 1 FROM `discord_bridge_channels` WHERE `channel_id` = %s", (channel_id,))
                    exists = cur.fetchone() is not None
                    if not exists:
                        cur.execute("SELECT COUNT(*) FROM `discord_bridge_channels`")
                        if cur.fetchone()[0] >= max_channels:
                            return "limit"
                    cur.execute(
                        "INSERT INTO `discord_bridge_channels` (`channel_id`, `label`, `allow_write`, `added`) VALUES (%s, %s, %s, %s) "
                        "ON DUPLICATE KEY UPDATE `label` = VALUES(`label`), `allow_write` = VALUES(`allow_write`)",
                        (channel_id, label, 1 if allow_write else 0, now),
                    )
                    cur.execute("SELECT `channel_id`, `label`, `allow_write`, `added` FROM `discord_bridge_channels` WHERE `channel_id` = %s", (channel_id,))
                    row = cur.fetchone()
                finally:
                    cur.close()
        return DiscordBridgeChannel(row[0], row[1], bool(row[2]), int(row[3]))

    def discord_bridge_channel_remove(self, channel_id):
        if not (isinstance(channel_id, str) and DISCORD_SNOWFLAKE.match(channel_id)):
            return False
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `discord_bridge_channels` WHERE `channel_id` = %s", (channel_id,))
                return cur.rowcount > 0
            finally:
                cur.close()

    def discord_bridge_log_add(
        self,
        key_id,
        tool,
        channel_id,
        ok,
        millis,
        key_name="",
        channel_name="",
        thread_id="",
        thread_name="",
        message_id="",
        status="",
        summary="",
    ):
        if not (isinstance(key_id, str) and AI_KEY_ID.match(key_id) and isinstance(tool, str) and AI_TOOL.match(tool)):
            raise ValueError("not a discord bridge log row")
        ch = channel_id if isinstance(channel_id, str) and DISCORD_SNOWFLAKE.match(channel_id) else ""
        th = thread_id if isinstance(thread_id, str) and DISCORD_SNOWFLAKE.match(thread_id) else ""
        msg = message_id if isinstance(message_id, str) and DISCORD_SNOWFLAKE.match(message_id) else ""
        ok_int = 1 if ok else 0
        st = status if isinstance(status, str) and DISCORD_BRIDGE_LOG_STATUS.match(status) else ("ok" if ok_int else "error")
        kname = clean_discord_log_text(key_name, DISCORD_BRIDGE_LOG_NAME_MAX)
        cname = clean_discord_log_text(channel_name, DISCORD_BRIDGE_LOG_NAME_MAX)
        tname = clean_discord_log_text(thread_name, DISCORD_BRIDGE_LOG_NAME_MAX)
        summ = clean_discord_log_text(summary, DISCORD_BRIDGE_LOG_SUMMARY_MAX)
        ms = max(0, int(millis))
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `discord_bridge_log` "
                    "(`at`, `key_id`, `tool`, `channel_id`, `ok`, `ms`, `key_name`, `channel_name`, `thread_id`, `thread_name`, `message_id`, `status`, `summary`) "
                    "VALUES (%s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s)",
                    (int(self.clock()), key_id, tool, ch, ok_int, ms, kname, cname, th, tname, msg, st, summ),
                )
                cur.execute("SELECT `id` FROM `discord_bridge_log` ORDER BY `id` DESC LIMIT 1 OFFSET %s", (int(Limits.discord_bridge_log_rows),))
                edge = cur.fetchone()
                if edge is not None:
                    cur.execute("SELECT `id` FROM `discord_bridge_log` WHERE `id` <= %s ORDER BY `id` ASC LIMIT %s", (edge[0], TRIM_ROWS))
                    drop_ids = [r[0] for r in cur.fetchall()]
                    if drop_ids:
                        self._delete_by_ids(cur, "discord_bridge_log", "id", drop_ids)
            finally:
                cur.close()

    def discord_bridge_log_recent(self, limit=50):
        return self._fetchall(
            "SELECT `at`, `key_id`, `tool`, `channel_id`, `ok`, `ms` FROM `discord_bridge_log` ORDER BY `id` DESC LIMIT %s",
            (int(limit),),
        )

    def discord_bridge_log_query(
        self,
        limit=50,
        offset=0,
        tool="",
        status="",
        channel="",
        key_id="",
        since=0,
        until=0,
        search="",
    ):
        lim = max(1, min(100, int(limit)))
        off = max(0, int(offset))
        key_expr = "CASE WHEN l.`key_name` != '' THEN l.`key_name` ELSE COALESCE(k.`name`, '') END"
        status_expr = "CASE WHEN l.`status` != '' THEN l.`status` WHEN l.`ok` = 1 THEN 'ok' ELSE 'error' END"
        clauses = []
        params = []
        if isinstance(tool, str) and tool:
            clauses.append("l.`tool` = %s")
            params.append(tool)
        if isinstance(status, str) and status:
            if status == "ok":
                clauses.append("l.`ok` = 1")
            elif status == "error":
                clauses.append("l.`ok` = 0")
            else:
                clauses.append("(%s) = %%s" % status_expr)
                params.append(status)
        if isinstance(key_id, str) and key_id:
            clauses.append("l.`key_id` = %s")
            params.append(key_id)
        if isinstance(channel, str) and channel.strip():
            ch_q = channel.strip()
            pat = "%" + escape_sql_like(ch_q.lower()) + "%"
            clauses.append("(l.`channel_id` = %s OR l.`thread_id` = %s OR LOWER(l.`channel_name`) LIKE %s ESCAPE '!' OR LOWER(l.`thread_name`) LIKE %s ESCAPE '!')")
            params.extend((ch_q, ch_q, pat, pat))
        if since and int(since) > 0:
            clauses.append("l.`at` >= %s")
            params.append(int(since))
        if until and int(until) > 0:
            clauses.append("l.`at` <= %s")
            params.append(int(until))
        if isinstance(search, str) and search.strip():
            pat = "%" + escape_sql_like(search.strip().lower()) + "%"
            clauses.append(
                "(LOWER(%s) LIKE %%s ESCAPE '!' OR LOWER(l.`key_id`) LIKE %%s ESCAPE '!' OR LOWER(l.`tool`) LIKE %%s ESCAPE '!' "
                "OR LOWER(l.`channel_id`) LIKE %%s ESCAPE '!' OR LOWER(l.`channel_name`) LIKE %%s ESCAPE '!' "
                "OR LOWER(l.`thread_id`) LIKE %%s ESCAPE '!' OR LOWER(l.`thread_name`) LIKE %%s ESCAPE '!' "
                "OR LOWER(l.`message_id`) LIKE %%s ESCAPE '!' OR LOWER(%s) LIKE %%s ESCAPE '!' OR LOWER(l.`summary`) LIKE %%s ESCAPE '!')"
                % (key_expr, status_expr)
            )
            params.extend((pat,) * 10)
        where = (" WHERE " + " AND ".join(clauses)) if clauses else ""
        base_from = " FROM `discord_bridge_log` l LEFT JOIN `discord_bridge_keys` k ON k.`id` = l.`key_id`" + where
        total_row = self._fetchone("SELECT COUNT(*)" + base_from, tuple(params))
        total = int(total_row[0]) if total_row else 0
        rows = self._fetchall(
            "SELECT l.`id`, l.`at`, l.`key_id`, %s, l.`tool`, l.`channel_id`, l.`channel_name`, l.`thread_id`, l.`thread_name`, l.`message_id`, l.`ok`, %s, l.`summary`, l.`ms`"
            % (key_expr, status_expr)
            + base_from
            + " ORDER BY l.`id` DESC LIMIT %s OFFSET %s",
            tuple(params) + (lim, off),
        )
        entries = [
            DiscordBridgeLogEntry(
                int(r[0]), int(r[1]), r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], bool(r[10]), r[11], r[12], int(r[13])
            )
            for r in rows
        ]
        return entries, total

    def discord_bridge_log_tools(self):
        return [r[0] for r in self._fetchall("SELECT DISTINCT `tool` FROM `discord_bridge_log` ORDER BY `tool`")]

    # ---- reactions -----------------------------------------------------------------------------------

    def _drop_orphan_reactions(self, cur):
        cur.execute(
            "SELECT DISTINCT r.`line_id` FROM `reactions` r LEFT JOIN `lines` l ON l.`id` = r.`line_id` AND l.`deleted` = 0 "
            "WHERE l.`id` IS NULL"
        )
        drop_ids = [r[0] for r in cur.fetchall()]
        if drop_ids:
            return self._delete_by_ids(cur, "reactions", "line_id", drop_ids)
        return 0

    @staticmethod
    def _grouped_reactions_cur(cur, line_id):
        cur.execute("SELECT `emoji`, `name` FROM `reactions` WHERE `line_id` = %s ORDER BY `at`, `ref`", (line_id,))
        out = {}
        for emoji, name in cur.fetchall():
            out.setdefault(emoji, []).append(name)
        return out

    def reaction_toggle(self, line_id, ref, name, emoji, max_emojis=20):
        if type(line_id) is not int or line_id <= 0 or not (isinstance(ref, str) and REFERENCE.match(ref)) or not (isinstance(name, str) and 1 <= len(name) <= 128) or not (isinstance(emoji, str) and 1 <= len(emoji) <= 32):
            raise ValueError("not a reaction")
        now = int(self.clock())
        with self._social_lock:
            with self._pool.transaction() as conn:
                cur = conn.cursor()
                try:
                    cur.execute("SELECT 1 FROM `lines` WHERE `id` = %s AND `deleted` = 0", (line_id,))
                    if cur.fetchone() is None:
                        return "gone", {}
                    cur.execute("DELETE FROM `reactions` WHERE `line_id` = %s AND `emoji` = %s AND `ref` = %s", (line_id, emoji, ref))
                    if cur.rowcount:
                        return "removed", self._grouped_reactions_cur(cur, line_id)
                    cur.execute("SELECT 1 FROM `reactions` WHERE `line_id` = %s AND `emoji` = %s LIMIT 1", (line_id, emoji))
                    if cur.fetchone() is None:
                        cur.execute("SELECT COUNT(DISTINCT `emoji`) FROM `reactions` WHERE `line_id` = %s", (line_id,))
                        if int(cur.fetchone()[0]) >= int(max_emojis):
                            return "full", self._grouped_reactions_cur(cur, line_id)
                    cur.execute(
                        "INSERT INTO `reactions` (`line_id`, `emoji`, `ref`, `name`, `at`) VALUES (%s, %s, %s, %s, %s)",
                        (line_id, emoji, ref, name, now),
                    )
                    return "added", self._grouped_reactions_cur(cur, line_id)
                finally:
                    cur.close()

    def reactions_for_lines(self, line_ids):
        ids = [int(i) for i in line_ids if type(i) is int and i > 0]
        if not ids:
            return {}
        out = {}
        for start in range(0, len(ids), 200):
            batch = ids[start:start + 200]
            placeholders = ", ".join(["%s"] * len(batch))
            rows = self._fetchall(
                "SELECT `line_id`, `emoji`, `name` FROM `reactions` WHERE `line_id` IN (%s) ORDER BY `line_id`, `at`, `ref`" % placeholders,
                tuple(batch),
            )
            for lid, emoji, name in rows:
                out.setdefault(int(lid), {}).setdefault(emoji, []).append(name)
        return out

    # ---- pinned announcement -------------------------------------------------------------------------

    def pinned_get(self):
        row = self._fetchone("SELECT `text`, `by_name`, `at` FROM `pins` WHERE `k` = %s", ("lobby",))
        return {"text": row[0], "by": row[1], "at": int(row[2])} if row else None

    def pinned_set(self, text, by_name, by_ref, note=None):
        if not (isinstance(text, str) and 1 <= len(text) <= 280 and isinstance(by_name, str) and 1 <= len(by_name) <= 128 and isinstance(by_ref, str) and REFERENCE.match(by_ref)):
            raise ValueError("not a pin")
        now = int(self.clock())
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute(
                    "INSERT INTO `pins` (`k`, `text`, `by_name`, `by_ref`, `at`) VALUES (%s, %s, %s, %s, %s) "
                    "ON DUPLICATE KEY UPDATE `text` = VALUES(`text`), `by_name` = VALUES(`by_name`), `by_ref` = VALUES(`by_ref`), `at` = VALUES(`at`)",
                    ("lobby", text, by_name, by_ref, now),
                )
                self._write_note(cur, note)
            finally:
                cur.close()
        return {"text": text, "by": by_name, "at": now}

    def pinned_clear(self, note=None):
        with self._pool.transaction() as conn:
            cur = conn.cursor()
            try:
                cur.execute("DELETE FROM `pins` WHERE `k` = %s", ("lobby",))
                done = cur.rowcount == 1
                if done:
                    self._write_note(cur, note)
                return done
            finally:
                cur.close()
