"""Consume referee results only. No client-facing result submission."""
import asyncio
import contextlib
import logging
import sqlite3

from . import http
from .store import StoreError
from .store.mariadb_conn import map_db_errors

PATH = "/hub/bot-challenge/leaderboard"
OPPONENTS = {"1v1": 1200, "2v2": 1200, "1v2": 1350}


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


@map_db_errors
def remember_name(store, account, name, now):
    # Bind the exact signed game name (including a clan tag) at issue time.
    # A later claimant cannot inherit the previous owner's matches.
    with transaction(store) as query:
        row = query("SELECT account FROM challenge_names WHERE name = ? FOR UPDATE", name).fetchone()
        if not row or row[0] != account:
            query("REPLACE INTO challenge_names (name, account, issued) VALUES (?, ?, ?)", name, account, now)


def record(store, match):
    if match.get("bot_challenge") is not True or match.get("result") != "decided":
        return False
    if match.get("map") not in ("TREASURE.LVL", "ISLANDS.LVL") or match.get("bot_tier") != "Hard":
        return False
    seats = match.get("seats", [])
    humans = [s for s in seats if not s.get("bot")]
    bots = [s for s in seats if s.get("bot")]
    fmt = f"{len(humans)}v{len(bots)}"
    won = match.get("human_won")
    if (fmt not in OPPONENTS or match.get("format") != fmt or type(won) is not bool
            or any(not s.get("name") or s.get("winner") is not won for s in humans)
            or any(s["bot"] != "Hard" or s.get("winner") is not (not won) for s in bots)):
        return False
    if len(seats) > 2:
        sides = {frozenset(s.get("seat") for s in team) for team in (humans, bots)}
        rows = match.get("rows", [])
        if (len({s.get("seat") for s in seats}) != len(seats) or len(rows) != 2
                or sides != {frozenset(r["seats"]) for r in rows}):
            return False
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
            update_rating(query, account, name, won, OPPONENTS[fmt])
        return True


def update_rating(query, account, name, won, opponent):
    rating, wins, losses, streak = query(
        "SELECT bot_challenge_rating, wins, losses, streak FROM challenge_players WHERE account = ? FOR UPDATE",
        account).fetchone() or (1200, 0, 0, 0)
    expected = 1 / (1 + 10 ** ((opponent - rating) / 400))
    rating = round(rating + 24 * (int(won) - expected))
    query("REPLACE INTO challenge_players (account, name, bot_challenge_rating, wins, losses, streak) VALUES (?, ?, ?, ?, ?, ?)",
          account, name, rating, wins + int(won), losses + int(not won), streak + 1 if won else 0)


@map_db_errors
def leaderboard(store):
    with transaction(store) as query:
        players = [dict(name=name, bot_challenge_rating=rating, wins=w, losses=l, streak=s)
                   for name, rating, w, l, s in query(
                       "SELECT name, bot_challenge_rating, wins, losses, streak FROM challenge_players "
                       "ORDER BY bot_challenge_rating DESC, wins DESC, name, account LIMIT 50").fetchall()]
        groups = query("SELECT bot_tier, map_name, mode, match_format, COUNT(*), SUM(human_won) "
                       "FROM challenge_matches GROUP BY bot_tier, map_name, mode, match_format "
                       "ORDER BY bot_tier, map_name, mode, match_format").fetchall()
        bots = [dict(bot_tier=t, map=m, mode=mode, format=fmt, wins=n-int(w), losses=int(w),
                     win_rate=round(100 * (n-int(w)) / n, 1)) for t, m, mode, fmt, n, w in groups]
        return dict(players=players, bots=bots)


async def serve(hub, request):
    if request.method != "GET":
        raise http.HttpError(405, "method")
    try:
        return http.response(200, await hub.run_db(leaderboard, hub.store))
    except (StoreError, sqlite3.Error):
        return http.response(503, {"error": "unavailable"})


async def collect(spec, since):
    from .shards import fetch_json
    offset = 0
    matches = []
    while True:
        path = "/history?bot_challenge=1&result=decided&limit=100&offset=%d" % offset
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
