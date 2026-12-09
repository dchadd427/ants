"""MariaDB connection config, thread-safe pooling, error translation, and async offload.

Shared by `hub/store/mariadb.py`, `hub/analytics_store.py`, and `tools/import_sqlite_to_mariadb.py`.
`pymysql` is imported lazily so SQLite-only setups and offline tests work without it installed.
"""
import asyncio
import collections
from concurrent.futures import ThreadPoolExecutor
import contextlib
import dataclasses
import functools
import math
import re
import ssl
import threading
import time
from urllib.parse import parse_qs, unquote, urlsplit

from .base import StoreError, StoreUnavailable

TLS_MODES = ("verify_identity", "required", "off")
DEFAULT_PORT = 3306
DEFAULT_POOL_SIZE = 8
MAX_POOL_SIZE = 64
DEFAULT_CONNECT_TIMEOUT = 3.0
DEFAULT_READ_TIMEOUT = 5.0
DEFAULT_WRITE_TIMEOUT = 5.0
DEFAULT_POOL_WAIT = 3.0

DEFAULT_DATABASES = {"hub": "ants_hub", "analytics": "ants_analytics", "server": "ants_server"}
SCHEMA_ENV_VARS = {"hub": "ANTS_DB_HUB", "analytics": "ANTS_DB_ANALYTICS", "server": "ANTS_DB_SERVER"}
STRICT_SQL_MODE = "STRICT_TRANS_TABLES,NO_ENGINE_SUBSTITUTION,NO_AUTO_VALUE_ON_ZERO"

_VALID_HOST = re.compile(r"\A[A-Za-z0-9._:\-\[\]]{1,255}\Z")
_VALID_DATABASE = re.compile(r"\A[^\x00-\x1f\x7f`/\s]{1,64}\Z")
_UNAVAILABLE_ERRNOS = frozenset({1040, 1053, 1205, 1213, 1927, 2002, 2003, 2006, 2013, 4031})
_UNAVAILABLE_NAMES = frozenset({"OperationalError", "InterfaceError", "PoolTimeoutError"})
_DB_ERROR_NAMES = frozenset({
    "MySQLError", "DatabaseError", "DataError", "IntegrityError", "InternalError",
    "ProgrammingError", "NotSupportedError", "OperationalError", "InterfaceError",
})


@dataclasses.dataclass(frozen=True)
class MariaDbConfig:
    """Connection and pool settings for one MariaDB database schema."""

    host: str = ""
    port: int = DEFAULT_PORT
    user: str = ""
    password: str = dataclasses.field(default="", repr=False)
    database: str = ""
    tls: str = "verify_identity"
    ca_file: str = ""
    connect_timeout: float = DEFAULT_CONNECT_TIMEOUT
    read_timeout: float = DEFAULT_READ_TIMEOUT
    write_timeout: float = DEFAULT_WRITE_TIMEOUT
    pool_size: int = DEFAULT_POOL_SIZE
    pool_wait: float = DEFAULT_POOL_WAIT

    def validate(self):
        """Raise ValueError with a safe message (never leaking secrets) if any field is invalid."""
        if not self.host or not _VALID_HOST.match(self.host):
            raise ValueError("MariaDB host must be a non-empty hostname or IP address")
        if isinstance(self.port, bool) or not isinstance(self.port, int) or not 1 <= self.port <= 65535:
            raise ValueError("MariaDB port must be 1 to 65535")
        if not self.user or any(ord(c) < 0x20 or ord(c) == 0x7F for c in self.user):
            raise ValueError("MariaDB user must be a non-empty printable string")
        if not self.database or not _VALID_DATABASE.match(self.database):
            raise ValueError("MariaDB database name must be 1 to 64 safe characters")
        if self.tls not in TLS_MODES:
            raise ValueError("MariaDB tls mode must be one of %s" % ", ".join(TLS_MODES))
        for label, val in (("connect_timeout", self.connect_timeout), ("read_timeout", self.read_timeout), ("write_timeout", self.write_timeout), ("pool_wait", self.pool_wait)):
            if isinstance(val, bool) or not isinstance(val, (int, float)) or not math.isfinite(val) or val <= 0:
                raise ValueError("MariaDB %s must be a positive finite number" % label)
        if isinstance(self.pool_size, bool) or not isinstance(self.pool_size, int) or not 1 <= self.pool_size <= MAX_POOL_SIZE:
            raise ValueError("MariaDB pool_size must be 1 to %d" % MAX_POOL_SIZE)
        return self

    def with_database(self, database):
        """Return a copy targeting a different database schema."""
        return dataclasses.replace(self, database=database)

    def summary(self):
        """Log-safe metadata: omits credentials and remote hostnames."""
        return {"port": self.port, "database": self.database, "tls": self.tls, "has_ca": int(bool(self.ca_file)), "pool_size": self.pool_size}

    def ssl_context(self):
        """Build an ssl.SSLContext matching `self.tls`, or None when `self.tls == 'off'`."""
        if self.tls == "off":
            return None
        cafile = self.ca_file or None
        ctx = ssl.create_default_context(cafile=cafile)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        if self.tls == "verify_identity":
            ctx.check_hostname = True
            ctx.verify_mode = ssl.CERT_REQUIRED
        else:
            # `required`: encrypted transport; verify CA if pinned, else skip hostname/cert check.
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_REQUIRED if cafile else ssl.CERT_NONE
        return ctx

    def connect_kwargs(self):
        """Build keyword arguments for `pymysql.connect(**kwargs)`."""
        self.validate()
        kwargs = {
            "host": self.host, "port": self.port, "user": self.user, "password": self.password,
            "database": self.database, "charset": "utf8mb4", "autocommit": False,
            "connect_timeout": float(self.connect_timeout), "read_timeout": float(self.read_timeout),
            "write_timeout": float(self.write_timeout),
        }
        ctx = self.ssl_context()
        if ctx is not None:
            kwargs["ssl"] = ctx
        return kwargs


def _parse_int(raw, name, low, high):
    if isinstance(raw, bool):
        raise ValueError("%s must be an integer" % name)
    try:
        val = int(str(raw).strip())
    except ValueError:
        raise ValueError("%s must be an integer" % name) from None
    if not low <= val <= high:
        raise ValueError("%s must be %d to %d" % (name, low, high))
    return val


def _parse_pos_float(raw, name):
    if isinstance(raw, bool):
        raise ValueError("%s must be a number" % name)
    try:
        val = float(str(raw).strip())
    except ValueError:
        raise ValueError("%s must be a number" % name) from None
    if not math.isfinite(val) or val <= 0:
        raise ValueError("%s must be a finite number greater than 0" % name)
    return val


def redact_url(url):
    """Return a log-safe MariaDB URL with credentials, remote host, and query parameters stripped."""
    try:
        parts = urlsplit((url or "").strip())
        if not parts.hostname:
            return "mariadb://<invalid>"
        return "%s://<host>:%d/%s" % (parts.scheme or "mariadb", parts.port or DEFAULT_PORT, parts.path.lstrip("/"))
    except ValueError:
        return "mariadb://<invalid>"


def parse_mariadb_url(url, *, default_tls="verify_identity"):
    """Parse a `mariadb://` or `mysql://` URI into a validated MariaDbConfig.

    Query parameters: `tls`/`ssl_mode`, `ca_file`/`ssl_ca`, `connect_timeout`, `read_timeout`,
    `write_timeout`, `pool_size`, `pool_wait`. Passwords are never echoed in errors.
    """
    text = (url or "").strip()
    if not text:
        raise ValueError("MariaDB URL is empty")
    try:
        parts = urlsplit(text)
        port = parts.port if parts.port is not None else DEFAULT_PORT
    except ValueError:
        raise ValueError("invalid MariaDB URL syntax") from None

    if parts.scheme.lower() not in ("mariadb", "mysql", "mariadb+pymysql", "mysql+pymysql"):
        raise ValueError("MariaDB URL scheme must be mariadb:// or mysql://")
    database = unquote(parts.path.lstrip("/"))
    if "/" in database:
        raise ValueError("MariaDB URL path must name a single database")

    query = parse_qs(parts.query, keep_blank_values=True)

    def qget(*keys, default=None):
        for key in keys:
            if key in query and query[key]:
                return query[key][-1].strip()
        return default

    return MariaDbConfig(
        host=parts.hostname or "", port=port,
        user=unquote(parts.username) if parts.username is not None else "",
        password=unquote(parts.password) if parts.password is not None else "",
        database=database, tls=(qget("tls", "ssl_mode", default=default_tls) or default_tls).lower(),
        ca_file=qget("ca_file", "ssl_ca", default="") or "",
        connect_timeout=_parse_pos_float(qget("connect_timeout", default=DEFAULT_CONNECT_TIMEOUT), "connect_timeout"),
        read_timeout=_parse_pos_float(qget("read_timeout", default=DEFAULT_READ_TIMEOUT), "read_timeout"),
        write_timeout=_parse_pos_float(qget("write_timeout", default=DEFAULT_WRITE_TIMEOUT), "write_timeout"),
        pool_size=_parse_int(qget("pool_size", default=DEFAULT_POOL_SIZE), "pool_size", 1, MAX_POOL_SIZE),
        pool_wait=_parse_pos_float(qget("pool_wait", default=DEFAULT_POOL_WAIT), "pool_wait"),
    ).validate()


def config_from_env(env, schema="hub", *, required=False):
    """Build a MariaDbConfig for `schema` (`hub`, `analytics`, or `server`) from env vars.

    Reads `ANTS_DB_HOST`, `ANTS_DB_PORT`, `ANTS_DB_TLS`, `ANTS_DB_CA_FILE`, `ANTS_DB_POOL_SIZE`,
    timeout overrides, and `ANTS_DB_HUB` / `ANTS_DB_ANALYTICS` / `ANTS_DB_SERVER`. Credentials
    resolve per-schema first (`ANTS_DB_USER_<SCHEMA>` and `ANTS_DB_PASSWORD_<SCHEMA>` or
    `ANTS_DB_PASS_<SCHEMA>`) for least-privilege Plesk DB users, falling back to shared
    `ANTS_DB_USER` and `ANTS_DB_PASSWORD`. Returns None when `ANTS_DB_HOST` is unset and
    `required` is False.
    """
    if schema not in DEFAULT_DATABASES:
        raise ValueError("unknown schema %r (expected one of %s)" % (schema, ", ".join(DEFAULT_DATABASES)))
    host = (env.get("ANTS_DB_HOST") or "").strip()
    if not host:
        if required:
            raise ValueError("ANTS_DB_HOST is required for MariaDB")
        return None

    tag = schema.upper()
    user = (env.get("ANTS_DB_USER_%s" % tag) or "").strip() or (env.get("ANTS_DB_USER") or "").strip()
    password = (
        env.get("ANTS_DB_PASSWORD_%s" % tag)
        or env.get("ANTS_DB_PASS_%s" % tag)
        or env.get("ANTS_DB_PASSWORD")
        or ""
    )

    return MariaDbConfig(
        host=host, port=_parse_int(env.get("ANTS_DB_PORT") or DEFAULT_PORT, "ANTS_DB_PORT", 1, 65535),
        user=user, password=password,
        database=(env.get(SCHEMA_ENV_VARS[schema]) or "").strip() or DEFAULT_DATABASES[schema],
        tls=((env.get("ANTS_DB_TLS") or "").strip() or "verify_identity").lower(),
        ca_file=(env.get("ANTS_DB_CA_FILE") or "").strip(),
        connect_timeout=_parse_pos_float(env.get("ANTS_DB_CONNECT_TIMEOUT") or DEFAULT_CONNECT_TIMEOUT, "ANTS_DB_CONNECT_TIMEOUT"),
        read_timeout=_parse_pos_float(env.get("ANTS_DB_READ_TIMEOUT") or DEFAULT_READ_TIMEOUT, "ANTS_DB_READ_TIMEOUT"),
        write_timeout=_parse_pos_float(env.get("ANTS_DB_WRITE_TIMEOUT") or DEFAULT_WRITE_TIMEOUT, "ANTS_DB_WRITE_TIMEOUT"),
        pool_size=_parse_int(env.get("ANTS_DB_POOL_SIZE") or DEFAULT_POOL_SIZE, "ANTS_DB_POOL_SIZE", 1, MAX_POOL_SIZE),
        pool_wait=_parse_pos_float(env.get("ANTS_DB_POOL_WAIT") or DEFAULT_POOL_WAIT, "ANTS_DB_POOL_WAIT"),
    ).validate()


def _load_pymysql():
    """Import PyMySQL lazily so SQLite-only deployments do not require it."""
    try:
        import pymysql  # pylint: disable=import-outside-toplevel
    except ImportError as exc:
        raise StoreUnavailable("PyMySQL driver is not installed") from exc
    return pymysql


def mysql_errno(exc):
    """Extract an integer MySQL/MariaDB error code from a DB exception, or None."""
    args = getattr(exc, "args", ())
    return args[0] if args and isinstance(args[0], int) else None


def is_integrity_error(exc):
    """True when `exc` is a unique/foreign-key/check constraint violation (e.g. errno 1062)."""
    return type(exc).__name__ == "IntegrityError" or mysql_errno(exc) in (1062, 1451, 1452, 4025)


def is_db_error(exc):
    """True when `exc` is a MariaDB/PyMySQL/network/timeout error rather than a Python bug."""
    if isinstance(exc, (StoreError, TimeoutError, OSError)):
        return True
    return any(cls.__name__ in _DB_ERROR_NAMES for cls in type(exc).__mro__)


def _is_unavailable_error(exc):
    if isinstance(exc, (StoreUnavailable, TimeoutError, OSError)):
        return True
    if any(cls.__name__ in _UNAVAILABLE_NAMES for cls in type(exc).__mro__):
        return True
    return mysql_errno(exc) in _UNAVAILABLE_ERRNOS


def translate_db_error(exc):
    """Map PyMySQL/network errors to StoreUnavailable or StoreError without leaking secrets."""
    if isinstance(exc, StoreError):
        return exc
    if _is_unavailable_error(exc):
        return StoreUnavailable("the database is unavailable")
    return StoreError("the database refused it")


def map_db_errors(method):
    """Decorator converting uncaught DB/network errors to StoreUnavailable/StoreError."""
    @functools.wraps(method)
    def wrapped(*args, **kwargs):
        try:
            return method(*args, **kwargs)
        except StoreError:
            raise
        except Exception as exc:
            if is_db_error(exc):
                raise translate_db_error(exc) from None
            raise
    return wrapped


def _safe_close(conn):
    try:
        conn.close()
    except Exception:
        pass


class ConnectionPool:
    """Thread-safe bounded pool of MariaDB connections with ping-on-checkout and strict SQL mode.

    Pass `connect_fn(config)` in offline unit tests to exercise pool checkout, eviction,
    rollback, and error translation without a live MariaDB server.
    """

    def __init__(self, config, *, connect_fn=None):
        self.config = config.validate()
        self._connect_fn = connect_fn
        self._cond = threading.Condition(threading.Lock())
        self._idle = collections.deque()
        self._in_use = 0
        self._closed = False

    def _open_raw(self):
        conn = self._connect_fn(self.config) if self._connect_fn is not None else _load_pymysql().connect(**self.config.connect_kwargs())
        try:
            if hasattr(conn, "autocommit"):
                conn.autocommit(False)
            cur = conn.cursor()
            try:
                cur.execute("SET SESSION sql_mode='%s'" % STRICT_SQL_MODE)
            finally:
                cur.close()
            if hasattr(conn, "commit"):
                conn.commit()
        except BaseException:
            _safe_close(conn)
            raise
        return conn

    @staticmethod
    def _ping(conn):
        ping = getattr(conn, "ping", None)
        if ping is None:
            return True
        try:
            ping(reconnect=False)
            return True
        except TypeError:
            try:
                ping()
                return True
            except Exception:
                return False
        except Exception:
            return False

    def _release_slot(self):
        with self._cond:
            self._in_use -= 1
            self._cond.notify()

    def _acquire(self):
        deadline = time.monotonic() + self.config.pool_wait
        while True:
            conn = None
            need_open = False
            with self._cond:
                while True:
                    if self._closed:
                        raise StoreUnavailable("database pool is closed")
                    if self._idle:
                        conn = self._idle.pop()
                        self._in_use += 1
                        break
                    if self._in_use < self.config.pool_size:
                        self._in_use += 1
                        need_open = True
                        break
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise StoreUnavailable("database connection pool exhausted")
                    self._cond.wait(timeout=remaining)

            if need_open:
                try:
                    return self._open_raw()
                except BaseException as exc:
                    self._release_slot()
                    if isinstance(exc, Exception):
                        raise translate_db_error(exc) from None
                    raise

            if self._ping(conn):
                return conn
            _safe_close(conn)
            self._release_slot()

    def _return(self, conn, *, broken=False):
        if not broken:
            try:
                conn.rollback()
            except Exception:
                broken = True
        with self._cond:
            self._in_use -= 1
            discard = conn if (broken or self._closed or len(self._idle) >= self.config.pool_size) else None
            if discard is None:
                self._idle.append(conn)
            self._cond.notify()
        if discard is not None:
            _safe_close(discard)

    @contextlib.contextmanager
    def connection(self):
        """Check out a healthy connection; rolls back on return and evicts broken sockets."""
        conn = self._acquire()
        broken = False
        try:
            yield conn
        except BaseException as exc:
            broken = _is_unavailable_error(exc) or not isinstance(exc, Exception)
            if not broken:
                try:
                    conn.rollback()
                except Exception:
                    broken = True
            raise
        finally:
            self._return(conn, broken=broken)

    @contextlib.contextmanager
    def transaction(self):
        """Run an explicit MariaDB transaction, committing on success or rolling back on error."""
        with self.connection() as conn:
            cur = conn.cursor()
            try:
                cur.execute("START TRANSACTION")
            except Exception as exc:
                raise translate_db_error(exc) from None
            finally:
                cur.close()
            try:
                yield conn
                try:
                    conn.commit()
                except Exception as exc:
                    raise translate_db_error(exc) from None
            except BaseException:
                try:
                    conn.rollback()
                except Exception:
                    pass
                raise

    def stats(self):
        """Snapshot of pool counters for diagnostics and tests."""
        with self._cond:
            return {"pool_size": self.config.pool_size, "in_use": self._in_use, "idle": len(self._idle), "closed": self._closed}

    def close(self):
        """Close all idle connections and wake any waiting callers with StoreUnavailable."""
        with self._cond:
            self._closed = True
            idle = list(self._idle)
            self._idle.clear()
            self._cond.notify_all()
        for conn in idle:
            _safe_close(conn)


async def run_db(fn, *args, executor=None, **kwargs):
    """Run a blocking DB callable off the asyncio event loop."""
    if executor is not None:
        return await asyncio.get_running_loop().run_in_executor(executor, functools.partial(fn, *args, **kwargs))
    return await asyncio.to_thread(fn, *args, **kwargs)


class AsyncStoreAdapter:
    """Offload synchronous store calls onto a bounded worker thread pool."""

    def __init__(self, store, *, max_workers=DEFAULT_POOL_SIZE):
        if isinstance(max_workers, bool) or not isinstance(max_workers, int) or not 1 <= max_workers <= MAX_POOL_SIZE:
            raise ValueError("max_workers must be 1 to %d" % MAX_POOL_SIZE)
        self.store = store
        self._executor = ThreadPoolExecutor(max_workers=max_workers, thread_name_prefix="ants-db")
        self._closed = False

    async def run(self, fn, *args, **kwargs):
        """Execute a blocking callable on the adapter's bounded executor."""
        if self._closed:
            raise StoreUnavailable("async store adapter is closed")
        return await run_db(fn, *args, executor=self._executor, **kwargs)

    async def call(self, method_name, *args, **kwargs):
        """Invoke `getattr(self.store, method_name)(*args, **kwargs)` off the event loop."""
        return await self.run(getattr(self.store, method_name), *args, **kwargs)

    def __getattr__(self, name):
        attr = getattr(self.store, name)
        if not callable(attr):
            return attr

        @functools.wraps(attr)
        async def async_method(*args, **kwargs):
            return await self.run(attr, *args, **kwargs)

        return async_method

    def close(self, *, close_store=False, wait=True):
        """Shut down the worker pool and optionally close the underlying store."""
        self._closed = True
        self._executor.shutdown(wait=wait)
        if close_store and hasattr(self.store, "close"):
            self.store.close()
