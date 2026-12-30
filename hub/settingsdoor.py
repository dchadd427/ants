"""Authenticated cloud-synced user preferences (`GET` / `PUT /hub/settings`).

Stores a bounded, strictly allowlisted JSON blob of gameplay/UI preferences per Discord
account (excluding machine-specific paths/monitor/resolution settings) so preferences
sync seamlessly across Web, Electron, and multiple devices.

Security invariants:
- Browser requests (carrying Origin, Cookie, or Sec-Fetch-Site) enforce same-origin CSRF
  checks (`Sec-Fetch-Site: same-origin`, and exact `Origin == cfg.origin` on `PUT` or
  when `Origin` is present) and authenticate via the `__Host-ants_hub` web cookie.
- Native desktop requests (no Origin, no Cookie, no Sec-Fetch-Site) authenticate via
  `Authorization: Bearer <32hex>` (`kind="desktop"`).
- Strict allowlist + type/range validation + 4 KiB request/stored cap + per-IP rate limit.
- Zero account IDs, cookies, tokens, or preference values are ever logged.
"""
import asyncio
import json
import re

from . import http, limits as limitmod
from .store import StoreError

PATH = "/hub/settings"
MAX_BODY = 4096
MAX_STORED_BYTES = 4096
DIGITS = re.compile(r"[0-9]{1,10}\Z")
THEME_RE = re.compile(r"[a-z0-9][a-z0-9-]{0,39}\Z")
HOTKEY_VAL_RE = re.compile(r"[\x20-\x7e]{1,32}\Z")
INPUT_DEVICE_NAME_RE = re.compile(r"[\x20-\x7e]{1,128}\Z")

LOBBY_VIEW_MODES = frozenset(("tiles", "list"))
ANT_HEALTH_MODES = frozenset(("hurt", "all", "off"))
ANT_HEALTH_STYLES = frozenset(("bar", "number"))
CHAT_FILTERS = frozenset(("all", "team"))
HOTKEY_ACTIONS = frozenset((
    "select_all",
    "home_hill",
    "next_ant",
    "prev_ant",
    "stop",
    "health_marks",
    "quick_ping",
    "open_settings",
    "quit_dialog",
    "vote_wait",
    "vote_continue",
    "jump_alert",
    "screenshot",
))
MAX_HOTKEY_KEYS = 64

BOOL_KEYS = frozenset((
    "hideTutorialBanner",
    "uiAudioMuted",
    "notifyJoinSound",
    "notifyLeaveSound",
    "notifyLobbyChatSound",
    "chatChimeMuted",
    "mute",
    "zoomEnabled",
    "showFps",
    "showPing",
    "healthChanges",
    "autoPlayPotg",
    "attackAlerts",
    "chat",
))

INT_RANGES = {
    "uiAudioVolume": (0, 100),
    "master": (0, 100),
    "soundVolume": (0, 100),
    "musicVolume": (0, 100),
    "weatherVolume": (0, 100),
    "cantGoVolume": (0, 100),
    "scrollSpeed": (0, 99),
    "cursorSize": (0, 99),
    "startCardSeconds": (0, 30),
}

ENUM_KEYS = {
    "lobbySoundPack": frozenset({"classic", "tactical", "retro", "soft", "muted"}),
    "lobbyViewMode": LOBBY_VIEW_MODES,
    "antHealth": ANT_HEALTH_MODES,
    "antHealthStyle": ANT_HEALTH_STYLES,
    "chatFilter": CHAT_FILTERS,
}

ALLOWED_KEYS = frozenset(set(BOOL_KEYS) | set(INT_RANGES) | set(ENUM_KEYS) | {"theme", "inputDevice", "hotkeys"})


def _no_duplicates(pairs):
    keys = [k for k, _ in pairs]
    if len(set(keys)) != len(keys):
        raise ValueError("duplicate key")
    return dict(pairs)


def _refuse_constant(_c):
    raise ValueError("constant")


def _is_int(v):
    return isinstance(v, int) and not isinstance(v, bool)


def validate_patch(raw):
    """Validate and sanitize a JSON object of preference keys.

    Returns (sanitized_dict, replace_flag) or (None, False) if the payload shape or any
    allowlisted field's type/bounds are invalid. Unknown keys are ignored so older/newer
    clients degrade gracefully while strictly preventing unapproved data from being stored.
    """
    if not isinstance(raw, dict):
        return None, False
    replace = False
    if "replace" in raw:
        if not isinstance(raw["replace"], bool):
            return None, False
        replace = raw["replace"]
    source = raw["settings"] if "settings" in raw else raw
    if not isinstance(source, dict):
        return None, False

    out = {}
    for key, val in source.items():
        if key not in ALLOWED_KEYS:
            continue
        if key in BOOL_KEYS:
            if not isinstance(val, bool):
                return None, False
            out[key] = val
        elif key in INT_RANGES:
            lo, hi = INT_RANGES[key]
            if not _is_int(val) or not (lo <= val <= hi):
                return None, False
            out[key] = val
        elif key in ENUM_KEYS:
            if not isinstance(val, str) or val not in ENUM_KEYS[key]:
                return None, False
            out[key] = val
        elif key == "theme":
            if not isinstance(val, str) or not THEME_RE.match(val):
                return None, False
            out[key] = val
        elif key == "inputDevice":
            if not isinstance(val, str):
                return None, False
            trimmed = val.strip()
            if trimmed in ("kbm", "auto"):
                out["inputDevice"] = trimmed
            elif trimmed.lower().startswith("device:"):
                dev_name = trimmed[7:].strip()
                if not dev_name or not INPUT_DEVICE_NAME_RE.match(dev_name):
                    return None, False
                out["inputDevice"] = "device:" + dev_name
            else:
                return None, False
        elif key == "hotkeys":
            if not isinstance(val, dict) or len(val) > MAX_HOTKEY_KEYS:
                return None, False
            hk = {}
            for action, chord in val.items():
                if action not in HOTKEY_ACTIONS:
                    continue
                if not isinstance(chord, str) or not HOTKEY_VAL_RE.match(chord.strip()):
                    return None, False
                hk[action] = chord.strip()
            out["hotkeys"] = hk
    return out, replace


def parse_stored(raw_text):
    """Decode stored JSON settings text safely into a validated dict."""
    if not isinstance(raw_text, str) or not raw_text.strip():
        return {}
    try:
        parsed = json.loads(raw_text)
    except (ValueError, TypeError):
        return {}
    clean, _ = validate_patch(parsed)
    return clean if clean is not None else {}


class Door:
    def __init__(self, hub):
        self.hub = hub
        self.rate = limitmod.RateByAddress(hub.limits.session_burst, hub.limits.session_refill_seconds)

    def forget_idle(self, now):
        self.rate.forget_idle(now)

    @staticmethod
    def fail(status, code, headers=None):
        return http.response(status, {"error": code}, headers)

    def _check_origin(self, request, is_write):
        """Enforce same-origin CSRF checks for browser/cookie requests; allow pure desktop Bearer requests."""
        h = request.headers
        has_browser_hdr = "origin" in h or "cookie" in h or "sec-fetch-site" in h
        if not has_browser_hdr:
            return True
        if not self.hub.cfg.origin:
            return False
        origin = h.get("origin")
        site = h.get("sec-fetch-site")
        if site != "same-origin":
            return False
        if is_write:
            return bool(origin) and origin == self.hub.cfg.origin
        return origin is None or (bool(origin) and origin == self.hub.cfg.origin)

    async def serve(self, request, reader, address):
        if request.split()[0] != PATH or "?" in request.path:
            return self.fail(404, "not_found")
        if request.method not in ("GET", "PUT"):
            return self.fail(405, "method", {"Allow": "GET, PUT"})
        is_write = request.method == "PUT"
        if not self._check_origin(request, is_write):
            return self.fail(403, "origin")
        if not self.rate.take(address, self.hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "10"})

        h = request.headers
        if not is_write:
            if h.get("content-length", "0") != "0" or "transfer-encoding" in h:
                return self.fail(400, "body")
            who = await self.hub.identify(h)
            if who is None:
                return self.fail(401, "login")
            try:
                row = await self.hub.run_db(self.hub.store.user_settings, who.account_id)
            except StoreError as e:
                self.hub.store_trouble(e)
                return self.fail(503, "store")
            if row is None:
                return http.response(200, {"settings": {}, "updated": 0})
            data_text, updated = row
            return http.response(200, {"settings": parse_stored(data_text), "updated": int(updated)})

        # PUT /hub/settings
        ctype = h.get("content-type", "").split(";")[0].strip().lower()
        if ctype != "application/json":
            return self.fail(415, "type")
        length = h.get("content-length", "")
        if "transfer-encoding" in h or not DIGITS.match(length):
            return self.fail(400, "body")
        nbytes = int(length)
        if nbytes < 2:
            return self.fail(400, "body")
        if nbytes > MAX_BODY:
            return self.fail(413, "body")

        who = await self.hub.identify(h)
        if who is None:
            return self.fail(401, "login")

        try:
            body = await asyncio.wait_for(reader.readexactly(nbytes), self.hub.limits.handshake_seconds)
        except (asyncio.IncompleteReadError, asyncio.TimeoutError):
            return self.fail(400, "body")

        try:
            raw = json.loads(
                body.decode("utf-8"),
                parse_constant=_refuse_constant,
                object_pairs_hook=_no_duplicates,
            )
        except (ValueError, UnicodeDecodeError, RecursionError):
            return self.fail(400, "body")

        patch, replace = validate_patch(raw)
        if patch is None:
            return self.fail(400, "settings")

        def _merge_and_save():
            existing_row = None if replace else self.hub.store.user_settings(who.account_id)
            merged = parse_stored(existing_row[0]) if existing_row is not None else {}
            if "hotkeys" in patch and isinstance(merged.get("hotkeys"), dict) and not replace:
                merged_hk = dict(merged["hotkeys"])
                merged_hk.update(patch["hotkeys"])
                merged.update(patch)
                merged["hotkeys"] = merged_hk
            else:
                merged.update(patch)
            encoded = json.dumps(merged, separators=(",", ":"), sort_keys=True)
            if len(encoded.encode("utf-8")) > MAX_STORED_BYTES:
                return None
            updated = self.hub.store.save_user_settings(who.account_id, encoded)
            return merged, updated

        try:
            result = await self.hub.run_db(_merge_and_save)
        except StoreError as e:
            self.hub.store_trouble(e)
            return self.fail(503, "store")

        if result is None:
            return self.fail(413, "body")
        merged, updated = result
        return http.response(200, {"settings": merged, "updated": int(updated)})
