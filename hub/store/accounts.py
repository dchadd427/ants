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


def discord_account(store, discord_id, link_session=None):
    with transaction(store) as q:
        row = q("SELECT account FROM discord_links WHERE discord_id=?", discord_id).fetchone()
        if link_session:
            session = q("SELECT account FROM sessions WHERE id=? AND expires>? AND kind='web'",
                        link_session, int(store.clock())).fetchone()
            if not session or not local(session[0]):
                return None
            account = session[0]
            if row:
                return account if row[0] == account else None
            if (q("SELECT account FROM discord_links WHERE account=?", account).fetchone()
                    or q("SELECT account FROM bans WHERE account=?", discord_id).fetchone()
                    or q("SELECT account FROM mutes WHERE account=?", discord_id).fetchone()
                    or q("SELECT account FROM profiles WHERE account=?", discord_id).fetchone()
                    or q("SELECT account FROM sessions WHERE account=?", discord_id).fetchone()):
                return None
        elif row:
            return row[0]
        else:
            account = discord_id
        q("INSERT INTO discord_links (discord_id,account) VALUES (?,?)", discord_id, account)
        return account


def discord_id(store, account):
    if not local(account):
        return account
    with transaction(store) as q:
        row = q("SELECT discord_id FROM discord_links WHERE account=?", account).fetchone()
        return row[0] if row else None


def created(store, account):
    with transaction(store) as q:
        row = q("SELECT created FROM email_accounts WHERE account=?", account).fetchone()
        return row[0] if row else None


def methods(store, account):
    with transaction(store) as q:
        email = q("SELECT email_verified_at FROM email_accounts WHERE account=?", account).fetchone()
        discord = not local(account) or bool(q("SELECT discord_id FROM discord_links WHERE account=?", account).fetchone())
        return {"email": bool(email and email[0] is not None), "discord": discord}


def credentials(store, email):
    with transaction(store) as q:
        return q("SELECT account,password_hash FROM email_accounts WHERE email=? AND email_verified_at IS NOT NULL",
                 email).fetchone()


def issue(store, purpose, email, password_hash, digest, session):
    now = int(store.clock())
    with transaction(store) as q:
        q("DELETE FROM email_tokens WHERE expires<=?", now)
        q("DELETE FROM email_accounts WHERE email_verified_at IS NULL AND created<=?", now - 86400)
        if purpose == "reset":
            row = q("SELECT account FROM email_accounts WHERE email=? AND email_verified_at IS NOT NULL", email).fetchone()
            if not row:
                return False
            account = row[0]
        else:
            account = "9%019d" % secrets.randbelow(10**19)
            if session:
                row = q("SELECT account FROM sessions WHERE id=? AND expires>? AND kind='web'", session, now).fetchone()
                if not row:
                    return False
                account = row[0]
            if q("SELECT account FROM email_accounts WHERE email=? OR account=?", email, account).fetchone():
                return False
            q("INSERT INTO email_accounts (account,email,password_hash,created) VALUES (?,?,?,?)",
              account, email, password_hash, now)
        q("DELETE FROM email_tokens WHERE account=? AND purpose=?", account, purpose)
        q("INSERT INTO email_tokens (digest,account,purpose,expires) VALUES (?,?,?,?)",
          digest, account, purpose, now + (1800 if purpose == "reset" else 86400))
        return True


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
