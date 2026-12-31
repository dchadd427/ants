"""Shared account transactions. Legacy Discord accounts keep their original numeric ID."""
import contextlib
import json
import secrets
import sqlite3

from .base import SHOW_BLOCKED, StoreError
from .mariadb_conn import is_db_error, translate_db_error
from .. import nickrules
from ..pseudo import reference

MERGE_TTL_SECONDS = 1800


def local(account):
    # Outside the unsigned 64-bit Discord snowflake range, still fits ACCOUNT_ID.
    return len(account) == 20 and account.startswith("9")


@contextlib.contextmanager
def transaction(store):
    try:
        with _transaction(store) as query:
            yield query
    except sqlite3.Error:
        raise StoreError("account transaction failed") from None
    except StoreError:
        raise
    except Exception as exc:
        if is_db_error(exc):
            raise translate_db_error(exc) from None
        raise


@contextlib.contextmanager
def _transaction(store):
    maria = hasattr(store, "_pool")
    with (store._pool.transaction() if maria else store.transaction()) as conn:
        with contextlib.closing((conn if maria else store.db).cursor()) as cursor:
            def query(sql, *args):
                if maria:
                    sql = sql.replace("?", "%s")
                    if sql.startswith("SELECT"):
                        sql += " FOR UPDATE"
                cursor.execute(sql, args)
                return cursor
            yield query


def _discord_id(q, account):
    row = q("SELECT discord_id FROM discord_links WHERE account=?", account).fetchone()
    if row:
        return row[0]
    # A legacy Discord account predates explicit links. Remember when its
    # implicit link was removed, even if a different Discord is linked later.
    if local(account) or q("SELECT 1 FROM discord_unlinked WHERE account=?", account).fetchone():
        return None
    return account


def _has_discord(q, account):
    return _discord_id(q, account) is not None


def _existing_tables(store):
    if hasattr(store, "_pool"):
        with store._pool.transaction() as conn:
            with contextlib.closing(conn.cursor()) as cur:
                cur.execute("SHOW TABLES")
                return {str(r[0]).lower() for r in cur.fetchall()}
    return {
        str(r[0]).lower()
        for r in store.db.execute("SELECT name FROM sqlite_master WHERE type='table'").fetchall()
    }


def _has_table(store, name):
    return name.lower() in _existing_tables(store)


def _has_column(store, table, column):
    if hasattr(store, "_pool"):
        with store._pool.transaction() as conn:
            with contextlib.closing(conn.cursor()) as cur:
                cur.execute(f"SHOW COLUMNS FROM `{table}`")
                return column.lower() in {str(r[0]).lower() for r in cur.fetchall()}
    return any(
        str(r[1]).lower() == column.lower()
        for r in store.db.execute(f"PRAGMA table_info(`{table}`)").fetchall()
    )


def _parse_challenge_splits(raw):
    if not raw or not isinstance(raw, str):
        return {}
    try:
        parsed = json.loads(raw)
    except (ValueError, TypeError):
        return {}
    if not isinstance(parsed, dict):
        return {}
    out = {}
    for key, vals in parsed.items():
        if isinstance(vals, list) and len(vals) == 4 and all(isinstance(v, int) and not isinstance(v, bool) for v in vals):
            out[key] = vals
    return out


def _merge_challenge_tuple(t_vals, s_vals):
    tr, tw, tl, ts = t_vals
    sr, sw, sl, ss = s_vals
    wins = tw + sw
    losses = tl + sl
    rating = max(100, 1200 + (tr - 1200) + (sr - 1200))
    streak = min(wins, max(ts, ss)) if wins > 0 else 0
    return rating, wins, losses, streak


def _merge_challenge_players(q, target, source, keep, has_nicks, has_splits):
    cols = "`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`"
    if has_splits:
        cols += ",`splits_json`"
    t_cp = q(f"SELECT {cols} FROM `challenge_players` WHERE `account`=?", target).fetchone()
    s_cp = q(f"SELECT {cols} FROM `challenge_players` WHERE `account`=?", source).fetchone()
    if t_cp is None and s_cp is None:
        return
    t_nick = q("SELECT `nick`,`tag` FROM `nicknames` WHERE `account`=?", target).fetchone() if has_nicks else None
    if t_nick is not None:
        merged_name = nickrules.shown(t_nick[0], t_nick[1] or "")
    elif keep == "source" and s_cp is not None:
        merged_name = s_cp[0]
    elif t_cp is not None:
        merged_name = t_cp[0]
    else:
        merged_name = s_cp[0]

    if t_cp is not None and s_cp is not None:
        rating, wins, losses, streak = _merge_challenge_tuple(t_cp[1:5], s_cp[1:5])
        q("DELETE FROM `challenge_players` WHERE `account`=? OR `account`=?", source, target)
        if has_splits:
            t_splits = _parse_challenge_splits(t_cp[5])
            s_splits = _parse_challenge_splits(s_cp[5])
            combined = {}
            for key in sorted(set(t_splits) | set(s_splits)):
                if key in t_splits and key in s_splits:
                    combined[key] = list(_merge_challenge_tuple(t_splits[key], s_splits[key]))
                else:
                    combined[key] = list(t_splits.get(key) or s_splits[key])
            encoded = json.dumps(combined, separators=(",", ":"), sort_keys=True) if combined else "{}"
            q("INSERT INTO `challenge_players` (`account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`,`splits_json`) "
              "VALUES (?,?,?,?,?,?,?)", target, merged_name, rating, wins, losses, streak, encoded)
        else:
            q("INSERT INTO `challenge_players` (`account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`) "
              "VALUES (?,?,?,?,?,?)", target, merged_name, rating, wins, losses, streak)
    elif s_cp is not None:
        q("DELETE FROM `challenge_players` WHERE `account`=?", source)
        if has_splits:
            q("INSERT INTO `challenge_players` (`account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`,`splits_json`) "
              "VALUES (?,?,?,?,?,?,?)", target, merged_name, s_cp[1], s_cp[2], s_cp[3], s_cp[4], s_cp[5])
        else:
            q("INSERT INTO `challenge_players` (`account`,`name`,`bot_challenge_rating`,`wins`,`losses`,`streak`) "
              "VALUES (?,?,?,?,?,?)", target, merged_name, s_cp[1], s_cp[2], s_cp[3], s_cp[4])
    elif t_cp[0] != merged_name:
        q("UPDATE `challenge_players` SET `name`=? WHERE `account`=?", merged_name, target)


def _restricted(q, account):
    return (q("SELECT 1 FROM bans WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM mutes WHERE account=?", account).fetchone())


def _restricted_now(q, now, account):
    return (q("SELECT 1 FROM bans WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM mutes WHERE account=? AND until>?", account, now).fetchone())


def _in_use(q, account, has_merge=False):
    return (_restricted(q, account)
            or q("SELECT 1 FROM profiles WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM sessions WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM email_accounts WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM discord_links WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM discord_unlinked WHERE account=?", account).fetchone()
            or (has_merge and q("SELECT 1 FROM account_merge_tokens WHERE target_account=? OR source_account=?",
                                account, account).fetchone()))


def _fresh_account(q, has_merge=False):
    while True:
        account = "9%019d" % secrets.randbelow(10**19)
        if not _in_use(q, account, has_merge=has_merge):
            return account


def discord_account(store, discord_id, link_session=None):
    has_merge = _has_table(store, "account_merge_tokens")
    with transaction(store) as q:
        row = q("SELECT account FROM discord_links WHERE discord_id=?", discord_id).fetchone()
        if row:
            return row[0] if link_session is None else None
        removed = q("SELECT account FROM discord_unlinked WHERE discord_id=?", discord_id).fetchone()
        if link_session is not None:
            session = q("SELECT account FROM sessions WHERE id=? AND expires>? AND kind='web'",
                        link_session, int(store.clock())).fetchone()
            if not session or _has_discord(q, session[0]):
                return None
            account = session[0]
            if discord_id == account:
                if not removed or removed[0] != account:
                    return None
                q("DELETE FROM discord_unlinked WHERE discord_id=?", discord_id)
            elif removed or _in_use(q, discord_id, has_merge=has_merge):
                return None
        elif removed:
            if _restricted(q, discord_id):
                return None
            account = _fresh_account(q, has_merge=has_merge)
        else:
            account = discord_id
        q("INSERT INTO discord_links (discord_id,account) VALUES (?,?)", discord_id, account)
        if has_merge:
            q("DELETE FROM account_merge_tokens WHERE target_account=? OR source_account=?", account, account)
        return account


def discord_id(store, account):
    with transaction(store) as q:
        return _discord_id(q, account)


def created(store, account):
    with transaction(store) as q:
        row = q("SELECT created FROM email_accounts WHERE account=?", account).fetchone()
        return row[0] if row else None


def _email_address(q, account):
    row = q("SELECT email FROM email_accounts WHERE account=? AND email_verified_at IS NOT NULL", account).fetchone()
    return row[0] if row else None


def methods(store, account):
    with transaction(store) as q:
        return {"email": _email_address(q, account) is not None, "discord": _has_discord(q, account)}


def email_address(store, account):
    with transaction(store) as q:
        return _email_address(q, account)


def password_of(store, account):
    with transaction(store) as q:
        row = q("SELECT password_hash FROM email_accounts WHERE account=? AND email_verified_at IS NOT NULL",
                account).fetchone()
        return row[0] if row else None


def unlink_email(store, account):
    has_merge = _has_table(store, "account_merge_tokens")
    with transaction(store) as q:
        if not _email_address(q, account):
            return "not_linked"
        if not _has_discord(q, account):
            return "last_method"
        q("DELETE FROM email_accounts WHERE account=?", account)
        q("DELETE FROM email_tokens WHERE account=?", account)
        if has_merge:
            q("DELETE FROM account_merge_tokens WHERE target_account=? OR source_account=?", account, account)
        return "ok"


def unlink_discord(store, account):
    tables = _existing_tables(store)
    has_merge = "account_merge_tokens" in tables
    has_login_claim = "login_claim" in tables
    with transaction(store) as q:
        # Lock the verified email first in both unlink operations.
        email = _email_address(q, account)
        if not _has_discord(q, account):
            return "not_linked"
        if not email:
            return "last_method"
        q("DELETE FROM discord_links WHERE account=?", account)
        if not local(account):
            q("DELETE FROM discord_unlinked WHERE discord_id=?", account)
            q("INSERT INTO discord_unlinked (discord_id,account) VALUES (?,?)", account, account)
        if has_login_claim:
            # Release any Discord-derived login-name claim so re-logging in with Discord does not fall back to raw username.
            q("DELETE FROM `login_claim` WHERE `account`=?", account)
        if has_merge:
            q("DELETE FROM account_merge_tokens WHERE target_account=? OR source_account=?", account, account)
        return "ok"


def credentials(store, email):
    with transaction(store) as q:
        return q("SELECT account,password_hash FROM email_accounts WHERE email=? AND email_verified_at IS NOT NULL",
                 email).fetchone()


def _issue(q, now, purpose, email, password_hash, digest, session, has_merge=False):
    q("DELETE FROM email_tokens WHERE expires<=?", now)
    q("DELETE FROM email_accounts WHERE email_verified_at IS NULL AND created<=?", now - 86400)
    if has_merge:
        q("DELETE FROM account_merge_tokens WHERE expires<=?", now)
    if purpose == "reset":
        row = q("SELECT account FROM email_accounts WHERE email=? AND email_verified_at IS NOT NULL", email).fetchone()
        if not row:
            return "missing"
        account = row[0]
    else:
        if session:
            row = q("SELECT account FROM sessions WHERE id=? AND expires>? AND kind='web'", session, now).fetchone()
            if not row:
                return "no_session"
            account = row[0]
        else:
            account = _fresh_account(q, has_merge=has_merge)
        rows = q("SELECT account,email_verified_at FROM email_accounts WHERE email=? OR account=?",
                 email, account).fetchall()
        if rows:
            if any(r[0] == account for r in rows):
                return "self_exists"
            verified_others = [r[0] for r in rows if r[0] != account and r[1] is not None]
            if session and verified_others:
                source = verified_others[0]
                if _restricted_now(q, now, account) or _restricted_now(q, now, source):
                    return "restricted"
                if has_merge and _has_discord(q, account) and not _has_discord(q, source):
                    q("DELETE FROM account_merge_tokens WHERE target_account=?", account)
                    q("INSERT INTO account_merge_tokens (digest,target_account,source_account,email,expires) "
                      "VALUES (?,?,?,?,?)", digest, account, source, email, now + MERGE_TTL_SECONDS)
                    return "merge_issued"
                return "email_conflict"
            return "exists"
        q("INSERT INTO email_accounts (account,email,password_hash,created) VALUES (?,?,?,?)",
          account, email, password_hash, now)
    q("DELETE FROM email_tokens WHERE account=? AND purpose=?", account, purpose)
    q("INSERT INTO email_tokens (digest,account,purpose,expires) VALUES (?,?,?,?)",
      digest, account, purpose, now + (1800 if purpose == "reset" else 86400))
    return "issued"


def issue_status(store, purpose, email, password_hash, digest, session):
    has_merge = _has_table(store, "account_merge_tokens")
    with transaction(store) as q:
        return _issue(q, int(store.clock()), purpose, email, password_hash, digest, session, has_merge=has_merge)


def issue(store, purpose, email, password_hash, digest, session):
    return issue_status(store, purpose, email, password_hash, digest, session) == "issued"


def cancel(store, digest):
    with transaction(store) as q:
        q("DELETE FROM email_accounts WHERE email_verified_at IS NULL AND account IN "
          "(SELECT account FROM email_tokens WHERE digest=?)", digest)
        q("DELETE FROM email_tokens WHERE digest=?", digest)


def cancel_merge(store, digest):
    if not _has_table(store, "account_merge_tokens"):
        return
    with transaction(store) as q:
        q("DELETE FROM account_merge_tokens WHERE digest=?", digest)


def _merge_check(q, now, digest, caller_account):
    q("DELETE FROM account_merge_tokens WHERE expires<=?", now)
    row = q("SELECT target_account,source_account,email,expires FROM account_merge_tokens "
            "WHERE digest=? AND expires>?", digest, now).fetchone()
    if not row:
        return "token", None
    target, source, email, expires = row
    if target != caller_account:
        return "wrong_account", None
    if _restricted_now(q, now, target) or _restricted_now(q, now, source):
        return "restricted", None
    if q("SELECT 1 FROM email_accounts WHERE account=?", target).fetchone():
        return "token", None
    if not _has_discord(q, target) or _has_discord(q, source):
        return "token", None
    cred = q("SELECT email,password_hash,created,email_verified_at FROM email_accounts "
             "WHERE account=? AND email=? AND email_verified_at IS NOT NULL", source, email).fetchone()
    if not cred:
        return "token", None
    return "ok", (target, source, email, expires, cred)


def preview_merge(store, digest, caller_account):
    if not _has_table(store, "account_merge_tokens"):
        return "token", None
    has_nicks = _has_table(store, "nicknames")
    now = int(store.clock())
    with transaction(store) as q:
        status, info = _merge_check(q, now, digest, caller_account)
        if status != "ok":
            return status, None
        target, source, email, expires, _ = info
        t_prof = q("SELECT username,display,pick FROM profiles WHERE account=?", target).fetchone()
        s_prof = q("SELECT username,display,pick FROM profiles WHERE account=?", source).fetchone()
        t_nick = q("SELECT nick,tag FROM nicknames WHERE account=?", target).fetchone() if has_nicks else None
        s_nick = q("SELECT nick,tag FROM nicknames WHERE account=?", source).fetchone() if has_nicks else None
        return "ok", {
            "target": target,
            "source": source,
            "email": email,
            "expires_in": max(0, int(expires) - now),
            "target_profile": t_prof,
            "source_profile": s_prof,
            "target_nick": t_nick,
            "source_nick": s_nick,
        }


def _merge_pair_table(q, table, src_ref, tgt_ref):
    q(f"DELETE FROM `{table}` WHERE (`ref`=? AND `other`=?) OR (`ref`=? AND `other`=?)",
      src_ref, tgt_ref, tgt_ref, src_ref)
    existing_out = {r[0] for r in q(f"SELECT `other` FROM `{table}` WHERE `ref`=?", tgt_ref).fetchall()}
    for other, name, at in q(f"SELECT `other`,`name`,`at` FROM `{table}` WHERE `ref`=?", src_ref).fetchall():
        if other not in existing_out:
            q(f"INSERT INTO `{table}` (`ref`,`other`,`name`,`at`) VALUES (?,?,?,?)", tgt_ref, other, name, at)
    q(f"DELETE FROM `{table}` WHERE `ref`=?", src_ref)
    existing_in = {r[0] for r in q(f"SELECT `ref` FROM `{table}` WHERE `other`=?", tgt_ref).fetchall()}
    for ref, name, at in q(f"SELECT `ref`,`name`,`at` FROM `{table}` WHERE `other`=?", src_ref).fetchall():
        if ref not in existing_in:
            q(f"INSERT INTO `{table}` (`ref`,`other`,`name`,`at`) VALUES (?,?,?,?)", ref, tgt_ref, name, at)
    q(f"DELETE FROM `{table}` WHERE `other`=?", src_ref)


def confirm_merge(store, digest, caller_account, keep="target"):
    if keep not in ("target", "source"):
        return "invalid", None
    if not _has_table(store, "account_merge_tokens"):
        return "token", None
    # Read the pseudonymous reference secret and table metadata before opening the transaction to avoid pool re-entry.
    secret = store.secret()
    tables = _existing_tables(store)
    has_nicks = "nicknames" in tables
    has_nick_hold = "nick_hold" in tables
    has_login_claim = "login_claim" in tables
    has_settings = "user_settings" in tables
    has_active = "active_matches" in tables
    has_follows = "follows" in tables
    has_ignores = "ignores" in tables
    has_dms = "dms" in tables
    has_alerts = "alerts" in tables
    has_reactions = "reactions" in tables
    has_ai_keys = "ai_keys" in tables
    has_ai_log = "ai_log" in tables
    has_reports = "reports" in tables
    has_pins = "pins" in tables
    has_challenge_names = "challenge_names" in tables
    has_challenge_players = "challenge_players" in tables
    has_challenge_splits = has_challenge_players and _has_column(store, "challenge_players", "splits_json")
    now = int(store.clock())

    with transaction(store) as q:
        status, info = _merge_check(q, now, digest, caller_account)
        if status != "ok":
            return status, None
        target, source, email, _, cred = info
        src_ref = reference(secret, source)
        tgt_ref = reference(secret, target)

        # Consume merge tokens and re-bind verified email credentials onto surviving target account.
        q("DELETE FROM account_merge_tokens WHERE target_account=? OR source_account=? "
          "OR target_account=? OR source_account=?", target, target, source, source)
        q("DELETE FROM email_accounts WHERE account=?", source)
        q("INSERT INTO email_accounts (account,email,password_hash,created,email_verified_at) VALUES (?,?,?,?,?)",
          target, cred[0], cred[1], cred[2], cred[3])
        q("DELETE FROM email_tokens WHERE account=?", source)
        q("DELETE FROM discord_unlinked WHERE account=?", source)
        q("DELETE FROM sessions WHERE account=?", source)

        chosen_nick = None
        if keep == "source":
            s_nick = (q("SELECT `nick`,`folded`,`key`,`nick_at`,`tag`,`tag_at` FROM `nicknames` WHERE `account`=?",
                        source).fetchone() if has_nicks else None)
            s_prof = q("SELECT `username`,`display`,`pick`,`updated` FROM `profiles` WHERE `account`=?",
                       source).fetchone()
            if s_nick is not None:
                q("DELETE FROM `nicknames` WHERE `account`=?", target)
                q("DELETE FROM `nicknames` WHERE `account`=?", source)
                q("INSERT INTO `nicknames` (`account`,`nick`,`folded`,`key`,`nick_at`,`tag`,`tag_at`) "
                  "VALUES (?,?,?,?,?,?,?)", target, *s_nick)
                chosen_nick = s_nick[0]
                if has_nick_hold:
                    q("UPDATE `nick_hold` SET `account`=? WHERE `account`=?", target, source)
                if has_login_claim:
                    q("DELETE FROM `login_claim` WHERE `account`=? OR `account`=?", target, source)
            elif s_prof is not None:
                if has_nicks:
                    q("DELETE FROM `nicknames` WHERE `account`=?", target)
                if has_login_claim:
                    q("DELETE FROM `login_claim` WHERE `account`=? OR `account`=?", target, source)
                q("DELETE FROM `profiles` WHERE `account`=?", target)
                q("INSERT INTO `profiles` (`account`,`username`,`display`,`pick`,`updated`) VALUES (?,?,?,?,?)",
                  target, *s_prof)
        q("DELETE FROM `profiles` WHERE `account`=?", source)
        if has_nicks:
            q("DELETE FROM `nicknames` WHERE `account`=?", source)
        if has_nick_hold:
            q("DELETE FROM `nick_hold` WHERE `account`=?", source)
        if has_login_claim:
            # Clear both accounts' login claims so target immediately re-claims its preferred display name instead of a stale fallback.
            q("DELETE FROM `login_claim` WHERE `account`=? OR `account`=?", target, source)
        if has_challenge_names:
            q("UPDATE `challenge_names` SET `account`=? WHERE `account`=?", target, source)
        if has_challenge_players:
            _merge_challenge_players(q, target, source, keep, has_nicks, has_challenge_splits)

        # Transfer non-conflicting settings, active matches, chat history, social links, and restrictions.
        if has_settings:
            s_set = q("SELECT `data`,`updated` FROM `user_settings` WHERE `account`=?", source).fetchone()
            if s_set and not q("SELECT 1 FROM `user_settings` WHERE `account`=?", target).fetchone():
                q("INSERT INTO `user_settings` (`account`,`data`,`updated`) VALUES (?,?,?)", target, s_set[0], s_set[1])
            q("DELETE FROM `user_settings` WHERE `account`=?", source)
        if has_active:
            s_act = q("SELECT `room`,`seat`,`seat_key`,`server`,`map`,`updated`,`expires` "
                      "FROM `active_matches` WHERE `account`=?", source).fetchone()
            if s_act and not q("SELECT 1 FROM `active_matches` WHERE `account`=?", target).fetchone():
                q("INSERT INTO `active_matches` (`account`,`room`,`seat`,`seat_key`,`server`,`map`,`updated`,`expires`) "
                  "VALUES (?,?,?,?,?,?,?,?)", target, *s_act)
            q("DELETE FROM `active_matches` WHERE `account`=?", source)

        q("UPDATE `lines` SET `account`=? WHERE `account`=?", target, source)
        q("UPDATE `images` SET `ref`=? WHERE `ref`=?", tgt_ref, src_ref)

        # Carry over moderation restrictions (noimages / blocked picture) so merging never strips sanctions.
        s_noimg = q("SELECT `at`,`by` FROM `noimages` WHERE `ref`=?", src_ref).fetchone()
        if s_noimg and not q("SELECT 1 FROM `noimages` WHERE `ref`=?", tgt_ref).fetchone():
            q("INSERT INTO `noimages` (`ref`,`at`,`by`) VALUES (?,?,?)", tgt_ref, s_noimg[0], s_noimg[1])
        q("DELETE FROM `noimages` WHERE `ref`=?", src_ref)

        s_pic = q("SELECT `show`,`at` FROM `pictures` WHERE `ref`=?", src_ref).fetchone()
        if s_pic and s_pic[0] == SHOW_BLOCKED:
            if not q("SELECT 1 FROM `pictures` WHERE `ref`=?", tgt_ref).fetchone():
                q("INSERT INTO `pictures` (`ref`,`show`,`name`,`png`,`until`,`at`) VALUES (?,?,NULL,NULL,0,?)",
                  tgt_ref, SHOW_BLOCKED, s_pic[1])
            else:
                q("UPDATE `pictures` SET `show`=?,`name`=NULL,`png`=NULL,`until`=0 WHERE `ref`=?",
                  SHOW_BLOCKED, tgt_ref)
        q("DELETE FROM `pictures` WHERE `ref`=?", src_ref)

        if has_follows:
            _merge_pair_table(q, "follows", src_ref, tgt_ref)
        if has_ignores:
            _merge_pair_table(q, "ignores", src_ref, tgt_ref)
        if has_dms:
            q("UPDATE `dms` SET `frm`=? WHERE `frm`=?", tgt_ref, src_ref)
            q("UPDATE `dms` SET `tor`=? WHERE `tor`=?", tgt_ref, src_ref)
        if has_alerts:
            q("UPDATE `alerts` SET `ref`=? WHERE `ref`=?", tgt_ref, src_ref)
            q("UPDATE `alerts` SET `from_ref`=? WHERE `from_ref`=?", tgt_ref, src_ref)
            q("DELETE FROM `alerts` WHERE `ref`=? AND `from_ref`=?", tgt_ref, tgt_ref)
        if has_reactions:
            existing_rx = {(r[0], r[1]) for r in q("SELECT `line_id`,`emoji` FROM `reactions` WHERE `ref`=?",
                                                   tgt_ref).fetchall()}
            for line_id, emoji, name, at in q("SELECT `line_id`,`emoji`,`name`,`at` FROM `reactions` WHERE `ref`=?",
                                              src_ref).fetchall():
                if (line_id, emoji) not in existing_rx:
                    q("INSERT INTO `reactions` (`line_id`,`emoji`,`ref`,`name`,`at`) VALUES (?,?,?,?,?)",
                      line_id, emoji, tgt_ref, name, at)
            q("DELETE FROM `reactions` WHERE `ref`=?", src_ref)
        if has_ai_keys:
            q("UPDATE `ai_keys` SET `ref`=? WHERE `ref`=?", tgt_ref, src_ref)
        if has_ai_log:
            q("UPDATE `ai_log` SET `ref`=? WHERE `ref`=?", tgt_ref, src_ref)
        if has_reports:
            q("UPDATE `reports` SET `reporter`=? WHERE `reporter`=?", tgt_ref, src_ref)
            q("UPDATE `reports` SET `reported`=? WHERE `reported`=?", tgt_ref, src_ref)
        if has_pins:
            q("UPDATE `pins` SET `by_ref`=? WHERE `by_ref`=?", tgt_ref, src_ref)

        return "ok", {
            "target": target,
            "source": source,
            "email": email,
            "keep": keep,
            "chosen_nick": chosen_nick,
        }


def consume(store, digest, purpose, password_hash):
    has_merge = _has_table(store, "account_merge_tokens")
    now = int(store.clock())
    with transaction(store) as q:
        row = q("SELECT account FROM email_tokens WHERE digest=? AND purpose=? AND expires>?",
                digest, purpose, now).fetchone()
        if not row:
            return None
        account = row[0]
        q("DELETE FROM email_tokens WHERE account=?", account)
        if purpose == "reset":
            q("UPDATE email_accounts SET password_hash=? WHERE account=?", password_hash, account)
            q("DELETE FROM sessions WHERE account=?", account)
            if has_merge:
                q("DELETE FROM account_merge_tokens WHERE target_account=? OR source_account=?", account, account)
        else:
            q("UPDATE email_accounts SET email_verified_at=? WHERE account=?", now, account)
        return account
