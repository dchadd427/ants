"""Consume referee results only. No client-facing result submission."""
import asyncio
import contextlib
import json
import logging
import sqlite3

from . import http, nickrules
from .store import StoreError
from .store.mariadb_conn import map_db_errors

PATH = "/hub/bot-challenge/leaderboard"
OPPONENTS = {"1v1": 1200, "2v2": 1200, "1v2": 1350}
MAPS = ("TREASURE.LVL", "ISLANDS.LVL")
VALID_BRACKETS = frozenset(
    [f"{fmt}|all" for fmt in OPPONENTS]
    + [f"all|{m}" for m in MAPS]
    + [f"{fmt}|{m}" for fmt in OPPONENTS for m in MAPS]
)


@contextlib.contextmanager
def transaction(store):
    """Share queries across the two DB-API drivers, including row locking on InnoDB."""
    pool = getattr(store, "_pool", None)
    with (pool.transaction() if pool else store.transaction()) as conn:
        if not pool:
            store.ensure_challenges()
        with contextlib.closing((conn if pool else store.db).cursor()) as cursor:
            def query(sql, *args):
                if pool:
                    sql = sql.replace("?", "%s")
                else:
                    sql = sql.replace(" FOR UPDATE", "")
                cursor.execute(sql, args)
                return cursor
            yield query


def _has_table(store, name):
    pool = getattr(store, "_pool", None)
    if pool is not None:
        with pool.transaction() as conn:
            with contextlib.closing(conn.cursor()) as cur:
                cur.execute("SHOW TABLES")
                return name.lower() in {str(r[0]).lower() for r in cur.fetchall()}
    return store.db.execute(
        "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?", (name,)
    ).fetchone() is not None


def _preferred_display_name(query, has_nicknames, account, fallback):
    if not has_nicknames:
        return fallback
    row = query("SELECT nick, tag FROM nicknames WHERE account = ?", account).fetchone()
    if row:
        return nickrules.shown(row[0], row[1] or "")
    return fallback


@map_db_errors
def remember_name(store, account, name, now):
    # Bind the exact signed game name (including a clan tag) at issue time.
    # A later claimant cannot inherit the previous owner's matches.
    with transaction(store) as query:
        row = query("SELECT account FROM challenge_names WHERE name = ? FOR UPDATE", name).fetchone()
        if not row or row[0] != account:
            query("REPLACE INTO challenge_names (name, account, issued) VALUES (?, ?, ?)", name, account, now)
        player = query("SELECT name FROM challenge_players WHERE account = ? FOR UPDATE", account).fetchone()
        if player and player[0] != name:
            query("UPDATE challenge_players SET name = ? WHERE account = ?", name, account)


@map_db_errors
def sync_player_name(store, account, name):
    """Update an existing Bot Challenge leaderboard display name without eagerly creating challenge tables."""
    if not name or not _has_table(store, "challenge_players"):
        return
    with transaction(store) as query:
        player = query("SELECT name FROM challenge_players WHERE account = ? FOR UPDATE", account).fetchone()
        if player and player[0] != name:
            query("UPDATE challenge_players SET name = ? WHERE account = ?", name, account)


def _challenge_format_and_valid(seats, rows, won):
    if type(won) is not bool:
        return None
    humans = [s for s in seats if not s.get("bot")]
    bots = [s for s in seats if s.get("bot")]
    if not humans or not bots:
        return None
    if any(not s.get("name") or s.get("winner") is not won for s in humans):
        return None
    if any(s["bot"] != "Hard" for s in bots):
        return None
    n_h, n_b = len(humans), len(bots)
    if (n_h, n_b) == (1, 1):
        return "1v1" if bots[0].get("winner") is (not won) else None
    seat_ids = {s.get("seat") for s in seats}
    if len(seat_ids) != len(seats) or None in seat_ids or len(rows) != 2:
        return None
    row_sets = [frozenset(r.get("seats", ())) for r in rows]
    if (n_h, n_b) in ((1, 2), (2, 2)):
        if any(s.get("winner") is not (not won) for s in bots):
            return None
        sides = {frozenset(s.get("seat") for s in humans), frozenset(s.get("seat") for s in bots)}
        return f"{n_h}v{n_b}" if set(row_sets) == sides else None
    if (n_h, n_b) == (1, 3):
        if any(len(rs) != 2 for rs in row_sets) or (row_sets[0] & row_sets[1]) or (row_sets[0] | row_sets[1]) != seat_ids:
            return None
        human_seat = humans[0]["seat"]
        human_side = row_sets[0] if human_seat in row_sets[0] else row_sets[1]
        for s in bots:
            expected = won if s["seat"] in human_side else (not won)
            if s.get("winner") is not expected:
                return None
        return "2v2"
    return None


FORFEIT_MIN_TURNS = 200
FORFEIT_MIN_SECONDS = 10


def _is_human_forfeit(match, humans, won):
    if match.get("result") != "cut" or won is not False:
        return False
    turns = match.get("turns")
    seconds = match.get("seconds")
    if isinstance(turns, int) and not isinstance(turns, bool) and turns < FORFEIT_MIN_TURNS:
        return False
    if isinstance(seconds, (int, float)) and not isinstance(seconds, bool) and seconds < FORFEIT_MIN_SECONDS:
        return False
    quitter = match.get("quitter")
    human_seats = {s.get("seat") for s in humans if s.get("seat") is not None}
    return (quitter is not None and quitter in human_seats) or any(s.get("left") is True for s in humans)


def record(store, match):
    if match.get("bot_challenge") is not True:
        return False
    if match.get("map") not in ("TREASURE.LVL", "ISLANDS.LVL") or match.get("bot_tier") != "Hard":
        return False
    seats = match.get("seats", [])
    humans = [s for s in seats if not s.get("bot")]
    won = match.get("human_won")
    result = match.get("result")
    if result != "decided" and not _is_human_forfeit(match, humans, won):
        return False
    fmt = _challenge_format_and_valid(seats, match.get("rows", []), won)
    if fmt not in OPPONENTS or match.get("format") != fmt:
        return False
    has_nicknames = _has_table(store, "nicknames")
    with transaction(store) as query:
        if query("SELECT 1 FROM challenge_matches WHERE match_id = ?", match["id"]).fetchone():
            return False
        players = {}
        for name in sorted(s["name"] for s in humans):
            owner = query("SELECT account FROM challenge_names WHERE name = ? AND issued <= ? FOR UPDATE",
                          name, match["ended"]).fetchone()
            if not owner or owner[0] in players:
                return False
            players[owner[0]] = name
        query("INSERT INTO challenge_matches (match_id, bot_tier, map_name, mode, human_won, ended, match_format) "
              "VALUES (?, ?, ?, ?, ?, ?, ?)", match["id"], match["bot_tier"], match["map"], match["mode"],
              int(won), match["ended"], fmt)
        for account, name in sorted(players.items()):
            shown_name = _preferred_display_name(query, has_nicknames, account, name)
            update_rating(query, account, shown_name, won, OPPONENTS[fmt], fmt, match["map"])
        return True


def _apply_elo(rating, wins, losses, streak, won, opponent):
    expected = 1 / (1 + 10 ** ((opponent - rating) / 400))
    rating = round(rating + 24 * (int(won) - expected))
    return rating, wins + int(won), losses + int(not won), streak + 1 if won else 0


def _parse_splits(raw):
    if not raw or not isinstance(raw, str):
        return {}
    try:
        data = json.loads(raw)
    except (ValueError, TypeError):
        return {}
    return data if isinstance(data, dict) else {}


def update_rating(query, account, name, won, opponent, fmt=None, map_name=None):
    row = query(
        "SELECT bot_challenge_rating, wins, losses, streak, splits_json FROM challenge_players WHERE account = ? FOR UPDATE",
        account).fetchone()
    rating, wins, losses, streak, raw_splits = row if row else (1200, 0, 0, 0, "{}")
    rating, wins, losses, streak = _apply_elo(rating, wins, losses, streak, won, opponent)
    splits = _parse_splits(raw_splits)
    keys = []
    if fmt in OPPONENTS:
        keys.append(f"{fmt}|all")
    if map_name in MAPS:
        keys.append(f"all|{map_name}")
    if fmt in OPPONENTS and map_name in MAPS:
        keys.append(f"{fmt}|{map_name}")
    for key in keys:
        cur = splits.get(key)
        if isinstance(cur, list) and len(cur) == 4 and all(isinstance(v, int) for v in cur):
            sr, sw, sl, ss = cur
        else:
            sr, sw, sl, ss = 1200, 0, 0, 0
        splits[key] = list(_apply_elo(sr, sw, sl, ss, won, opponent))
    encoded = json.dumps(splits, separators=(",", ":"), sort_keys=True) if splits else "{}"
    query(
        "REPLACE INTO challenge_players (account, name, bot_challenge_rating, wins, losses, streak, splits_json) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)",
        account, name, rating, wins, losses, streak, encoded)


@map_db_errors
def leaderboard(store, pic_of=None):
    def _player_row(account, name, rating, w, l, s):
        row = dict(name=name, bot_challenge_rating=rating, wins=w, losses=l, streak=s)
        if pic_of is not None:
            pic = pic_of(account)
            if pic:
                row["pic"] = pic
        return row

    with transaction(store) as query:
        players = [_player_row(account, name, rating, w, l, s)
                   for account, name, rating, w, l, s in query(
                       "SELECT account, name, bot_challenge_rating, wins, losses, streak FROM challenge_players "
                       "ORDER BY bot_challenge_rating DESC, wins DESC, name, account LIMIT 50").fetchall()]
        groups = query("SELECT bot_tier, map_name, mode, match_format, COUNT(*), SUM(human_won) "
                       "FROM challenge_matches GROUP BY bot_tier, map_name, mode, match_format "
                       "ORDER BY bot_tier, map_name, mode, match_format").fetchall()
        bots = [dict(bot_tier=t, map=m, mode=mode, format=fmt, wins=n-int(w), losses=int(w),
                     win_rate=round(100 * (n-int(w)) / n, 1)) for t, m, mode, fmt, n, w in groups]
        buckets = {}
        for account, name, raw_splits in query(
                "SELECT account, name, splits_json FROM challenge_players WHERE splits_json != '{}'").fetchall():
            for key, stats in _parse_splits(raw_splits).items():
                if key not in VALID_BRACKETS:
                    continue
                if not (isinstance(stats, list) and len(stats) == 4 and all(isinstance(v, int) for v in stats)):
                    continue
                r, w, l, s = stats
                if w + l <= 0:
                    continue
                buckets.setdefault(key, []).append((r, w, name, account, l, s))
        brackets = {}
        for key in sorted(buckets):
            rows = sorted(buckets[key], key=lambda item: (-item[0], -item[1], item[2], item[3]))[:50]
            brackets[key] = [
                _player_row(account, name, r, w, l, s)
                for r, w, name, account, l, s in rows
            ]
        result = dict(players=players, bots=bots)
        if brackets:
            result["brackets"] = brackets
        return result


async def serve(hub, request):
    if request.method != "GET":
        raise http.HttpError(405, "method")
    try:
        pic_of = None
        chat = getattr(hub, "chat", None)
        pictures = getattr(chat, "pictures", None)
        if pictures is not None and chat is not None and hasattr(chat, "ref"):
            if hasattr(hub, "ensure_secret_async"):
                await hub.ensure_secret_async()
            if getattr(pictures, "seen", None) is None:
                if hasattr(pictures, "first_look_async") and getattr(hub, "db_adapter", None) is not None:
                    await pictures.first_look_async(hub.run_db)
                elif hasattr(pictures, "first_look"):
                    await hub.run_db(pictures.first_look)
            cache = getattr(pictures, "cache", None)
            marks = getattr(pictures, "marks", None)
            if isinstance(cache, dict) and isinstance(marks, dict):
                cache_snap, marks_snap, ref_fn = dict(cache), dict(marks), chat.ref
                pic_of = lambda acct: None if ref_fn(acct) in marks_snap else cache_snap.get(ref_fn(acct))
            elif hasattr(pictures, "name_of"):
                pic_of = lambda acct: pictures.name_of(chat.ref(acct))
        return http.response(200, await hub.run_db(leaderboard, hub.store, pic_of))
    except (StoreError, sqlite3.Error):
        return http.response(503, {"error": "unavailable"})


async def collect(spec, since):
    from .shards import fetch_json
    offset = 0
    matches = []
    while True:
        path = "/history?bot_challenge=1&limit=100&offset=%d" % offset
        answer = await fetch_json(spec.host, spec.replay_port, path, 512 * 1024)
        if not answer or answer[0] != 200:
            return []
        page = answer[1]
        rows = page["history"]
        matches.extend(rows)
        offset += len(rows)
        if not rows or offset >= page["count"] or rows[-1]["ended"] < since:
            return [m for m in matches if m["ended"] >= since]
        await asyncio.sleep(0.5)


async def poll(hub):
    # Overlap the history feeder's delayed indexing. Reconcile all pages on restart.
    from .shards import DEFAULT_SINGLE_SHARD
    since = {}
    recent = set()
    while True:
        await asyncio.sleep(15)
        directory = hub.shards.directory
        results = []
        try:
            updated = {}
            for spec in (directory.specs if directory else (DEFAULT_SINGLE_SHARD,)):
                rows = await collect(spec, since.get(spec.id, 0))
                if rows:
                    updated[spec.id] = rows[0]["ended"] - 3600
                    results.extend(rows)
            for match in sorted(results, key=lambda m: (m["ended"], m["id"])):
                if match["id"] not in recent:
                    await hub.run_db(record, hub.store, match)
            recent = {m["id"] for m in results}
            since.update(updated)
        except Exception:
            logging.getLogger(__name__).warning("Bot challenge sync failed, retrying")
