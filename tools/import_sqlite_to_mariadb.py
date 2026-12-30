#!/usr/bin/env python3
"""SQLite-to-MariaDB importer and verifier for Ants databases.

Imports any subset (or all three) of the SQLite databases into pre-created MariaDB schemas:
  - `server`    (`ants.db`, schema v14 -> `ANTS_DB_SERVER`, default `ants_server`)
  - `hub`       (`hub.db`, schema v4 -> `ANTS_DB_HUB`, default `ants_hub`)
  - `analytics` (`analytics.db`, schema v1 -> `ANTS_DB_ANALYTICS`, default `ants_analytics`)

Credentials support per-schema least-privilege users on a managed MariaDB host (`ANTS_DB_USER_<SCHEMA>` and
`ANTS_DB_PASSWORD_<SCHEMA>` or `ANTS_DB_PASS_<SCHEMA>`) falling back to shared `ANTS_DB_USER`
and `ANTS_DB_PASSWORD`, or `--url` / `ANTS_MARIADB_URL` for local dev/testing.

Safety guardrails:
  - Refuses any SQLite input path resolving inside this git checkout (exit code 2).
  - Opens SQLite snapshots strictly read-only (`file:<encoded>?mode=ro`, `uri=True`).
  - Defaults to `--dry-run` (no MariaDB connection) and `--no-create-db` (safe for managed MariaDB hosts).
  - Never prints or logs database passwords, usernames, or remote hostnames.
"""
import argparse
import contextlib
import dataclasses
import hashlib
import itertools
import json
import os
import pathlib
import re
import sqlite3
import struct
import sys
from typing import Callable, Dict, Iterable, List, Mapping, NamedTuple, Optional, Sequence, Tuple
from urllib.parse import quote, unquote, urlsplit, urlunsplit

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)

from hub.store.base import StoreError, StoreUnavailable  # noqa: E402
from hub.store.mariadb_conn import (  # noqa: E402
    DEFAULT_DATABASES, SCHEMA_ENV_VARS, ConnectionPool, MariaDbConfig,
    _load_pymysql, config_from_env, is_db_error, mysql_errno, parse_mariadb_url, redact_url,
)
from hub.store.mariadb_ddl import DDL_BY_SCHEMA, SCHEMA_VERSIONS, TABLE_SPECS, TableSpec, apply_ddl  # noqa: E402

__all__ = [
    "CheckoutPathRefused", "DDL_BY_SCHEMA", "DEFAULT_BATCH_SIZE", "ImportPlan", "ImportPlanItem",
    "MigrationError", "OPTIONAL_COLUMN_DEFAULTS", "SCHEMA_ORDER", "SCHEMA_VERSIONS",
    "SchemaImportResult", "SchemaVerifyResult", "SnapshotReport", "SnapshotValidationError",
    "TABLE_SPECS", "TableImportResult", "TablePlan", "TableVerifyResult", "build_mariadb_configs",
    "ensure_database", "import_schema", "main", "open_sqlite_readonly", "plan_import",
    "require_outside_checkout", "resolve_database_names", "validate_sqlite_snapshot",
    "verify_schema",
]

SCHEMA_ORDER = ("server", "hub", "analytics")
DEFAULT_BATCH_SIZE = 500
MAX_VALIDATION_ERRORS = 25

# Additive SQLite columns added via `ALTER TABLE ... ADD COLUMN` without bumping `user_version`
# (see `hub/store/sqlite.py` `migrate()`). When absent in a valid snapshot, the importer
# synthesizes SQLite's exact column default across validation, import, and SHA-256 verification.
OPTIONAL_COLUMN_DEFAULTS: Dict[Tuple[str, str, str], object] = {
    ("hub", "guest_bans", "name"): "",
    ("hub", "lines", "tag"): "",
    ("hub", "lines", "reply_to"): 0,
    ("hub", "sessions", "kind"): "web",
    ("hub", "challenge_players", "splits_json"): "{}",
}

_TEXT_MAX_BYTES = 65_535
_MEDIUM_MAX_BYTES = 16_777_215
_INT_RANGES = {
    "TINYINT": (-128, 127),
    "INT": (-2_147_483_648, 2_147_483_647),
    "BIGINT": (-9_223_372_036_854_775_808, 9_223_372_036_854_775_807),
}
_COL_DEF_RE = re.compile(r"^\s*`([^`]+)`\s+(TINYINT|INT|BIGINT|VARCHAR\((\d+)\)|MEDIUMTEXT|TEXT|MEDIUMBLOB)(?=\s|,|$)(.*)$", re.IGNORECASE)
_URL_IN_TEXT_RE = re.compile(r"(?:mariadb|mysql)(?:\+pymysql)?://\S+", re.IGNORECASE)
_SENTINEL = object()


class CheckoutPathRefused(ValueError):
    """Raised when a SQLite input path resolves inside the git checkout."""


class SnapshotValidationError(ValueError):
    """Raised when a SQLite snapshot fails integrity, schema, or bounds validation."""

    def __init__(self, message: str, report: Optional["SnapshotReport"] = None):
        super().__init__(message)
        self.report = report


class MigrationError(RuntimeError):
    """Raised when MariaDB import or verification fails due to a database error."""


class ColumnConstraint(NamedTuple):
    name: str
    kind: str  # "int", "varchar", "text", "mediumtext", "mediumblob"
    not_null: bool
    is_ascii: bool = False
    max_chars: Optional[int] = None
    max_bytes: Optional[int] = None
    min_int: Optional[int] = None
    max_int: Optional[int] = None


@dataclasses.dataclass(frozen=True)
class TablePlan:
    name: str
    present: bool
    lazy: bool
    row_count: int
    max_autoincrement: Optional[int]
    next_autoincrement: Optional[int]
    max_blob_bytes: int
    max_text_bytes: int
    synthesized_columns: Tuple[str, ...] = ()


@dataclasses.dataclass(frozen=True)
class SnapshotReport:
    schema: str
    path: str
    schema_version: Optional[int]
    expected_version: int
    integrity_ok: bool
    tables: Tuple[TablePlan, ...]
    missing_lazy_tables: Tuple[str, ...]
    extra_tables: Tuple[str, ...]
    total_rows: int
    errors: Tuple[str, ...]

    @property
    def ok(self) -> bool:
        return self.integrity_ok and self.schema_version == self.expected_version and not self.errors


@dataclasses.dataclass(frozen=True)
class ImportPlanItem:
    schema: str
    sqlite_path: str
    target_database: str
    snapshot: SnapshotReport


@dataclasses.dataclass(frozen=True)
class ImportPlan:
    items: Tuple[ImportPlanItem, ...]
    total_rows: int
    create_db: bool
    batch_size: int

    @property
    def ok(self) -> bool:
        return all(item.snapshot.ok for item in self.items)


@dataclasses.dataclass(frozen=True)
class TableImportResult:
    name: str
    present: bool
    rows_written: int
    batches: int
    next_autoincrement: Optional[int]


@dataclasses.dataclass(frozen=True)
class TableVerifyResult:
    name: str
    present_in_sqlite: bool
    sqlite_rows: int
    mariadb_rows: int
    sqlite_digest: str
    mariadb_digest: str
    expected_min_autoincrement: Optional[int]
    actual_autoincrement: Optional[int]
    autoincrement_ok: bool
    first_diff: str = ""

    @property
    def ok(self) -> bool:
        return self.sqlite_rows == self.mariadb_rows and self.sqlite_digest == self.mariadb_digest and self.autoincrement_ok and not self.first_diff


@dataclasses.dataclass(frozen=True)
class SchemaVerifyResult:
    schema: str
    database: str
    sqlite_path: str
    tables: Tuple[TableVerifyResult, ...]
    mismatches: Tuple[str, ...]

    @property
    def ok(self) -> bool:
        return all(t.ok for t in self.tables) and not self.mismatches


@dataclasses.dataclass(frozen=True)
class SchemaImportResult:
    schema: str
    database: str
    sqlite_path: str
    tables: Tuple[TableImportResult, ...]
    total_rows: int
    created_database: bool
    verification: Optional[SchemaVerifyResult] = None

    @property
    def ok(self) -> bool:
        return self.verification is None or self.verification.ok


# ---- Safety guardrails: checkout-path refusal, strict read-only SQLite, redaction ----


def _is_within_dir(candidate: str, root: str) -> bool:
    for pair in ((candidate, root), (os.path.normcase(candidate), os.path.normcase(root))):
        try:
            if os.path.commonpath(pair) == pair[1]:
                return True
        except ValueError:
            pass
    at = candidate
    for _ in range(256):
        if os.path.exists(at):
            try:
                if os.path.samefile(at, root):
                    return True
            except OSError:
                pass
        up = os.path.dirname(at)
        if not up or up == at:
            return False
        at = up
    return False


def require_outside_checkout(path: str, *, repo_root: Optional[str] = None) -> str:
    """Resolve `path` and refuse any location inside the git checkout (symlink-aware)."""
    if not path or not str(path).strip():
        raise CheckoutPathRefused("SQLite input path must not be empty")
    root_abs = os.path.normpath(os.path.abspath(repo_root or REPO_ROOT))
    root_real = os.path.realpath(root_abs)
    absolute = os.path.normpath(os.path.abspath(os.path.expanduser(str(path))))
    real = os.path.realpath(absolute)
    for candidate in (absolute, real):
        for root in (root_abs, root_real):
            if _is_within_dir(candidate, root):
                raise CheckoutPathRefused(
                    "%s resolves inside the git repository: player database snapshots must "
                    "be kept outside the checkout (for example under ~/ants-db-import/) so "
                    "they can never be committed by accident" % path
                )
    return real


def open_sqlite_readonly(path: str, *, repo_root: Optional[str] = None) -> sqlite3.Connection:
    """Open a SQLite snapshot strictly read-only after enforcing the checkout guardrail."""
    real = require_outside_checkout(path, repo_root=repo_root)
    if not os.path.exists(real):
        raise SnapshotValidationError("SQLite snapshot does not exist: %s" % path)
    if not os.path.isfile(real):
        raise SnapshotValidationError("SQLite snapshot is not a regular file: %s" % path)
    try:
        conn = sqlite3.connect(pathlib.Path(real).as_uri() + "?mode=ro", uri=True)
    except sqlite3.Error as exc:
        raise SnapshotValidationError("unable to open SQLite snapshot read-only (%s): %s" % (path, exc)) from exc
    try:
        conn.execute("PRAGMA query_only = ON")
        conn.text_factory = lambda raw: raw.decode("utf-8")
    except sqlite3.Error as exc:
        conn.close()
        raise SnapshotValidationError("unable to read SQLite snapshot (%s): %s" % (path, exc)) from exc
    except BaseException:
        conn.close()
        raise
    return conn


def _sanitize_error(
    exc: BaseException,
    *,
    config: Optional[MariaDbConfig] = None,
    configs: Sequence[MariaDbConfig] = (),
    env: Optional[Mapping[str, str]] = None,
) -> str:
    text = _URL_IN_TEXT_RE.sub(lambda m: redact_url(m.group(0)), str(exc))
    replacements: List[Tuple[int, str, str]] = []
    for cfg in ([config] if config is not None else []) + list(configs):
        for priority, secret, mask in ((0, cfg.password, "<redacted>"), (1, cfg.host, "<host>"), (2, cfg.user, "<user>")):
            if secret:
                replacements.append((priority, secret, mask))
    if env is not None:
        host = (env.get("ANTS_DB_HOST") or "").strip()
        if host:
            replacements.append((1, host, "<host>"))
        for key, val in env.items():
            if not val:
                continue
            if key == "ANTS_DB_PASSWORD" or key.startswith(("ANTS_DB_PASSWORD_", "ANTS_DB_PASS_")):
                replacements.append((0, val, "<redacted>"))
            elif key == "ANTS_DB_USER" or key.startswith("ANTS_DB_USER_"):
                val_s = val.strip()
                if val_s:
                    replacements.append((2, val_s, "<user>"))
    for _, secret, mask in sorted(replacements, key=lambda item: (item[0], -len(item[1]))):
        text = text.replace(secret, mask)
    return text


@contextlib.contextmanager
def _wrap_db_errors(action: str, cfg: MariaDbConfig):
    try:
        yield
    except StoreError:
        raise
    except Exception as exc:
        if is_db_error(exc):
            raise MigrationError("%s (database '%s'): %s" % (action, cfg.database, _sanitize_error(exc, config=cfg))) from exc
        raise


def _q_sq(ident: str) -> str:
    return '"%s"' % ident.replace('"', '""')


def _q_my(ident: str) -> str:
    return "`%s`" % ident.replace("`", "``")


# ---- DDL constraint parsing & SQLite snapshot validation ----


def _parse_ddl_constraints(spec: TableSpec) -> Dict[str, ColumnConstraint]:
    """Derive exact column type, nullability, and length bounds from `TableSpec.ddl`."""
    out: Dict[str, ColumnConstraint] = {}
    for line in spec.ddl.splitlines():
        m = _COL_DEF_RE.match(line)
        if not m:
            continue
        col, raw_type, vlen, rest = m.group(1), m.group(2).upper(), m.group(3), m.group(4)
        not_null = bool(re.search(r"\bNOT\s+NULL\b", rest, re.IGNORECASE))
        is_ascii = bool(re.search(r"\bCHARACTER\s+SET\s+ascii\b", rest, re.IGNORECASE))
        if raw_type in _INT_RANGES:
            lo, hi = _INT_RANGES[raw_type]
            out[col] = ColumnConstraint(col, "int", not_null, min_int=lo, max_int=hi)
        elif vlen is not None:
            out[col] = ColumnConstraint(col, "varchar", not_null, is_ascii=is_ascii, max_chars=int(vlen))
        elif raw_type == "TEXT":
            out[col] = ColumnConstraint(col, "text", not_null, is_ascii=is_ascii, max_bytes=_TEXT_MAX_BYTES)
        elif raw_type == "MEDIUMTEXT":
            out[col] = ColumnConstraint(col, "mediumtext", not_null, is_ascii=is_ascii, max_bytes=_MEDIUM_MAX_BYTES)
        elif raw_type == "MEDIUMBLOB":
            out[col] = ColumnConstraint(col, "mediumblob", not_null, max_bytes=_MEDIUM_MAX_BYTES)
    return out


def _read_schema_version(conn: sqlite3.Connection, schema: str, existing_tables: set) -> Tuple[Optional[int], Optional[str]]:
    if schema in ("hub", "analytics"):
        row = conn.execute("PRAGMA user_version").fetchone()
        return (int(row[0]) if row else None), None
    if "schema_version" not in existing_tables:
        return None, "server snapshot is missing required table 'schema_version'"
    row = conn.execute('SELECT COALESCE(MAX("version"), 0) FROM "schema_version"').fetchone()
    return (int(row[0]) if row else 0), None


def _read_sqlite_autoincrement(conn: sqlite3.Connection, spec: TableSpec, existing_tables: set) -> Tuple[Optional[int], Optional[int]]:
    if not spec.autoincrement:
        return None, None
    if spec.name not in existing_tables:
        return None, 1
    expr = "rowid" if spec.rowid_column else _q_sq(spec.autoincrement)
    row = conn.execute("SELECT MAX(%s) FROM %s" % (expr, _q_sq(spec.name))).fetchone()
    max_val = int(row[0]) if (row and row[0] is not None) else None
    seq_val = None
    if not spec.rowid_column and "sqlite_sequence" in existing_tables:
        srow = conn.execute('SELECT "seq" FROM "sqlite_sequence" WHERE "name" = ?', (spec.name,)).fetchone()
        if srow and srow[0] is not None:
            seq_val = int(srow[0])
    candidates = [v for v in (max_val, seq_val) if v is not None]
    high = max(candidates) if candidates else None
    return high, (1 if high is None else max(1, high + 1))


def _check_cell_constraint(table_name: str, row_idx: int, c: ColumnConstraint, val: object) -> Tuple[Optional[str], int, int]:
    """Validate one SQLite cell against its target MariaDB constraint -> `(error, blob_bytes, text_bytes)`."""
    prefix = "table '%s' row %d column '%s'" % (table_name, row_idx, c.name)
    if val is None:
        return ("%s: NULL in NOT NULL column" % prefix if c.not_null else None), 0, 0
    if c.kind == "int":
        if isinstance(val, bool) or not isinstance(val, int):
            return "%s: expected integer, got %s" % (prefix, type(val).__name__), 0, 0
        if c.min_int is not None and c.max_int is not None and not (c.min_int <= val <= c.max_int):
            return "%s: integer %d outside target range [%d, %d]" % (prefix, val, c.min_int, c.max_int), 0, 0
        return None, 0, 0
    if c.kind == "mediumblob":
        if not isinstance(val, (bytes, bytearray, memoryview)):
            return "%s: expected BLOB bytes, got %s" % (prefix, type(val).__name__), 0, 0
        nbytes = len(val)
        err = ("%s: BLOB length %d exceeds MEDIUMBLOB limit %d" % (prefix, nbytes, c.max_bytes)) if (c.max_bytes is not None and nbytes > c.max_bytes) else None
        return err, nbytes, 0
    if not isinstance(val, str):
        return "%s: expected UTF-8 text, got %s" % (prefix, type(val).__name__), 0, 0
    try:
        nbytes = len(val.encode("utf-8", errors="strict"))
    except UnicodeEncodeError as exc:
        return "%s: invalid UTF-8 string (%s)" % (prefix, exc.reason), 0, 0
    if c.is_ascii and not val.isascii():
        return "%s: non-ASCII characters in ASCII column" % prefix, 0, nbytes
    if c.max_chars is not None and len(val) > c.max_chars:
        return "%s: text length %d exceeds VARCHAR(%d)" % (prefix, len(val), c.max_chars), 0, nbytes
    if c.max_bytes is not None and nbytes > c.max_bytes:
        return "%s: UTF-8 size %d exceeds %s limit %d" % (prefix, nbytes, c.kind.upper(), c.max_bytes), 0, nbytes
    return None, 0, nbytes


def _append_err(errors: List[str], msg: str) -> None:
    if len(errors) < MAX_VALIDATION_ERRORS:
        errors.append(msg)
    elif len(errors) == MAX_VALIDATION_ERRORS:
        errors.append("additional validation errors omitted (limit %d reached)" % MAX_VALIDATION_ERRORS)


def _sqlite_table_columns(conn: sqlite3.Connection, table_name: str) -> set:
    return {r[1] for r in conn.execute("PRAGMA table_info(%s)" % _q_sq(table_name)).fetchall()}


def _validate_one_table(conn: sqlite3.Connection, schema: str, spec: TableSpec, existing_tables: set, batch_size: int, errors: List[str]) -> TablePlan:
    empty_ai = 1 if spec.autoincrement else None
    if spec.name not in existing_tables:
        if not spec.lazy:
            _append_err(errors, "required table '%s' is missing from %s snapshot" % (spec.name, schema))
        return TablePlan(spec.name, False, spec.lazy, 0, None, empty_ai, 0, 0)

    sqlite_cols = _sqlite_table_columns(conn, spec.name)
    missing_required = [c for c in spec.columns if c not in sqlite_cols and (schema, spec.name, c) not in OPTIONAL_COLUMN_DEFAULTS]
    synthesized = tuple(c for c in spec.columns if c not in sqlite_cols and (schema, spec.name, c) in OPTIONAL_COLUMN_DEFAULTS)
    if missing_required:
        _append_err(errors, "table '%s' in %s snapshot is missing column(s): %s" % (spec.name, schema, ", ".join(missing_required)))
        return TablePlan(spec.name, True, spec.lazy, 0, None, empty_ai, 0, 0)

    if spec.rowid_column:
        try:
            conn.execute("SELECT rowid FROM %s LIMIT 1" % _q_sq(spec.name)).fetchall()
        except sqlite3.Error as exc:
            _append_err(errors, "table '%s' in %s snapshot has no readable rowid (%s)" % (spec.name, schema, exc))
            return TablePlan(spec.name, True, spec.lazy, 0, None, empty_ai, 0, 0)

    col_constraints = [_parse_ddl_constraints(spec)[c] for c in spec.target_columns]
    row_count = max_blob = max_text = 0
    select_sql, select_params = _build_sqlite_select(schema, spec, sqlite_cols)
    with contextlib.closing(conn.execute(select_sql, select_params)) as cur:
        while True:
            try:
                chunk = cur.fetchmany(batch_size)
            except (UnicodeDecodeError, sqlite3.Error) as exc:
                _append_err(errors, "table '%s' in %s snapshot failed UTF-8/read validation near row %d: %s" % (spec.name, schema, row_count + 1, exc))
                break
            if not chunk:
                break
            for row in chunk:
                row_count += 1
                for constraint, val in zip(col_constraints, row):
                    err, blob_len, text_len = _check_cell_constraint(spec.name, row_count, constraint, val)
                    max_blob = max(max_blob, blob_len)
                    max_text = max(max_text, text_len)
                    if err:
                        _append_err(errors, err)

    max_ai, next_ai = _read_sqlite_autoincrement(conn, spec, existing_tables)
    return TablePlan(spec.name, True, spec.lazy, row_count, max_ai, next_ai, max_blob, max_text, synthesized)


def validate_sqlite_snapshot(schema: str, path: str, *, repo_root: Optional[str] = None, batch_size: int = DEFAULT_BATCH_SIZE, raise_on_error: bool = True) -> SnapshotReport:
    """Validate one SQLite snapshot read-only: integrity, schema version, tables, and cell bounds.

    Always raises `CheckoutPathRefused` when `path` resolves inside the git checkout.
    """
    if schema not in TABLE_SPECS:
        raise ValueError("unknown schema %r (expected one of %s)" % (schema, ", ".join(SCHEMA_ORDER)))
    if not isinstance(batch_size, int) or batch_size < 1:
        raise ValueError("batch_size must be a positive integer")

    real_path = require_outside_checkout(path, repo_root=repo_root)
    expected_version = SCHEMA_VERSIONS[schema]
    errors: List[str] = []
    table_plans: List[TablePlan] = []
    missing_lazy: List[str] = []
    existing_tables: set = set()
    found_version: Optional[int] = None
    total_rows = 0

    with contextlib.closing(open_sqlite_readonly(real_path, repo_root=repo_root)) as conn:
        try:
            ic_rows = conn.execute("PRAGMA integrity_check").fetchall()
        except sqlite3.Error as exc:
            ic_rows = [("integrity_check failed: %s" % exc,)]
        integrity_ok = len(ic_rows) == 1 and str(ic_rows[0][0]).lower() == "ok"
        if not integrity_ok:
            _append_err(errors, "%s snapshot failed PRAGMA integrity_check: %s" % (schema, "; ".join(str(r[0]) for r in ic_rows[:5])))
        else:
            try:
                existing_tables = {r[0] for r in conn.execute("SELECT name FROM sqlite_master WHERE type = 'table'")}
            except sqlite3.Error as exc:
                _append_err(errors, "%s snapshot sqlite_master unreadable: %s" % (schema, exc))
            if existing_tables:
                try:
                    found_version, ver_err = _read_schema_version(conn, schema, existing_tables)
                except sqlite3.Error as exc:
                    found_version, ver_err = None, "%s schema version query failed: %s" % (schema, exc)
                if ver_err:
                    _append_err(errors, ver_err)
                elif found_version != expected_version:
                    _append_err(errors, "%s snapshot schema version is %s, expected %d" % (schema, found_version, expected_version))
            elif not errors:
                _append_err(errors, "%s snapshot contains no tables (expected schema v%d)" % (schema, expected_version))

        spec_names = {s.name for s in TABLE_SPECS[schema]}
        extra_tables = sorted(t for t in existing_tables if not t.startswith("sqlite_") and t not in spec_names)
        if integrity_ok and found_version == expected_version:
            for spec in TABLE_SPECS[schema]:
                tp = _validate_one_table(conn, schema, spec, existing_tables, batch_size, errors)
                if not tp.present and spec.lazy:
                    missing_lazy.append(spec.name)
                total_rows += tp.row_count
                table_plans.append(tp)

    report = SnapshotReport(schema, real_path, found_version, expected_version, integrity_ok, tuple(table_plans), tuple(missing_lazy), tuple(extra_tables), total_rows, tuple(errors))
    if raise_on_error and not report.ok:
        raise SnapshotValidationError("; ".join(report.errors), report=report)
    return report


# ---- Target DB naming, MariaDB config resolution, and dry-run planning ----


def _parse_url_for_database(url: str, database: str) -> MariaDbConfig:
    text = (url or "").strip()
    try:
        parts = urlsplit(text)
    except ValueError:
        raise ValueError("invalid MariaDB URL syntax (%s)" % redact_url(text)) from None
    if not parts.path.lstrip("/"):
        text = urlunsplit((parts.scheme, parts.netloc, "/" + quote(database, safe=""), parts.query, parts.fragment))
    return parse_mariadb_url(text).with_database(database).validate()


def resolve_database_names(schemas: Sequence[str], *, db_names: Optional[Mapping[str, Optional[str]]] = None, env: Optional[Mapping[str, str]] = None, url: Optional[str] = None) -> Dict[str, str]:
    """Resolve target MariaDB database names per schema and reject collisions."""
    env_map = os.environ if env is None else env
    overrides = db_names or {}
    effective_url = (url or "").strip() or (env_map.get("ANTS_MARIADB_URL") or "").strip()
    try:
        url_db = unquote(urlsplit(effective_url).path.lstrip("/")) if effective_url else ""
    except ValueError:
        url_db = ""

    resolved: Dict[str, str] = {}
    seen: Dict[str, str] = {}
    for schema in schemas:
        if schema not in DEFAULT_DATABASES:
            raise ValueError("unknown schema %r" % schema)
        name = (overrides.get(schema) or "").strip() or (env_map.get(SCHEMA_ENV_VARS[schema]) or "").strip() or (url_db if len(schemas) == 1 and url_db else DEFAULT_DATABASES[schema])
        if name in seen:
            raise ValueError("schemas '%s' and '%s' cannot target the same MariaDB database '%s'" % (seen[name], schema, name))
        seen[name] = schema
        resolved[schema] = name
    return resolved


def build_mariadb_configs(schemas: Sequence[str], *, db_names: Optional[Mapping[str, Optional[str]]] = None, url: Optional[str] = None, env: Optional[Mapping[str, str]] = None) -> Dict[str, MariaDbConfig]:
    """Build validated `MariaDbConfig` instances for each requested schema."""
    env_map = os.environ if env is None else env
    ordered = [s for s in SCHEMA_ORDER if s in schemas]
    if not ordered:
        raise ValueError("at least one schema must be selected")
    targets = resolve_database_names(ordered, db_names=db_names, env=env_map, url=url)
    cli_url = (url or "").strip()
    env_url = (env_map.get("ANTS_MARIADB_URL") or "").strip()
    has_host = bool((env_map.get("ANTS_DB_HOST") or "").strip())

    configs: Dict[str, MariaDbConfig] = {}
    for schema in ordered:
        db_name = targets[schema]
        if cli_url:
            configs[schema] = _parse_url_for_database(cli_url, db_name)
        elif has_host:
            configs[schema] = config_from_env(env_map, schema=schema, required=True).with_database(db_name).validate()
        elif env_url:
            configs[schema] = _parse_url_for_database(env_url, db_name)
        else:
            raise ValueError("MariaDB connection settings are required: set ANTS_DB_HOST (and ANTS_DB_USER_<SCHEMA>/ANTS_DB_PASSWORD_<SCHEMA> or shared ANTS_DB_USER/ANTS_DB_PASSWORD) or pass --url / ANTS_MARIADB_URL")
    return configs


def plan_import(sources: Mapping[str, str], *, db_names: Optional[Mapping[str, Optional[str]]] = None, env: Optional[Mapping[str, str]] = None, url: Optional[str] = None, create_db: bool = False, batch_size: int = DEFAULT_BATCH_SIZE, repo_root: Optional[str] = None, raise_on_error: bool = True) -> ImportPlan:
    """Validate all requested SQLite snapshots locally without connecting to MariaDB."""
    if not sources:
        raise ValueError("at least one SQLite input (--server-db, --hub-db, or --analytics-db) is required")
    for schema in sources:
        if schema not in TABLE_SPECS:
            raise ValueError("unknown schema %r" % schema)
    if not isinstance(batch_size, int) or batch_size < 1:
        raise ValueError("batch_size must be a positive integer")

    ordered = [s for s in SCHEMA_ORDER if s in sources]
    targets = resolve_database_names(ordered, db_names=db_names, env=env, url=url)
    items: List[ImportPlanItem] = []
    total_rows = 0
    for schema in ordered:
        snapshot = validate_sqlite_snapshot(schema, sources[schema], repo_root=repo_root, batch_size=batch_size, raise_on_error=raise_on_error)
        items.append(ImportPlanItem(schema, snapshot.path, targets[schema], snapshot))
        total_rows += snapshot.total_rows
    return ImportPlan(tuple(items), total_rows, bool(create_db), batch_size)


# ---- Canonical row hashing and SQL builders ----


def _encode_canonical_cell(val: object) -> bytes:
    """Encode one cell into an injective type-tagged byte sequence for SHA-256 verification."""
    if val is None:
        return b"N"
    if isinstance(val, (bool, int)):
        raw = str(int(val)).encode("ascii")
        return b"I" + struct.pack("!Q", len(raw)) + raw
    if isinstance(val, float):
        return b"F" + struct.pack("!d", val)
    if isinstance(val, str):
        raw = val.encode("utf-8")
        return b"S" + struct.pack("!Q", len(raw)) + raw
    if isinstance(val, (bytes, bytearray, memoryview)):
        raw = bytes(val)
        return b"B" + struct.pack("!Q", len(raw)) + raw
    raise TypeError("unsupported database cell type %s" % type(val).__name__)


def _describe_cell_shape(val: object) -> str:
    if val is None:
        return "NULL"
    if isinstance(val, (bool, int)):
        return "int"
    if isinstance(val, float):
        return "float"
    if isinstance(val, str):
        return "str[%d]" % len(val)
    if isinstance(val, (bytes, bytearray, memoryview)):
        return "bytes[%d]" % len(val)
    return type(val).__name__


def _build_sqlite_select(schema: str, spec: TableSpec, sqlite_cols: Optional[set] = None) -> Tuple[str, tuple]:
    exprs: List[str] = []
    params: List[object] = []
    for col in spec.columns:
        if sqlite_cols is None or col in sqlite_cols:
            exprs.append(_q_sq(col))
        else:
            key = (schema, spec.name, col)
            if key not in OPTIONAL_COLUMN_DEFAULTS:
                raise SnapshotValidationError("table '%s' in %s snapshot is missing column '%s'" % (spec.name, schema, col))
            exprs.append("?")
            params.append(OPTIONAL_COLUMN_DEFAULTS[key])
    if spec.rowid_column:
        exprs.append("rowid")
    order_by = ", ".join("%s ASC" % _q_sq(pk) for pk in spec.primary_key)
    return "SELECT %s FROM %s ORDER BY %s" % (", ".join(exprs), _q_sq(spec.name), order_by), tuple(params)


def _build_mariadb_select(spec: TableSpec) -> str:
    cols = [_q_my(c) for c in spec.target_columns]
    return "SELECT %s FROM %s ORDER BY %s" % (", ".join(cols), _q_my(spec.name), ", ".join("%s ASC" % _q_my(pk) for pk in spec.primary_key))


def _build_upsert_sql(spec: TableSpec) -> str:
    target_cols = spec.target_columns
    update_cols = [c for c in target_cols if c not in spec.primary_key] or [spec.primary_key[0]]
    return "INSERT INTO %s (%s) VALUES (%s) ON DUPLICATE KEY UPDATE %s" % (
        _q_my(spec.name),
        ", ".join(_q_my(c) for c in target_cols),
        ", ".join(["%s"] * len(target_cols)),
        ", ".join("%s = VALUES(%s)" % (_q_my(c), _q_my(c)) for c in update_cols),
    )


def _iter_cursor_rows(cursor, batch_size: int) -> Iterable[tuple]:
    while True:
        chunk = cursor.fetchmany(batch_size)
        if not chunk:
            return
        for row in chunk:
            yield tuple(row)


# ---- MariaDB apply & verification ----


def ensure_database(config: MariaDbConfig, *, connect_fn: Optional[Callable[[MariaDbConfig], object]] = None) -> None:
    """Create the target MariaDB database (opt-in `--create-db` for local dev/test only)."""
    cfg = config.validate()
    with _wrap_db_errors("failed to create MariaDB database", cfg):
        if connect_fn is None:
            kwargs = cfg.connect_kwargs()
            kwargs.pop("database", None)
            conn = _load_pymysql().connect(**kwargs)
        else:
            conn = connect_fn(dataclasses.replace(cfg, database=""))
    try:
        with _wrap_db_errors("failed to create MariaDB database", cfg):
            with contextlib.closing(conn.cursor()) as cur:
                cur.execute("CREATE DATABASE IF NOT EXISTS %s CHARACTER SET utf8mb4 COLLATE utf8mb4_nopad_bin" % _q_my(cfg.database))
            if hasattr(conn, "commit"):
                conn.commit()
    finally:
        try:
            conn.close()
        except Exception:
            pass


def _read_mariadb_autoincrement(cur, spec: TableSpec) -> Tuple[Optional[int], Optional[int]]:
    cur.execute("SELECT MAX(%s) FROM %s" % (_q_my(spec.autoincrement), _q_my(spec.name)))
    max_row = cur.fetchone()
    max_col = int(max_row[0]) if (max_row and max_row[0] is not None) else None
    cur.execute("SELECT AUTO_INCREMENT FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = %s", (spec.name,))
    ai_row = cur.fetchone()
    return max_col, (int(ai_row[0]) if (ai_row and ai_row[0] is not None) else None)


def _verify_table_with_conns(sqlite_conn: sqlite3.Connection, mariadb_conn, schema: str, spec: TableSpec, tp: TablePlan, batch_size: int, config: MariaDbConfig) -> TableVerifyResult:
    s_hash, m_hash = hashlib.sha256(), hashlib.sha256()
    s_count = m_count = 0
    first_diff = ""
    present_in_sqlite = tp.present

    with contextlib.closing(mariadb_conn.cursor()) as m_cur:
        try:
            m_cur.execute(_build_mariadb_select(spec))
        except Exception as exc:
            low = str(exc).lower()
            if mysql_errno(exc) == 1146 or "no such table" in low or "doesn't exist" in low:
                return TableVerifyResult(
                    spec.name, present_in_sqlite, -1, -1, "", "",
                    ((tp.next_autoincrement or 1) if spec.autoincrement else None), None, (spec.autoincrement is None),
                    "table '%s' does not exist in MariaDB database '%s'" % (spec.name, config.database),
                )
            raise

        s_cur = None
        if present_in_sqlite:
            s_sql, s_params = _build_sqlite_select(schema, spec, _sqlite_table_columns(sqlite_conn, spec.name))
            s_cur = sqlite_conn.execute(s_sql, s_params)
        try:
            s_iter = _iter_cursor_rows(s_cur, batch_size) if s_cur is not None else iter(())
            m_iter = _iter_cursor_rows(m_cur, batch_size)
            for row_num, (s_row, m_row) in enumerate(itertools.zip_longest(s_iter, m_iter, fillvalue=_SENTINEL), 1):
                if s_row is not _SENTINEL:
                    s_count += 1
                    s_hash.update(b"R" + struct.pack("!I", len(s_row)))
                    for val in s_row:
                        s_hash.update(_encode_canonical_cell(val))
                if m_row is not _SENTINEL:
                    m_count += 1
                    m_hash.update(b"R" + struct.pack("!I", len(m_row)))
                    for val in m_row:
                        m_hash.update(_encode_canonical_cell(val))
                if not first_diff:
                    if s_row is _SENTINEL:
                        first_diff = "extra row in MariaDB starting at position %d" % row_num
                    elif m_row is _SENTINEL:
                        first_diff = "missing row in MariaDB starting at position %d" % row_num
                    else:
                        diffs = [
                            "%s (sqlite=%s, mariadb=%s)" % (c, _describe_cell_shape(sv), _describe_cell_shape(mv))
                            for c, sv, mv in zip(spec.target_columns, s_row, m_row)
                            if _encode_canonical_cell(sv) != _encode_canonical_cell(mv)
                        ]
                        if diffs:
                            first_diff = "row %d differs in column(s): %s" % (row_num, ", ".join(diffs))
        finally:
            if s_cur is not None:
                s_cur.close()

        expected_min_ai = actual_ai = None
        ai_ok = True
        if spec.autoincrement:
            max_col, actual_ai = _read_mariadb_autoincrement(m_cur, spec)
            db_min_ai = 1 if max_col is None else max(1, max_col + 1)
            expected_min_ai = max(tp.next_autoincrement or 1, db_min_ai)
            if m_count == 0 and expected_min_ai == 1 and actual_ai is None:
                actual_ai, ai_ok = 1, True
            else:
                ai_ok = actual_ai is not None and actual_ai >= expected_min_ai

    return TableVerifyResult(spec.name, present_in_sqlite, s_count, m_count, s_hash.hexdigest(), m_hash.hexdigest(), expected_min_ai, actual_ai, ai_ok, first_diff)


def _verify_with_pool(schema: str, sqlite_path: str, config: MariaDbConfig, snapshot: SnapshotReport, pool: ConnectionPool, *, batch_size: int, repo_root: Optional[str]) -> SchemaVerifyResult:
    plan_by_name = {tp.name: tp for tp in snapshot.tables}
    results: List[TableVerifyResult] = []
    mismatches: List[str] = []

    with contextlib.closing(open_sqlite_readonly(sqlite_path, repo_root=repo_root)) as sqlite_conn:
        with _wrap_db_errors("verification failed on schema '%s'" % schema, config):
            with pool.connection() as mariadb_conn:
                for spec in TABLE_SPECS[schema]:
                    tv = _verify_table_with_conns(sqlite_conn, mariadb_conn, schema, spec, plan_by_name[spec.name], batch_size, config)
                    results.append(tv)
                    if not tv.ok:
                        parts = []
                        if tv.sqlite_rows != tv.mariadb_rows:
                            parts.append("rows sqlite=%d mariadb=%d" % (tv.sqlite_rows, tv.mariadb_rows))
                        if tv.sqlite_digest != tv.mariadb_digest:
                            parts.append("sha256 sqlite=%s mariadb=%s" % (tv.sqlite_digest[:12], tv.mariadb_digest[:12]))
                        if not tv.autoincrement_ok:
                            parts.append("AUTO_INCREMENT actual=%s expected>=%s" % (tv.actual_autoincrement, tv.expected_min_autoincrement))
                        if tv.first_diff:
                            parts.append(tv.first_diff)
                        mismatches.append("%s.%s: %s" % (schema, spec.name, "; ".join(parts)))
    return SchemaVerifyResult(schema, config.database, snapshot.path, tuple(results), tuple(mismatches))


def verify_schema(schema: str, sqlite_path: str, config: MariaDbConfig, *, batch_size: int = DEFAULT_BATCH_SIZE, connect_fn: Optional[Callable[[MariaDbConfig], object]] = None, repo_root: Optional[str] = None) -> SchemaVerifyResult:
    """Verify exact row counts, PK-ordered SHA-256 digests, and AUTO_INCREMENT marks."""
    if schema not in TABLE_SPECS:
        raise ValueError("unknown schema %r" % schema)
    if not isinstance(batch_size, int) or batch_size < 1:
        raise ValueError("batch_size must be a positive integer")
    cfg = dataclasses.replace(config.validate(), pool_size=1)
    snapshot = validate_sqlite_snapshot(schema, sqlite_path, repo_root=repo_root, batch_size=batch_size, raise_on_error=True)
    pool = ConnectionPool(cfg, connect_fn=connect_fn)
    try:
        return _verify_with_pool(schema, snapshot.path, cfg, snapshot, pool, batch_size=batch_size, repo_root=repo_root)
    finally:
        pool.close()


def _import_one_table(pool: ConnectionPool, sqlite_conn: sqlite3.Connection, schema: str, spec: TableSpec, tp: TablePlan, batch_size: int, cfg: MariaDbConfig) -> TableImportResult:
    rows_written = batches = 0
    if tp.present:
        upsert_sql = _build_upsert_sql(spec)
        s_sql, s_params = _build_sqlite_select(schema, spec, _sqlite_table_columns(sqlite_conn, spec.name))
        with contextlib.closing(sqlite_conn.execute(s_sql, s_params)) as s_cur:
            while True:
                chunk = [tuple(r) for r in s_cur.fetchmany(batch_size)]
                if not chunk:
                    break
                with _wrap_db_errors("failed importing batch %d of '%s.%s'" % (batches + 1, schema, spec.name), cfg):
                    with pool.transaction() as conn:
                        with contextlib.closing(conn.cursor()) as m_cur:
                            m_cur.executemany(upsert_sql, chunk)
                rows_written += len(chunk)
                batches += 1

    next_ai: Optional[int] = None
    if spec.autoincrement:
        next_ai = max(1, tp.next_autoincrement or 1)
        with _wrap_db_errors("failed advancing AUTO_INCREMENT on '%s.%s'" % (schema, spec.name), cfg):
            with pool.connection() as conn:
                with contextlib.closing(conn.cursor()) as m_cur:
                    m_cur.execute("ALTER TABLE %s AUTO_INCREMENT = %d" % (_q_my(spec.name), next_ai))
                if hasattr(conn, "commit"):
                    conn.commit()
    return TableImportResult(spec.name, tp.present, rows_written, batches, next_ai)


def import_schema(schema: str, sqlite_path: str, config: MariaDbConfig, *, batch_size: int = DEFAULT_BATCH_SIZE, create_db: bool = False, verify: bool = True, connect_fn: Optional[Callable[[MariaDbConfig], object]] = None, repo_root: Optional[str] = None) -> SchemaImportResult:
    """Import one validated SQLite snapshot into a MariaDB database in FK-safe batches.

    Does NOT emit `CREATE DATABASE` unless `create_db=True` is explicitly requested.
    """
    if schema not in TABLE_SPECS:
        raise ValueError("unknown schema %r" % schema)
    if not isinstance(batch_size, int) or batch_size < 1:
        raise ValueError("batch_size must be a positive integer")
    cfg = dataclasses.replace(config.validate(), pool_size=1)

    snapshot = validate_sqlite_snapshot(schema, sqlite_path, repo_root=repo_root, batch_size=batch_size, raise_on_error=True)
    plan_by_name = {tp.name: tp for tp in snapshot.tables}
    if create_db:
        ensure_database(cfg, connect_fn=connect_fn)

    pool = ConnectionPool(cfg, connect_fn=connect_fn)
    table_results: List[TableImportResult] = []
    total_rows = 0
    try:
        with contextlib.closing(open_sqlite_readonly(snapshot.path, repo_root=repo_root)) as sqlite_conn:
            with _wrap_db_errors("failed to apply DDL for schema '%s'" % schema, cfg):
                with pool.connection() as conn:
                    apply_ddl(conn, schema)
            for spec in TABLE_SPECS[schema]:
                tr = _import_one_table(pool, sqlite_conn, schema, spec, plan_by_name[spec.name], batch_size, cfg)
                total_rows += tr.rows_written
                table_results.append(tr)
        verification = _verify_with_pool(schema, snapshot.path, cfg, snapshot, pool, batch_size=batch_size, repo_root=repo_root) if verify else None
    finally:
        pool.close()
    return SchemaImportResult(schema, cfg.database, snapshot.path, tuple(table_results), total_rows, bool(create_db), verification)


# ---- CLI formatting & entry point ----


def _format_dry_run(plan: ImportPlan) -> str:
    lines = ["Mode: dry-run (no MariaDB connection opened; create-db=%s; batch-size=%d)" % ("yes" if plan.create_db else "no", plan.batch_size)]
    for item in plan.items:
        snap = item.snapshot
        lines.append("\nSchema: %s -> database `%s` (SQLite v%s/v%d, integrity=%s, status=%s)" % (item.schema, item.target_database, snap.schema_version, snap.expected_version, "ok" if snap.integrity_ok else "FAILED", "OK" if snap.ok else "FAILED"))
        lines.append("  %-22s %-8s %10s %10s %12s %12s" % ("Table", "State", "Rows", "Next AI", "Max Text", "Max BLOB"))
        lines.append("  " + "-" * 78)
        for tp in snap.tables:
            state = "present" if tp.present else ("lazy-0" if tp.lazy else "MISSING")
            next_ai = str(tp.next_autoincrement) if tp.next_autoincrement is not None else "-"
            lines.append("  %-22s %-8s %10s %10s %12s %12s" % (tp.name, state, format(tp.row_count, ","), next_ai, "%s B" % format(tp.max_text_bytes, ","), "%s B" % format(tp.max_blob_bytes, ",")))
        lines.append("  Total: %d table(s) (%d missing lazy), %s row(s)" % (len(snap.tables), len(snap.missing_lazy_tables), format(snap.total_rows, ",")))
        synth = ["%s.%s" % (tp.name, c) for tp in snap.tables for c in tp.synthesized_columns]
        if synth:
            lines.append("  Note: synthesized default column(s): %s" % ", ".join(synth))
        if snap.extra_tables:
            lines.append("  Note: ignored extra SQLite table(s): %s" % ", ".join(snap.extra_tables))
        lines.extend("  ERROR: %s" % err for err in snap.errors)
    return "\n".join(lines)


def _format_verify_result(result: SchemaVerifyResult) -> str:
    lines = [
        "Verify: %s -> database `%s` (%s)" % (result.schema, result.database, "PASS" if result.ok else "FAIL"),
        "  %-22s %10s %10s %-14s %-12s %s" % ("Table", "SQLite", "MariaDB", "SHA-256", "AutoInc", "Status"),
        "  " + "-" * 78,
    ]
    for tv in result.tables:
        digest = tv.sqlite_digest[:12] if tv.sqlite_digest == tv.mariadb_digest and tv.sqlite_digest else "MISMATCH"
        ai = "-" if tv.expected_min_autoincrement is None else "%s>=%s" % (tv.actual_autoincrement, tv.expected_min_autoincrement)
        lines.append("  %-22s %10s %10s %-14s %-12s %s" % (tv.name, format(tv.sqlite_rows, ",") if tv.sqlite_rows >= 0 else "err", format(tv.mariadb_rows, ",") if tv.mariadb_rows >= 0 else "err", digest, ai, "OK" if tv.ok else "FAIL"))
    lines.extend("  MISMATCH: %s" % msg for msg in result.mismatches)
    return "\n".join(lines)


def _format_import_result(result: SchemaImportResult, config: MariaDbConfig) -> str:
    meta = config.summary()
    lines = [
        "Apply: %s -> database `%s` (port=%d, tls=%s, create-db=%s, rows=%s)" % (result.schema, meta["database"], meta["port"], meta["tls"], "yes" if result.created_database else "no", format(result.total_rows, ",")),
        "  %-22s %-8s %10s %8s %10s" % ("Table", "State", "Written", "Batches", "Next AI"),
        "  " + "-" * 62,
    ]
    for tr in result.tables:
        lines.append("  %-22s %-8s %10s %8d %10s" % (tr.name, "present" if tr.present else "empty", format(tr.rows_written, ","), tr.batches, str(tr.next_autoincrement) if tr.next_autoincrement is not None else "-"))
    if result.verification is not None:
        lines.append("\n" + _format_verify_result(result.verification))
    return "\n".join(lines)


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="import_sqlite_to_mariadb.py",
        description="Validate, import, and verify Ants SQLite snapshots (ants.db, hub.db, analytics.db) into pre-created databases on a managed MariaDB host. Defaults to --dry-run and --no-create-db.",
    )
    inputs = parser.add_argument_group("SQLite snapshot inputs (must reside outside the git checkout)")
    inputs.add_argument("--server-db", metavar="PATH", help="path to game-server SQLite snapshot (schema v14)")
    inputs.add_argument("--hub-db", metavar="PATH", help="path to chat hub SQLite snapshot (schema v4)")
    inputs.add_argument("--analytics-db", metavar="PATH", help="path to analytics SQLite snapshot (schema v1)")

    targets = parser.add_argument_group("MariaDB target settings")
    targets.add_argument("--db-server", metavar="NAME", help="target DB for server schema (env ANTS_DB_SERVER, default ants_server)")
    targets.add_argument("--db-hub", metavar="NAME", help="target DB for hub schema (env ANTS_DB_HUB, default ants_hub)")
    targets.add_argument("--db-analytics", metavar="NAME", help="target DB for analytics schema (env ANTS_DB_ANALYTICS, default ants_analytics)")
    targets.add_argument("--url", metavar="URI", help="optional MariaDB URL override (or env ANTS_MARIADB_URL; default reads ANTS_DB_HOST + ANTS_DB_USER_<SCHEMA>/ANTS_DB_PASSWORD_<SCHEMA> or shared ANTS_DB_USER/ANTS_DB_PASSWORD)")
    targets.add_argument("--create-db", dest="create_db", action="store_true", default=False, help="run CREATE DATABASE IF NOT EXISTS (local dev/test only; off by default for managed MariaDB hosts)")
    targets.add_argument("--no-create-db", dest="create_db", action="store_false", help="assume databases are pre-created, e.g. on a managed MariaDB host (default)")

    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--dry-run", action="store_true", help="validate SQLite snapshots locally without connecting to MariaDB (default)")
    modes.add_argument("--apply", action="store_true", help="apply DDL, import rows in idempotent FK-ordered batches, advance AUTO_INCREMENT, and verify")
    modes.add_argument("--verify-only", action="store_true", help="verify row counts, PK-ordered SHA-256 digests, and AUTO_INCREMENT marks against MariaDB")

    opts = parser.add_argument_group("execution options")
    opts.add_argument("--no-verify", action="store_true", help="skip automatic post-apply verification (only valid with --apply)")
    opts.add_argument("--batch-size", type=int, default=DEFAULT_BATCH_SIZE, metavar="N", help="rows per transactional batch (default %d)" % DEFAULT_BATCH_SIZE)
    opts.add_argument("--json", dest="as_json", action="store_true", help="emit machine-readable JSON output")
    return parser


def main(argv: Optional[Sequence[str]] = None, *, env: Optional[Mapping[str, str]] = None, connect_fn: Optional[Callable[[MariaDbConfig], object]] = None, stdout=None, stderr=None, repo_root: Optional[str] = None) -> int:
    """CLI entry point returning exit code 0 (ok), 1 (validation/DB/verify failure), or 2 (usage/guardrail)."""
    out, err, env_map = (sys.stdout if stdout is None else stdout), (sys.stderr if stderr is None else stderr), (os.environ if env is None else env)
    try:
        args = _build_parser().parse_args(list(sys.argv[1:] if argv is None else argv))
    except SystemExit as exc:
        return int(exc.code) if isinstance(exc.code, int) else 2

    if args.batch_size < 1:
        print("error: --batch-size must be a positive integer", file=err)
        return 2
    if args.no_verify and not args.apply:
        print("error: --no-verify is only valid with --apply", file=err)
        return 2

    sources = {k: v for k, v in (("server", args.server_db), ("hub", args.hub_db), ("analytics", args.analytics_db)) if v}
    if not sources:
        print("error: specify at least one input (--server-db, --hub-db, or --analytics-db)", file=err)
        return 2
    db_names = {"server": args.db_server, "hub": args.db_hub, "analytics": args.db_analytics}
    mode = "apply" if args.apply else ("verify" if args.verify_only else "dry-run")

    try:
        for schema in SCHEMA_ORDER:
            if schema in sources:
                require_outside_checkout(sources[schema], repo_root=repo_root)
        if mode == "dry-run":
            plan = plan_import(sources, db_names=db_names, env=env_map, url=args.url, create_db=args.create_db, batch_size=args.batch_size, repo_root=repo_root, raise_on_error=False)
            print(json.dumps(dataclasses.asdict(plan), indent=2) if args.as_json else _format_dry_run(plan), file=out)
            return 0 if plan.ok else 1
        configs = build_mariadb_configs(tuple(sources.keys()), db_names=db_names, url=args.url, env=env_map)
    except CheckoutPathRefused as exc:
        print("error: %s" % exc, file=err)
        return 2
    except ValueError as exc:
        print("error: %s" % _sanitize_error(exc, env=env_map), file=err)
        return 2
    except SnapshotValidationError as exc:
        print("error: %s" % exc, file=err)
        return 1

    try:
        if mode == "apply":
            results = [import_schema(s, sources[s], configs[s], batch_size=args.batch_size, create_db=args.create_db, verify=not args.no_verify, connect_fn=connect_fn, repo_root=repo_root) for s in SCHEMA_ORDER if s in sources]
            print(json.dumps([dataclasses.asdict(r) for r in results], indent=2) if args.as_json else "\n\n".join(_format_import_result(r, configs[r.schema]) for r in results), file=out)
            return 0 if all(r.ok for r in results) else 1

        vresults = [verify_schema(s, sources[s], configs[s], batch_size=args.batch_size, connect_fn=connect_fn, repo_root=repo_root) for s in SCHEMA_ORDER if s in sources]
        print(json.dumps([dataclasses.asdict(r) for r in vresults], indent=2) if args.as_json else "\n\n".join(_format_verify_result(r) for r in vresults), file=out)
        return 0 if all(r.ok for r in vresults) else 1
    except CheckoutPathRefused as exc:
        print("error: %s" % exc, file=err)
        return 2
    except (SnapshotValidationError, MigrationError, StoreUnavailable, StoreError) as exc:
        print("error: %s" % _sanitize_error(exc, configs=tuple(configs.values()), env=env_map), file=err)
        return 1


if __name__ == "__main__":
    sys.exit(main())
