"""Shared account transactions. Legacy Discord accounts keep their original numeric ID."""
import contextlib
import secrets
import sqlite3

from .base import StoreError
from .mariadb_conn import is_db_error, translate_db_error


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


def _restricted(q, account):
    return (q("SELECT 1 FROM bans WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM mutes WHERE account=?", account).fetchone())


def _in_use(q, account):
    return (_restricted(q, account)
            or q("SELECT 1 FROM profiles WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM sessions WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM email_accounts WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM discord_links WHERE account=?", account).fetchone()
            or q("SELECT 1 FROM discord_unlinked WHERE account=?", account).fetchone())


def _fresh_account(q):
    while True:
        account = "9%019d" % secrets.randbelow(10**19)
        if not _in_use(q, account):
            return account


def discord_account(store, discord_id, link_session=None):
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
            elif removed or _in_use(q, discord_id):
                return None
        elif removed:
            if _restricted(q, discord_id):
                return None
            account = _fresh_account(q)
        else:
            account = discord_id
        q("INSERT INTO discord_links (discord_id,account) VALUES (?,?)", discord_id, account)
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
    with transaction(store) as q:
        if not _email_address(q, account):
            return "not_linked"
        if not _has_discord(q, account):
            return "last_method"
        q("DELETE FROM email_accounts WHERE account=?", account)
        q("DELETE FROM email_tokens WHERE account=?", account)
        return "ok"


def unlink_discord(store, account):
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
        return "ok"


def credentials(store, email):
    with transaction(store) as q:
        return q("SELECT account,password_hash FROM email_accounts WHERE email=? AND email_verified_at IS NOT NULL",
                 email).fetchone()


def _issue(q, now, purpose, email, password_hash, digest, session):
    q("DELETE FROM email_tokens WHERE expires<=?", now)
    q("DELETE FROM email_accounts WHERE email_verified_at IS NULL AND created<=?", now - 86400)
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
            account = _fresh_account(q)
        rows = q("SELECT account,email_verified_at FROM email_accounts WHERE email=? OR account=?",
                 email, account).fetchall()
        if rows:
            if any(r[0] == account for r in rows):
                return "self_exists"
            if session and any(r[0] != account and r[1] is not None for r in rows):
                return "email_conflict"
            return "exists"
        q("INSERT INTO email_accounts (account,email,password_hash,created) VALUES (?,?,?,?)",
          account, email, password_hash, now)
    q("DELETE FROM email_tokens WHERE account=? AND purpose=?", account, purpose)
    q("INSERT INTO email_tokens (digest,account,purpose,expires) VALUES (?,?,?,?)",
      digest, account, purpose, now + (1800 if purpose == "reset" else 86400))
    return "issued"


def issue_status(store, purpose, email, password_hash, digest, session):
    with transaction(store) as q:
        return _issue(q, int(store.clock()), purpose, email, password_hash, digest, session)


def issue(store, purpose, email, password_hash, digest, session):
    return issue_status(store, purpose, email, password_hash, digest, session) == "issued"


def cancel(store, digest):
    with transaction(store) as q:
        q("DELETE FROM email_accounts WHERE email_verified_at IS NULL AND account IN "
          "(SELECT account FROM email_tokens WHERE digest=?)", digest)
        q("DELETE FROM email_tokens WHERE digest=?", digest)


def consume(store, digest, purpose, password_hash):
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
        else:
            q("UPDATE email_accounts SET email_verified_at=? WHERE account=?", now, account)
        return account
