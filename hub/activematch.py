"""Account-tied active match rejoin door for signed-in Discord users (Issue #90).

Endpoints:
  GET    /hub/active-match          Fetch the signed-in user's unexpired active match (web cookie, same-origin)
  POST   /hub/active-match          Store/refresh the signed-in user's active match (web cookie, same-origin + X-Ants-Active-Match: 1)
  DELETE /hub/active-match          Clear the signed-in user's active match (web cookie, same-origin + X-Ants-Active-Match: 1)
  GET    /hub/desktop/active-match  Same for native desktop Bearer sessions (rejects browser Origin/Sec-Fetch-Site/Cookie)
  POST   /hub/desktop/active-match  ...
  DELETE /hub/desktop/active-match  ...

Security invariants:
  - Strict session scope isolation: /hub/active-match accepts ONLY web cookie sessions (never Bearer);
    /hub/desktop/active-match accepts ONLY desktop Bearer sessions and rejects any browser headers.
  - Strict fail-closed Origin + Sec-Fetch-Site + custom header (X-Ants-Active-Match: 1) CSRF protection on web mutations.
  - Seat keys are ONLY ever returned to the authenticated owner of that account, with Cache-Control: no-store,
    and are NEVER logged anywhere.
  - Records expire automatically after Limits.active_match_ttl_seconds (35 minutes).
"""
import asyncio
import json
import re
import urllib.parse

from . import http, limits as limitmod
from .store import StoreError
from .store.base import ACTIVE_MATCH_KEY, ACTIVE_MATCH_ROOM

WEB_PATH = "/hub/active-match"
DESKTOP_PATH = "/hub/desktop/active-match"
METHODS = ("GET", "POST", "DELETE")
DIGITS = re.compile(r"[0-9]{1,10}\Z")
HEX_KEY_IN = re.compile(r"[0-9a-fA-F]{32}\Z")
WS_REL_PATH = re.compile(r"/ws(?:/[A-Za-z0-9._~/-]{0,120})?\Z")
MAP_NAME_OK = re.compile(r"[\x20-\x7e]{0,64}\Z")
PRINTABLE_ASCII = re.compile(r"[\x20-\x7e]{0,255}\Z")
POST_KEYS = frozenset(("room", "seat", "seat_key", "server", "map"))
DELETE_KEYS = frozenset(("room", "seat_key"))


def _no_duplicate_keys(pairs):
    keys = [k for k, _ in pairs]
    if len(set(keys)) != len(keys):
        raise ValueError("duplicate key")
    return dict(pairs)


def _refuse_constant(value):
    raise ValueError("constant: %s" % value)


def _clean_server(raw):
    if raw is None or raw == "":
        return ""
    if not isinstance(raw, str) or len(raw) > 255 or not PRINTABLE_ASCII.match(raw):
        return None
    s = raw.strip()
    if not s:
        return ""
    if s.startswith("/"):
        if not WS_REL_PATH.match(s) or "//" in s or ".." in s:
            return None
        return s
    try:
        parsed = urllib.parse.urlsplit(s)
    except ValueError:
        return None
    if parsed.scheme not in ("ws", "wss") or not parsed.hostname:
        return None
    if parsed.username or parsed.password or parsed.query or parsed.fragment:
        return None
    path = parsed.path or "/ws"
    if not WS_REL_PATH.match(path) or "//" in path or ".." in path:
        return None
    return s


def _clean_map(raw):
    if raw is None or raw == "":
        return ""
    if not isinstance(raw, str) or not MAP_NAME_OK.match(raw):
        return None
    s = raw.strip()
    if "/" in s or "\\" in s or ".." in s or s.startswith("."):
        return None
    return s


class Door:
    """Serves /hub/active-match (web cookie) and /hub/desktop/active-match (desktop Bearer)."""

    def __init__(self, hub):
        self.hub = hub
        lim = hub.limits
        self.rate_addr = limitmod.RateByAddress(lim.active_match_burst, lim.active_match_refill_seconds)
        self.rate_account = limitmod.RateByAccount(lim.active_match_account_burst, lim.active_match_account_refill_seconds)

    def forget_idle(self, now):
        self.rate_addr.forget_idle(now)
        self.rate_account.forget_idle(now)

    def fail(self, status, code, headers=None):
        return http.response(status, {"error": code}, headers)

    def _same_origin(self, request, need_origin):
        origin_cfg = self.hub.cfg.origin
        if not origin_cfg:
            return False
        h = request.headers
        if h.get("sec-fetch-site") != "same-origin":
            return False
        origin = h.get("origin")
        if need_origin:
            return origin == origin_cfg
        return origin is None or origin == origin_cfg

    async def _read_json_body(self, request, reader, required):
        h = request.headers
        if "transfer-encoding" in h:
            return None, self.fail(400, "body")
        length_raw = h.get("content-length", "0")
        if not DIGITS.match(length_raw):
            return None, self.fail(400, "body")
        length = int(length_raw)
        if length == 0:
            if required:
                return None, self.fail(400, "body")
            return {}, None
        if length > self.hub.limits.active_match_body_max:
            return None, self.fail(413, "body")
        if h.get("content-type", "").split(";")[0].strip().lower() != "application/json":
            return None, self.fail(415, "type")
        try:
            raw = await asyncio.wait_for(reader.readexactly(length), self.hub.limits.handshake_seconds)
            data = json.loads(raw.decode("utf-8"), parse_constant=_refuse_constant, object_pairs_hook=_no_duplicate_keys)
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, UnicodeDecodeError, ValueError, RecursionError):
            return None, self.fail(400, "body")
        if not isinstance(data, dict):
            return None, self.fail(400, "body")
        return data, None

    async def serve(self, request, reader, address):
        path, query = request.split()
        is_desktop = path == DESKTOP_PATH
        if not is_desktop and path != WEB_PATH:
            return self.fail(404, "not_found")
        if query or "?" in request.path:
            return self.fail(404, "not_found")
        if request.method not in METHODS:
            return self.fail(405, "method", {"Allow": ", ".join(METHODS)})

        h = request.headers
        if is_desktop:
            if "origin" in h or "sec-fetch-site" in h or "cookie" in h:
                return self.fail(403, "origin")
            if not getattr(self.hub.sessions, "login", False):
                return self.fail(404, "not_found")
        else:
            if "authorization" in h:
                return self.fail(403, "origin")
            if not self._same_origin(request, request.method in ("POST", "DELETE")):
                return self.fail(403, "origin")
            if request.method in ("POST", "DELETE") and h.get("x-ants-active-match") != "1":
                return self.fail(403, "csrf")

        if request.method == "GET":
            if h.get("content-length", "0") != "0" or "transfer-encoding" in h:
                return self.fail(400, "body")

        now = self.hub.clock()
        if not self.rate_addr.take(address, now):
            return self.fail(429, "rate", {"Retry-After": str(self.rate_addr.wait_seconds(address, now))})

        # Authenticate strictly by route scope (web cookie vs desktop Bearer).
        try:
            if is_desktop:
                token = self.hub.sessions.bearer_of(h)
                if not token:
                    return self.fail(401, "login")
                who = await self.hub.run_db(self.hub.sessions.who_of_token, token, "desktop")
            else:
                who = await self.hub.identify(h)
                if who is not None and getattr(who, "kind", "web") != "web":
                    who = None
        except StoreError:
            return self.fail(503, "busy")

        if who is None:
            return self.fail(401, "login")

        if not self.rate_account.take(who.account_id, now):
            return self.fail(429, "rate", {"Retry-After": str(self.rate_account.wait_seconds(who.account_id, now))})

        if request.method == "GET":
            return await self._handle_get(who.account_id)
        if request.method == "POST":
            return await self._handle_post(who.account_id, request, reader)
        return await self._handle_delete(who.account_id, request, reader)

    async def _handle_get(self, account_id):
        try:
            rec = await self.hub.run_db(self.hub.store.active_match_get, account_id)
        except StoreError:
            return self.fail(503, "busy")
        if rec is None:
            return http.response(200, {"match": None})
        return http.response(200, {
            "match": {
                "room": rec.room,
                "seat": rec.seat,
                "seat_key": rec.seat_key,
                "server": rec.server,
                "map": rec.map,
                "updated": rec.updated,
                "expires": rec.expires,
            }
        })

    async def _handle_post(self, account_id, request, reader):
        body, err = await self._read_json_body(request, reader, required=True)
        if err is not None:
            return err
        if not set(body.keys()).issubset(POST_KEYS):
            return self.fail(400, "body")
        room = body.get("room")
        seat = body.get("seat")
        raw_key = body.get("seat_key")
        if not isinstance(room, str) or not ACTIVE_MATCH_ROOM.match(room):
            return self.fail(400, "room")
        if type(seat) is not int or not (0 <= seat <= 3):
            return self.fail(400, "seat")
        if not isinstance(raw_key, str) or not HEX_KEY_IN.match(raw_key):
            return self.fail(400, "seat_key")
        seat_key = raw_key.lower()
        if not ACTIVE_MATCH_KEY.match(seat_key) or seat_key == "0" * 32:
            return self.fail(400, "seat_key")
        server = _clean_server(body.get("server", ""))
        if server is None:
            return self.fail(400, "server")
        map_name = _clean_map(body.get("map", ""))
        if map_name is None:
            return self.fail(400, "map")
        ttl = self.hub.limits.active_match_ttl_seconds
        try:
            rec = await self.hub.run_db(
                self.hub.store.active_match_set, account_id, room, seat, seat_key, server, map_name, ttl
            )
        except StoreError:
            return self.fail(503, "busy")
        return http.response(200, {
            "ok": True,
            "room": rec.room,
            "seat": rec.seat,
            "updated": rec.updated,
            "expires": rec.expires,
        })

    async def _handle_delete(self, account_id, request, reader):
        body, err = await self._read_json_body(request, reader, required=False)
        if err is not None:
            return err
        if not set(body.keys()).issubset(DELETE_KEYS):
            return self.fail(400, "body")
        room = body.get("room")
        if room is not None:
            if not isinstance(room, str) or not ACTIVE_MATCH_ROOM.match(room):
                return self.fail(400, "room")
        raw_key = body.get("seat_key")
        seat_key = None
        if raw_key is not None:
            if not isinstance(raw_key, str) or not HEX_KEY_IN.match(raw_key):
                return self.fail(400, "seat_key")
            seat_key = raw_key.lower()
            if seat_key == "0" * 32:
                return self.fail(400, "seat_key")
        try:
            deleted = await self.hub.run_db(self.hub.store.active_match_delete, account_id, room, seat_key)
        except StoreError:
            return self.fail(503, "busy")
        return http.response(200, {"ok": True, "deleted": bool(deleted)})
