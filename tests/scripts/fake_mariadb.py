"""Offline SQLite-backed PyMySQL-compatible test double for MariaDB unit & contract tests.

Supports executing MariaDB InnoDB DDL (`hub/store/mariadb_ddl.py`), parameterized `%s` queries,
backtick-quoted reserved identifiers, `INSERT IGNORE`, `ON DUPLICATE KEY UPDATE` (including
`VALUES(col)`), `AUTO_INCREMENT` (both single-PK and non-PK like `ignores.seq`/`follows.seq`),
`ALTER TABLE ... AUTO_INCREMENT = N`, `LAST_INSERT_ID()`, `SELECT ... FOR UPDATE`,
`DELETE ... [ORDER BY ...] LIMIT ...`, `information_schema.TABLES`, transactions with real
commit/rollback, foreign-key enforcement, and programmable fault injection.
"""
import contextlib
import os
import re
import shutil
import sqlite3
import tempfile
import threading


# ---- PyMySQL-compatible exception hierarchy ----------------------------------

class MySQLError(Exception):
    """Base error matching pymysql.err.MySQLError."""


class InterfaceError(MySQLError):
    """Driver / socket interface failure (maps to StoreUnavailable)."""


class DatabaseError(MySQLError):
    """Base database error."""


class DataError(DatabaseError):
    """Invalid data value / range."""


class OperationalError(DatabaseError):
    """Connection / lock / server availability error (maps to StoreUnavailable)."""


class IntegrityError(DatabaseError):
    """Unique / foreign-key / CHECK constraint violation."""


class InternalError(DatabaseError):
    """Internal server error."""


class ProgrammingError(DatabaseError):
    """SQL syntax or schema error."""


class NotSupportedError(DatabaseError):
    """Unsupported operation."""


# ---- SQL parsing and translation helpers -------------------------------------

_RE_CREATE_TABLE = re.compile(
    r"^\s*CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?`?([A-Za-z0-9_]+)`?\s*\((.*)\)\s*(?:ENGINE\s*=.*)?$",
    re.IGNORECASE | re.DOTALL,
)
_RE_SET_FK = re.compile(r"^\s*SET\s+(?:SESSION\s+)?FOREIGN_KEY_CHECKS\s*=\s*(\d+)\s*;?\s*$", re.IGNORECASE)
_RE_SET_SQL_MODE = re.compile(r"^\s*SET\s+(?:SESSION\s+)?sql_mode\s*=\s*(.+?)\s*;?\s*$", re.IGNORECASE)
_RE_SET_ANY = re.compile(r"^\s*SET\s+", re.IGNORECASE)
_RE_CREATE_DB = re.compile(
    r"^\s*CREATE\s+(?:DATABASE|SCHEMA)\s+(?:IF\s+NOT\s+EXISTS\s+)?`?([^`\s;]+)`?",
    re.IGNORECASE,
)
_RE_USE_DB = re.compile(r"^\s*USE\s+`?([^`\s;]+)`?\s*;?\s*$", re.IGNORECASE)
_RE_ALTER_AUTOINC = re.compile(
    r"^\s*ALTER\s+TABLE\s+`?([A-Za-z0-9_]+)`?\s+AUTO_INCREMENT\s*=\s*(\d+|\?|%s)\s*;?\s*$",
    re.IGNORECASE,
)
_RE_TRUNCATE = re.compile(r"^\s*TRUNCATE\s+(?:TABLE\s+)?`?([A-Za-z0-9_]+)`?\s*;?\s*$", re.IGNORECASE)
_RE_START_TX = re.compile(r"^\s*(?:START\s+TRANSACTION|BEGIN(?:\s+WORK)?)\s*;?\s*$", re.IGNORECASE)
_RE_COMMIT = re.compile(r"^\s*COMMIT\s*;?\s*$", re.IGNORECASE)
_RE_ROLLBACK = re.compile(r"^\s*ROLLBACK\s*;?\s*$", re.IGNORECASE)
_RE_SELECT_DB = re.compile(r"^\s*SELECT\s+DATABASE\s*\(\s*\)\s*;?\s*$", re.IGNORECASE)
_RE_SHOW_TABLES = re.compile(r"^\s*SHOW\s+TABLES\s*;?\s*$", re.IGNORECASE)
_RE_SHOW_COLUMNS = re.compile(r"^\s*SHOW\s+COLUMNS\s+FROM\s+`?([A-Za-z0-9_]+)`?\s*;?\s*$", re.IGNORECASE)
_RE_ALTER_ADD_COL = re.compile(
    r"^\s*ALTER\s+TABLE\s+`?([A-Za-z0-9_]+)`?\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?`?([A-Za-z0-9_]+)`?\s+(.*?)\s*;?\s*$",
    re.IGNORECASE | re.DOTALL,
)
_RE_SHOW_TABLE_STATUS = re.compile(r"^\s*SHOW\s+TABLE\s+STATUS(?:\s+LIKE\s+(?:'([^']+)'|%s|\?))?\s*;?\s*$", re.IGNORECASE)
_RE_INFO_SCHEMA = re.compile(r"\binformation_schema\s*\.\s*tables\b", re.IGNORECASE)
_RE_FOR_UPDATE = re.compile(r"\s+(?:FOR\s+UPDATE|FOR\s+SHARE|LOCK\s+IN\s+SHARE\s+MODE)\s*;?\s*$", re.IGNORECASE)
_RE_INSERT_IGNORE = re.compile(r"^(\s*INSERT)\s+IGNORE\s+(INTO\b)", re.IGNORECASE)
_RE_UINT64_LIMIT = re.compile(r"\bLIMIT\s+18446744073709551615\b", re.IGNORECASE)
_RE_CHAR_LEN = re.compile(r"\bCHAR_LENGTH\s*\(", re.IGNORECASE)
_RE_INSERT_HEAD = re.compile(
    r"^\s*INSERT\s+(?:OR\s+IGNORE\s+|IGNORE\s+)?INTO\s+`?([A-Za-z0-9_]+)`?\s*\(([^)]+)\)\s*VALUES\s*",
    re.IGNORECASE | re.DOTALL,
)
_RE_DELETE_LIMIT = re.compile(
    r"^\s*DELETE\s+FROM\s+`?([A-Za-z0-9_]+)`?"
    r"(?:\s+WHERE\s+(.+?))?"
    r"(?:\s+ORDER\s+BY\s+(.+?))?"
    r"\s+LIMIT\s+(.+?)\s*;?\s*$",
    re.IGNORECASE | re.DOTALL,
)
_RE_WRITE_SQL = re.compile(
    r"^\s*(?:INSERT|UPDATE|DELETE|REPLACE|CREATE|ALTER|DROP|TRUNCATE)\b",
    re.IGNORECASE,
)


def _split_top_level(text, sep=","):
    """Split `text` on `sep` only at parenthesis depth 0 and outside quotes."""
    parts = []
    buf = []
    depth = 0
    quote = None
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if quote:
            buf.append(ch)
            if ch == quote:
                if i + 1 < n and text[i + 1] == quote:
                    buf.append(text[i + 1])
                    i += 2
                    continue
                quote = None
            elif ch == "\\" and quote == "'" and i + 1 < n:
                buf.append(text[i + 1])
                i += 2
                continue
        else:
            if ch in ("'", '"', "`"):
                quote = ch
                buf.append(ch)
            elif ch == "(":
                depth += 1
                buf.append(ch)
            elif ch == ")":
                depth = max(0, depth - 1)
                buf.append(ch)
            elif ch == sep and depth == 0:
                parts.append("".join(buf).strip())
                buf = []
            else:
                buf.append(ch)
        i += 1
    tail = "".join(buf).strip()
    if tail:
        parts.append(tail)
    return parts


def _convert_placeholders(sql, params):
    """Convert PyMySQL `%s` / `%(name)s` / `%%` placeholders outside quoted string literals."""
    if params is None:
        return sql, ()
    use_dict = isinstance(params, dict)
    out = []
    quote = None
    i = 0
    n = len(sql)
    while i < n:
        ch = sql[i]
        if quote:
            if ch == "%" and i + 1 < n and sql[i + 1] == "%":
                out.append("%")
                i += 2
                continue
            out.append(ch)
            if ch == quote:
                if i + 1 < n and sql[i + 1] == quote:
                    out.append(sql[i + 1])
                    i += 2
                    continue
                quote = None
            elif ch == "\\" and quote == "'" and i + 1 < n:
                out.append(sql[i + 1])
                i += 2
                continue
            i += 1
            continue
        if ch in ("'", '"', "`"):
            quote = ch
            out.append(ch)
            i += 1
            continue
        if ch == "%" and i + 1 < n:
            nxt = sql[i + 1]
            if nxt == "%":
                out.append("%")
                i += 2
                continue
            if nxt == "s" and not use_dict:
                out.append("?")
                i += 2
                continue
            if nxt == "(" and use_dict:
                end = sql.find(")s", i + 2)
                if end != -1:
                    name = sql[i + 2:end]
                    out.append(":" + name)
                    i = end + 2
                    continue
        out.append(ch)
        i += 1
    bound = params if use_dict else tuple(params)
    return "".join(out), bound


def _translate_create_table(ddl):
    """Translate MariaDB CREATE TABLE DDL to SQLite statements + table metadata.

    Returns `(table_name, pk_cols, autoinc_col, autoinc_is_pk, sqlite_stmts)`.
    """
    match = _RE_CREATE_TABLE.match(ddl.strip().rstrip(";"))
    if not match:
        return None
    table_name = match.group(1)
    items = _split_top_level(match.group(2))

    pk_cols = ()
    autoinc_col = None
    col_defs = []
    constraints = []
    index_stmts = []

    for item in items:
        upper = item.lstrip().upper()
        if upper.startswith("PRIMARY KEY"):
            m_pk = re.search(r"\(([^)]+)\)", item)
            if m_pk:
                pk_cols = tuple(c.strip().strip("`") for c in m_pk.group(1).split(","))
            constraints.append(item)
            continue
        if upper.startswith("UNIQUE KEY") or upper.startswith("UNIQUE INDEX"):
            m_idx = re.match(
                r"UNIQUE\s+(?:KEY|INDEX)\s+`?([A-Za-z0-9_]+)`?\s*\((.+)\)\s*$",
                item.strip(),
                re.IGNORECASE | re.DOTALL,
            )
            if m_idx:
                index_stmts.append(
                    "CREATE UNIQUE INDEX IF NOT EXISTS `%s` ON `%s` (%s)"
                    % (m_idx.group(1), table_name, m_idx.group(2))
                )
            continue
        if upper.startswith("KEY ") or upper.startswith("INDEX "):
            m_idx = re.match(
                r"(?:KEY|INDEX)\s+`?([A-Za-z0-9_]+)`?\s*\((.+)\)\s*$",
                item.strip(),
                re.IGNORECASE | re.DOTALL,
            )
            if m_idx:
                index_stmts.append(
                    "CREATE INDEX IF NOT EXISTS `%s` ON `%s` (%s)"
                    % (m_idx.group(1), table_name, m_idx.group(2))
                )
            continue
        if upper.startswith("CONSTRAINT ") or upper.startswith("FOREIGN KEY") or upper.startswith("CHECK"):
            cleaned = _RE_CHAR_LEN.sub("LENGTH(", item)
            constraints.append(cleaned)
            continue

        # Column definition.
        m_col = re.match(r"^\s*`?([A-Za-z0-9_]+)`?\s+(.*)$", item, re.DOTALL)
        if not m_col:
            col_defs.append(item)
            continue
        col_name = m_col.group(1)
        rest = m_col.group(2)
        has_autoinc = bool(re.search(r"\bAUTO_INCREMENT\b", rest, re.IGNORECASE))
        if has_autoinc:
            autoinc_col = col_name
            rest = re.sub(r"\bAUTO_INCREMENT\b", "", rest, flags=re.IGNORECASE)
        rest = re.sub(r"\bCHARACTER\s+SET\s+[A-Za-z0-9_]+\b", "", rest, flags=re.IGNORECASE)
        rest = re.sub(r"\bCOLLATE\s+[A-Za-z0-9_]+\b", "", rest, flags=re.IGNORECASE)
        rest = re.sub(r"\b(?:TINYINT|SMALLINT|MEDIUMINT|BIGINT|INT)\b", "INTEGER", rest, flags=re.IGNORECASE)
        rest = re.sub(r"\b(?:TINYBLOB|MEDIUMBLOB|LONGBLOB)\b", "BLOB", rest, flags=re.IGNORECASE)
        rest = re.sub(r"\b(?:TINYTEXT|MEDIUMTEXT|LONGTEXT)\b", "TEXT", rest, flags=re.IGNORECASE)
        rest = re.sub(r"\s+", " ", rest).strip()
        col_defs.append((col_name, rest, has_autoinc))

    autoinc_is_pk = bool(autoinc_col and pk_cols == (autoinc_col,))
    final_defs = []
    for entry in col_defs:
        if isinstance(entry, str):
            final_defs.append(entry)
            continue
        col_name, rest, has_autoinc = entry
        if has_autoinc and autoinc_is_pk:
            final_defs.append("`%s` INTEGER PRIMARY KEY AUTOINCREMENT" % col_name)
        else:
            final_defs.append("`%s` %s" % (col_name, rest))

    for con in constraints:
        if autoinc_is_pk and con.lstrip().upper().startswith("PRIMARY KEY"):
            continue
        final_defs.append(con)

    create_sql = "CREATE TABLE IF NOT EXISTS `%s` (%s)" % (table_name, ", ".join(final_defs))
    return table_name, pk_cols, autoinc_col, autoinc_is_pk, [create_sql] + index_stmts


def _rewrite_on_duplicate_key(sql, table_name, pk_cols):
    """Rewrite `ON DUPLICATE KEY UPDATE ...` to SQLite `ON CONFLICT (pk) DO UPDATE SET ...`."""
    idx = _find_keyword_outside_quotes(sql, "ON DUPLICATE KEY UPDATE")
    if idx < 0:
        return sql
    prefix = sql[:idx].rstrip()
    update_clause = sql[idx + len("ON DUPLICATE KEY UPDATE"):].strip()
    update_clause = re.sub(
        r"\bVALUES\s*\(\s*`?([A-Za-z0-9_]+)`?\s*\)",
        r"excluded.`\1`",
        update_clause,
        flags=re.IGNORECASE,
    )
    if not pk_cols:
        raise ProgrammingError(1064, "ON DUPLICATE KEY UPDATE without known PK for %s" % table_name)
    pk_list = ", ".join("`%s`" % c for c in pk_cols)
    return "%s ON CONFLICT (%s) DO UPDATE SET %s" % (prefix, pk_list, update_clause)


def _find_keyword_outside_quotes(sql, keyword):
    """Case-insensitive substring search outside single/double/backtick quotes."""
    target = keyword.upper()
    tlen = len(target)
    upper = sql.upper()
    quote = None
    i = 0
    n = len(sql)
    while i < n:
        ch = sql[i]
        if quote:
            if ch == quote:
                if i + 1 < n and sql[i + 1] == quote:
                    i += 2
                    continue
                quote = None
            elif ch == "\\" and quote == "'" and i + 1 < n:
                i += 2
                continue
            i += 1
            continue
        if ch in ("'", '"', "`"):
            quote = ch
            i += 1
            continue
        if upper[i:i + tlen] == target:
            before_ok = i == 0 or not (upper[i - 1].isalnum() or upper[i - 1] == "_")
            after_pos = i + tlen
            after_ok = after_pos >= n or not (upper[after_pos].isalnum() or upper[after_pos] == "_")
            if before_ok and after_ok:
                return i
        i += 1
    return -1


def _split_value_tuples(values_sql):
    """Split `(a, b), (c, d)` up to `ON DUPLICATE KEY UPDATE` / `ON CONFLICT` / end."""
    tuples = []
    i = 0
    n = len(values_sql)
    while i < n:
        while i < n and values_sql[i] in " \t\r\n,":
            i += 1
        if i >= n or values_sql[i] != "(":
            break
        start = i
        depth = 0
        quote = None
        while i < n:
            ch = values_sql[i]
            if quote:
                if ch == quote:
                    if i + 1 < n and values_sql[i + 1] == quote:
                        i += 2
                        continue
                    quote = None
                elif ch == "\\" and quote == "'" and i + 1 < n:
                    i += 2
                    continue
            else:
                if ch in ("'", '"', "`"):
                    quote = ch
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
                    if depth == 0:
                        i += 1
                        tuples.append((start, i))
                        break
            i += 1
    end_pos = tuples[-1][1] if tuples else 0
    return tuples, values_sql[end_pos:]


def _map_sqlite_error(exc):
    """Map sqlite3 exceptions to PyMySQL-named exceptions with MariaDB errnos."""
    msg = str(exc)
    low = msg.lower()
    if isinstance(exc, sqlite3.IntegrityError):
        if "foreign key" in low:
            return IntegrityError(1452, msg)
        if "check constraint" in low:
            return IntegrityError(4025, msg)
        return IntegrityError(1062, msg)
    if isinstance(exc, sqlite3.OperationalError):
        if "locked" in low or "busy" in low:
            return OperationalError(1205, msg)
        if "no such table" in low:
            return ProgrammingError(1146, msg)
        if "no such column" in low:
            return ProgrammingError(1054, msg)
        return OperationalError(2006, msg)
    if isinstance(exc, sqlite3.ProgrammingError):
        return ProgrammingError(1064, msg)
    if isinstance(exc, sqlite3.DataError):
        return DataError(1264, msg)
    return DatabaseError(1000, msg)


# ---- Fake MariaDB database, cursor, connection, server -----------------------

class FakeDatabase:
    """One named database backed by a temp SQLite file supporting multi-connection pools."""

    def __init__(self, name, directory):
        self.name = name
        self.path = os.path.join(directory, "%s.sqlite3" % re.sub(r"[^A-Za-z0-9_.-]", "_", name))
        self.lock = threading.Lock()
        self.tables = {}          # name -> {"pk": tuple, "autoinc": str|None, "autoinc_is_pk": bool}
        self.autoinc_next = {}    # table_name -> next int (>= 1)
        # Ensure file exists with WAL mode for smooth multi-connection concurrency.
        init_conn = sqlite3.connect(self.path, isolation_level=None)
        try:
            init_conn.execute("PRAGMA journal_mode=WAL")
            init_conn.execute("PRAGMA synchronous=OFF")
        finally:
            init_conn.close()

    def register_table(self, name, pk_cols, autoinc_col, autoinc_is_pk):
        with self.lock:
            self.tables[name] = {
                "pk": tuple(pk_cols),
                "autoinc": autoinc_col,
                "autoinc_is_pk": autoinc_is_pk,
            }
            if autoinc_col and name not in self.autoinc_next:
                self.autoinc_next[name] = 1

    def alloc_autoinc(self, table_name):
        with self.lock:
            val = self.autoinc_next.get(table_name, 1)
            self.autoinc_next[table_name] = val + 1
            return val

    def observe_autoinc(self, table_name, val):
        if val is None:
            return
        with self.lock:
            cur = self.autoinc_next.get(table_name, 1)
            if int(val) + 1 > cur:
                self.autoinc_next[table_name] = int(val) + 1

    def set_autoinc(self, table_name, next_val):
        with self.lock:
            cur = self.autoinc_next.get(table_name, 1)
            if int(next_val) > cur:
                self.autoinc_next[table_name] = int(next_val)

    def current_autoinc(self, table_name, sqlite_conn):
        info = self.tables.get(table_name)
        if not info or not info["autoinc"]:
            return None
        col = info["autoinc"]
        val = self.autoinc_next.get(table_name, 1)
        try:
            row = sqlite_conn.execute("SELECT MAX(`%s`) FROM `%s`" % (col, table_name)).fetchone()
            if row and row[0] is not None:
                val = max(val, int(row[0]) + 1)
        except sqlite3.Error:
            pass
        if info["autoinc_is_pk"]:
            try:
                row = sqlite_conn.execute("SELECT seq FROM sqlite_sequence WHERE name = ?", (table_name,)).fetchone()
                if row and row[0] is not None:
                    val = max(val, int(row[0]) + 1)
            except sqlite3.Error:
                pass
        return val


class FakeCursor:
    """PyMySQL-compatible cursor backed by SQLite with MariaDB SQL translation."""

    def __init__(self, conn):
        self._conn = conn
        self._rows = []
        self._pos = 0
        self.description = None
        self.rowcount = -1
        self.lastrowid = 0
        self._closed = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False

    def close(self):
        self._closed = True
        self._rows = []

    def _set_results(self, rows, description=None, rowcount=None):
        self._rows = list(rows)
        self._pos = 0
        self.description = description
        self.rowcount = len(self._rows) if rowcount is None else rowcount

    def _handle_info_schema(self, sql, params):
        """Serve `SELECT ... FROM information_schema.TABLES` with live table stats."""
        db = self._conn._db
        sqlite_conn = self._conn._sqlite
        # Extract optional TABLE_NAME filter from params or literal.
        tables = sorted(db.tables.keys())
        m_tname = re.search(r"TABLE_NAME\s*=\s*(?:'([^']+)'|\?)", sql, re.IGNORECASE)
        filter_table = None
        if m_tname:
            if m_tname.group(1):
                filter_table = m_tname.group(1)
            elif params:
                # Pick last string param matching a known table or the second param when schema+table passed.
                p_list = list(params.values()) if isinstance(params, dict) else list(params)
                for p in reversed(p_list):
                    if isinstance(p, str) and p in db.tables:
                        filter_table = p
                        break
                if filter_table is None and p_list:
                    filter_table = str(p_list[-1])
        if filter_table is not None:
            tables = [t for t in tables if t == filter_table]

        # Compute per-table metrics.
        table_rows_data = []
        for t in tables:
            count_row = sqlite_conn.execute("SELECT COUNT(*) FROM `%s`" % t).fetchone()
            n_rows = int(count_row[0]) if count_row else 0
            # Approximate InnoDB data + index bytes so size() grows/shrinks with live rows.
            data_bytes = 0
            if n_rows > 0:
                cols = [r[1] for r in sqlite_conn.execute("PRAGMA table_info(`%s`)" % t).fetchall()]
                if cols:
                    expr = " + ".join("COALESCE(LENGTH(CAST(`%s` AS BLOB)), 0)" % c for c in cols)
                    b_row = sqlite_conn.execute("SELECT COALESCE(SUM(%s), 0) FROM `%s`" % (expr, t)).fetchone()
                    data_bytes = int(b_row[0]) + n_rows * 32
            index_bytes = n_rows * 16
            auto_inc = db.current_autoinc(t, sqlite_conn)
            table_rows_data.append({
                "TABLE_SCHEMA": db.name,
                "TABLE_NAME": t,
                "TABLE_ROWS": n_rows,
                "DATA_LENGTH": data_bytes,
                "INDEX_LENGTH": index_bytes,
                "DATA_FREE": 0,
                "AUTO_INCREMENT": auto_inc,
            })

        # Evaluate aggregate or column projection over the virtual rows in a temp memory DB.
        mem = sqlite3.connect(":memory:")
        try:
            mem.execute(
                "CREATE TABLE tables ("
                "TABLE_SCHEMA TEXT, TABLE_NAME TEXT, TABLE_ROWS INTEGER, "
                "DATA_LENGTH INTEGER, INDEX_LENGTH INTEGER, DATA_FREE INTEGER, AUTO_INCREMENT INTEGER)"
            )
            for row in table_rows_data:
                mem.execute(
                    "INSERT INTO tables VALUES (?, ?, ?, ?, ?, ?, ?)",
                    (
                        row["TABLE_SCHEMA"], row["TABLE_NAME"], row["TABLE_ROWS"],
                        row["DATA_LENGTH"], row["INDEX_LENGTH"], row["DATA_FREE"], row["AUTO_INCREMENT"],
                    ),
                )
            proj_sql = re.sub(r"\binformation_schema\s*\.\s*tables\b", "tables", sql, flags=re.IGNORECASE)
            proj_sql = re.sub(r"\bDATABASE\s*\(\s*\)", "'%s'" % db.name.replace("'", "''"), proj_sql, flags=re.IGNORECASE)
            cur = mem.execute(proj_sql, params or ())
            rows = cur.fetchall()
            self._set_results(rows, cur.description, len(rows))
        finally:
            mem.close()
        return self.rowcount

    def _inject_non_pk_autoinc(self, table_name, sql, bound):
        """For tables with non-PK AUTO_INCREMENT (`ignores.seq`, `follows.seq`), inject missing values."""
        info = self._conn._db.tables.get(table_name)
        if not info or not info["autoinc"] or info["autoinc_is_pk"]:
            return sql, bound, None
        acol = info["autoinc"]
        m_head = _RE_INSERT_HEAD.match(sql)
        if not m_head:
            return sql, bound, None
        raw_cols = [c.strip().strip("`") for c in m_head.group(2).split(",")]
        values_part = sql[m_head.end():]
        tuples, suffix = _split_value_tuples(values_part)
        if not tuples:
            return sql, bound, None

        if acol in raw_cols:
            # Explicit column present; observe values after execution or from params.
            idx_in_cols = raw_cols.index(acol)
            if isinstance(bound, tuple) and bound:
                ncols = len(raw_cols)
                if len(bound) == ncols * len(tuples):
                    for r in range(len(tuples)):
                        val = bound[r * ncols + idx_in_cols]
                        if val is not None:
                            self._conn._db.observe_autoinc(table_name, val)
            return sql, bound, None

        # Append `acol` to column list and insert allocated integer into every VALUES tuple.
        allocs = [self._conn._db.alloc_autoinc(table_name) for _ in tuples]
        new_tuples = []
        for (start, end), val in zip(tuples, allocs):
            inner = values_part[start + 1:end - 1].rstrip()
            new_tuples.append("(%s, %d)" % (inner, val))
        new_cols = "%s, `%s`" % (m_head.group(2).rstrip(), acol)
        prefix_kind = sql[:m_head.start(2)]
        rebuilt = "%s%s) VALUES %s%s" % (prefix_kind, new_cols, ", ".join(new_tuples), suffix)
        return rebuilt, bound, allocs[-1]

    def execute(self, query, args=None):
        if self._closed or self._conn._closed:
            raise InterfaceError(0, "connection is closed")
        self._conn._server.record_sql(self._conn._db.name, query, args)
        self._conn._check_faults(query)

        # Normalize query and check special MariaDB control statements.
        raw_sql = query.strip()
        if not raw_sql:
            self._set_results([], None, 0)
            return 0

        if _RE_CREATE_DB.match(raw_sql):
            m = _RE_CREATE_DB.match(raw_sql)
            self._conn._server.ensure_database(m.group(1))
            self._set_results([], None, 1)
            return 1

        if _RE_USE_DB.match(raw_sql):
            m = _RE_USE_DB.match(raw_sql)
            self._conn._switch_database(m.group(1))
            self._set_results([], None, 0)
            return 0

        m_fk = _RE_SET_FK.match(raw_sql)
        if m_fk:
            mode = "ON" if int(m_fk.group(1)) else "OFF"
            self._conn._sqlite.execute("PRAGMA foreign_keys = %s" % mode)
            self._set_results([], None, 0)
            return 0

        m_mode = _RE_SET_SQL_MODE.match(raw_sql)
        if m_mode:
            self._conn.sql_mode = m_mode.group(1).strip().strip("'\"")
            self._set_results([], None, 0)
            return 0

        if _RE_SET_ANY.match(raw_sql):
            self._set_results([], None, 0)
            return 0

        if _RE_START_TX.match(raw_sql):
            if not self._conn._sqlite.in_transaction:
                self._conn._sqlite.execute("BEGIN IMMEDIATE")
            self._set_results([], None, 0)
            return 0

        if _RE_COMMIT.match(raw_sql):
            self._conn.commit()
            self._set_results([], None, 0)
            return 0

        if _RE_ROLLBACK.match(raw_sql):
            self._conn.rollback()
            self._set_results([], None, 0)
            return 0

        if _RE_SELECT_DB.match(raw_sql):
            self._set_results([(self._conn._db.name,)], (("DATABASE()",),), 1)
            return 1

        if _RE_SHOW_TABLES.match(raw_sql):
            rows = self._conn._sqlite.execute(
                "SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' ORDER BY name"
            ).fetchall()
            self._set_results(rows, (("Tables",),), len(rows))
            return len(rows)

        m_cols = _RE_SHOW_COLUMNS.match(raw_sql)
        if m_cols:
            tbl = m_cols.group(1)
            rows = self._conn._sqlite.execute("PRAGMA table_info(`%s`)" % tbl).fetchall()
            out_rows = [(r[1], r[2], "NO" if r[3] else "YES", "PRI" if r[5] else "", r[4], "") for r in rows]
            desc = tuple((c,) for c in ("Field", "Type", "Null", "Key", "Default", "Extra"))
            self._set_results(out_rows, desc, len(out_rows))
            return len(out_rows)

        m_addcol = _RE_ALTER_ADD_COL.match(raw_sql)
        if m_addcol:
            tbl, col_name, rest = m_addcol.groups()
            rest = re.sub(r"\bCHARACTER\s+SET\s+[A-Za-z0-9_]+\b", "", rest, flags=re.IGNORECASE)
            rest = re.sub(r"\bCOLLATE\s+[A-Za-z0-9_]+\b", "", rest, flags=re.IGNORECASE)
            rest = re.sub(r"\b(?:TINYINT|SMALLINT|MEDIUMINT|BIGINT|INT)\b", "INTEGER", rest, flags=re.IGNORECASE)
            rest = re.sub(r"\b(?:TINYBLOB|MEDIUMBLOB|LONGBLOB)\b", "BLOB", rest, flags=re.IGNORECASE)
            rest = re.sub(r"\b(?:TINYTEXT|MEDIUMTEXT|LONGTEXT)\b", "TEXT", rest, flags=re.IGNORECASE)
            rest = re.sub(r"\s+", " ", rest).strip()
            self._conn._ensure_tx()
            try:
                self._conn._sqlite.execute("ALTER TABLE `%s` ADD COLUMN `%s` %s" % (tbl, col_name, rest))
            except sqlite3.Error as exc:
                raise _map_sqlite_error(exc) from exc
            self._set_results([], None, 0)
            return 0

        m_status = _RE_SHOW_TABLE_STATUS.match(raw_sql)
        if m_status:
            pat = m_status.group(1)
            if pat is None and args:
                pat = args[0] if isinstance(args, (tuple, list)) else args
            names = sorted(self._conn._db.tables.keys())
            if pat:
                rx = re.compile("^" + re.escape(pat).replace(r"\%", ".*").replace(r"\_", ".") + "$")
                names = [n for n in names if rx.match(n)]
            desc = tuple((c,) for c in (
                "Name", "Engine", "Version", "Row_format", "Rows", "Avg_row_length",
                "Data_length", "Max_data_length", "Index_length", "Data_free", "Auto_increment",
            ))
            out_rows = []
            for t in names:
                n_rows = int(self._conn._sqlite.execute("SELECT COUNT(*) FROM `%s`" % t).fetchone()[0])
                ai = self._conn._db.current_autoinc(t, self._conn._sqlite)
                out_rows.append((t, "InnoDB", 10, "Dynamic", n_rows, 0, n_rows * 64, 0, n_rows * 16, 0, ai))
            self._set_results(out_rows, desc, len(out_rows))
            return len(out_rows)

        m_trunc = _RE_TRUNCATE.match(raw_sql)
        if m_trunc:
            tbl = m_trunc.group(1)
            self._conn._ensure_tx()
            cur = self._conn._sqlite.execute("DELETE FROM `%s`" % tbl)
            with self._conn._db.lock:
                self._conn._db.autoinc_next[tbl] = 1
            self._set_results([], None, cur.rowcount)
            return cur.rowcount

        m_alt = _RE_ALTER_AUTOINC.match(raw_sql)
        if m_alt:
            tbl = m_alt.group(1)
            tok = m_alt.group(2)
            if tok in ("?", "%s"):
                val = int(args[0]) if isinstance(args, (tuple, list)) else int(args)
            else:
                val = int(tok)
            self._conn._db.set_autoinc(tbl, val)
            info = self._conn._db.tables.get(tbl)
            if info and info["autoinc_is_pk"]:
                seq_val = max(0, val - 1)
                cur = self._conn._sqlite.execute(
                    "UPDATE sqlite_sequence SET seq = MAX(seq, ?) WHERE name = ?", (seq_val, tbl)
                )
                if cur.rowcount == 0:
                    self._conn._sqlite.execute(
                        "INSERT INTO sqlite_sequence (name, seq) VALUES (?, ?)", (tbl, seq_val)
                    )
            self._set_results([], None, 0)
            return 0

        # DDL: CREATE TABLE
        if re.match(r"^\s*CREATE\s+TABLE\b", raw_sql, re.IGNORECASE):
            translated = _translate_create_table(raw_sql)
            if translated is not None:
                tbl, pk_cols, autoinc_col, autoinc_is_pk, stmts = translated
                try:
                    for stmt in stmts:
                        self._conn._sqlite.execute(stmt)
                except sqlite3.Error as exc:
                    raise _map_sqlite_error(exc) from exc
                self._conn._db.register_table(tbl, pk_cols, autoinc_col, autoinc_is_pk)
                self._set_results([], None, 0)
                return 0

        # Convert placeholders once for regular SQL statements.
        sql, bound = _convert_placeholders(raw_sql, args)

        if _RE_INFO_SCHEMA.search(sql):
            return self._handle_info_schema(sql, bound)

        # MariaDB DML idioms -> SQLite equivalents.
        sql = _RE_FOR_UPDATE.sub("", sql)
        sql = _RE_INSERT_IGNORE.sub(r"\1 OR IGNORE \2", sql)
        sql = _RE_UINT64_LIMIT.sub("LIMIT -1", sql)
        sql = _RE_CHAR_LEN.sub("LENGTH(", sql)

        # DELETE FROM tbl [WHERE ...] [ORDER BY ...] LIMIT ...
        m_del = _RE_DELETE_LIMIT.match(sql)
        if m_del:
            tbl, where_part, order_part, limit_part = m_del.groups()
            sub = "SELECT rowid FROM `%s`" % tbl
            if where_part:
                sub += " WHERE " + where_part
            if order_part:
                sub += " ORDER BY " + order_part
            sub += " LIMIT " + limit_part
            sql = "DELETE FROM `%s` WHERE rowid IN (%s)" % (tbl, sub)

        # INSERT-specific translations: non-PK AUTO_INCREMENT + ON DUPLICATE KEY UPDATE.
        alloc_last = None
        m_ins = _RE_INSERT_HEAD.match(sql)
        if m_ins:
            tbl = m_ins.group(1)
            sql, bound, alloc_last = self._inject_non_pk_autoinc(tbl, sql, bound)
            info = self._conn._db.tables.get(tbl)
            pk_cols = info["pk"] if info else ()
            sql = _rewrite_on_duplicate_key(sql, tbl, pk_cols)

        if _RE_WRITE_SQL.match(sql):
            self._conn._ensure_tx()

        try:
            cur = self._conn._sqlite.execute(sql, bound)
        except sqlite3.Error as exc:
            raise _map_sqlite_error(exc) from exc

        if cur.description is not None:
            rows = cur.fetchall()
            self._set_results(rows, cur.description, len(rows))
        else:
            self._set_results([], None, cur.rowcount)
            if alloc_last is not None:
                self.lastrowid = alloc_last
                self._conn._last_insert_id = alloc_last
            elif m_ins and cur.lastrowid:
                self.lastrowid = int(cur.lastrowid)
                self._conn._last_insert_id = self.lastrowid
                tbl = m_ins.group(1)
                info = self._conn._db.tables.get(tbl)
                if info and info["autoinc"]:
                    self._conn._db.observe_autoinc(tbl, self.lastrowid)
        return self.rowcount

    def executemany(self, query, args_seq):
        total = 0
        for item in args_seq:
            rc = self.execute(query, item)
            if rc and rc > 0:
                total += rc
        self.rowcount = total
        return total

    def fetchone(self):
        if self._pos >= len(self._rows):
            return None
        row = self._rows[self._pos]
        self._pos += 1
        return row

    def fetchmany(self, size=1):
        end = self._pos + max(0, int(size))
        chunk = self._rows[self._pos:end]
        self._pos = min(len(self._rows), end)
        return chunk

    def fetchall(self):
        rest = self._rows[self._pos:]
        self._pos = len(self._rows)
        return rest

    def __iter__(self):
        while self._pos < len(self._rows):
            yield self._rows[self._pos]
            self._pos += 1


class FakeConnection:
    """PyMySQL-compatible connection backed by a FakeDatabase."""

    def __init__(self, server, db, config=None):
        self._server = server
        self._db = db
        self.config = config
        self._autocommit = False
        self._closed = False
        self._last_insert_id = 0
        self.sql_mode = ""
        self.ping_count = 0
        self.commit_count = 0
        self.rollback_count = 0
        self.fail_ping = False
        self._sqlite = self._open_sqlite(db.path)

    def _open_sqlite(self, path):
        conn = sqlite3.connect(path, isolation_level=None, timeout=5.0, check_same_thread=False)
        conn.execute("PRAGMA foreign_keys = ON")
        conn.execute("PRAGMA busy_timeout = 5000")
        conn.create_function("LAST_INSERT_ID", 0, lambda: self._last_insert_id)
        conn.create_function("CHAR_LENGTH", 1, lambda s: None if s is None else len(s))
        conn.create_function("GREATEST", 2, lambda a, b: None if a is None or b is None else max(a, b))
        conn.create_function("LEAST", 2, lambda a, b: None if a is None or b is None else min(a, b))
        return conn

    def select_db(self, name):
        if self._closed:
            raise InterfaceError(0, "connection closed")
        if not self._server.has_database(name):
            raise OperationalError(1049, "Unknown database '%s'" % name)
        self._switch_database(name)

    def _switch_database(self, name):
        self.rollback()
        self._sqlite.close()
        self._db = self._server.ensure_database(name)
        self._sqlite = self._open_sqlite(self._db.path)

    def _ensure_tx(self):
        if not self._autocommit and not self._sqlite.in_transaction:
            self._sqlite.execute("BEGIN IMMEDIATE")

    def _check_faults(self, query):
        exc = self._server.match_fault(query)
        if exc is not None:
            raise exc

    def autocommit(self, value):
        self._autocommit = bool(value)

    def ping(self, reconnect=False):
        self.ping_count += 1
        if self._closed:
            raise InterfaceError(0, "connection closed")
        if self.fail_ping or self._server.ping_error is not None:
            err = self._server.ping_error or OperationalError(2006, "MariaDB server has gone away")
            raise err

    def cursor(self):
        if self._closed:
            raise InterfaceError(0, "connection closed")
        return FakeCursor(self)

    def commit(self):
        if self._closed:
            raise InterfaceError(0, "connection closed")
        self.commit_count += 1
        if self._server.commit_error is not None:
            raise self._server.commit_error
        if self._sqlite.in_transaction:
            self._sqlite.execute("COMMIT")

    def rollback(self):
        if self._closed:
            return
        self.rollback_count += 1
        if self._server.rollback_error is not None:
            raise self._server.rollback_error
        if self._sqlite.in_transaction:
            self._sqlite.execute("ROLLBACK")

    def close(self):
        if not self._closed:
            self._closed = True
            try:
                if self._sqlite.in_transaction:
                    self._sqlite.execute("ROLLBACK")
            except sqlite3.Error:
                pass
            self._sqlite.close()


class FakeMariaDbServer:
    """In-process fake MariaDB server managing named databases and programmable faults."""

    def __init__(self, precreated=("ants_hub", "ants_analytics", "ants_server")):
        self._dir = tempfile.mkdtemp(prefix="ants_fake_mariadb_")
        self._lock = threading.Lock()
        self._dbs = {}
        self.connections = []
        self.recorded_sql = []         # list of (db_name, sql, args)
        self.connect_errors = []       # FIFO queue of exceptions raised on connect
        self.write_error = None        # exception raised on any write statement
        self.commit_error = None       # exception raised on commit()
        self.rollback_error = None     # exception raised on rollback()
        self.ping_error = None         # exception raised on ping()
        self.query_faults = []         # list of (compiled_regex, exc)
        for name in precreated:
            self.ensure_database(name)

    def ensure_database(self, name):
        with self._lock:
            db = self._dbs.get(name)
            if db is None:
                db = FakeDatabase(name, self._dir)
                self._dbs[name] = db
            return db

    def has_database(self, name):
        with self._lock:
            return name in self._dbs

    def connect(self, config):
        with self._lock:
            if self.connect_errors:
                raise self.connect_errors.pop(0)
            db_name = config.database if hasattr(config, "database") else str(config)
            if not db_name:
                db = self._dbs.get("__server__")
                if db is None:
                    db = FakeDatabase("__server__", self._dir)
                    self._dbs["__server__"] = db
            else:
                db = self._dbs.get(db_name)
            if db is None:
                raise OperationalError(1049, "Unknown database '%s'" % db_name)
            conn = FakeConnection(self, db, config=config)
            self.connections.append(conn)
            return conn

    def record_sql(self, db_name, sql, args):
        with self._lock:
            self.recorded_sql.append((db_name, sql, args))

    def match_fault(self, query):
        if self.write_error is not None and (_RE_WRITE_SQL.match(query) or _RE_FOR_UPDATE.search(query)):
            return self.write_error
        for pattern, exc in self.query_faults:
            if pattern.search(query):
                return exc
        return None

    @contextlib.contextmanager
    def refusing_writes(self, exc=None):
        prev = self.write_error
        self.write_error = exc or OperationalError(1205, "Lock wait timeout exceeded")
        try:
            yield
        finally:
            self.write_error = prev

    def sql_matching(self, pattern):
        rx = re.compile(pattern, re.IGNORECASE)
        with self._lock:
            return [(db, sql) for db, sql, _ in self.recorded_sql if rx.search(sql)]

    def raw_sqlite(self, db_name):
        """Open a direct read-write sqlite3 connection to `db_name` for test assertions/tampering."""
        db = self.ensure_database(db_name)
        conn = sqlite3.connect(db.path, isolation_level=None)
        conn.execute("PRAGMA foreign_keys = ON")
        return conn

    def close(self):
        for conn in list(self.connections):
            conn.close()
        self.connections.clear()
        shutil.rmtree(self._dir, ignore_errors=True)
