"""Owner-only Discord MCP + REST bridge door (docs/DISCORD_BRIDGE.md).

Management routes (strictly Owner-only -- anonymous gets 401, regular users / Mods / non-owner Admins ALWAYS get 403):
  GET  /hub/discord/manage/status          bridge configuration status, runtime toggle, active keys (no secrets), disallowed channels, recent audit log, CSRF token
  POST /hub/discord/manage/history         paginated, filterable AI agent action history / audit log
  POST /hub/discord/manage/toggle          {"enabled": true|false} runtime kill switch
  POST /hub/discord/manage/keys            {"name", "scope": "read"|"write", "days": 7|30|90} create key (raw key shown ONCE)
  POST /hub/discord/manage/keys/revoke     {"id"} revoke key immediately
  POST /hub/discord/manage/channels        {"channel_id", "label", "mode": "block_all"|"block_write"} add/update disallowed channel
  POST /hub/discord/manage/channels/remove {"channel_id"} remove channel from disallow list (restores default allow)

AI agent routes (Bearer key authentication, no cookies, no CORS, fail-closed when DISCORD_BOT_TOKEN is unset or runtime kill switch is off):
  POST /hub/discord/mcp                    Streamable HTTP MCP (JSON-RPC 2.0)
  POST /hub/discord/v1/call                REST tool call {"tool", "args"}
  GET  /hub/discord/v1/openapi.json        OpenAPI 3.1 document

Security invariants:
  - DISCORD_BOT_TOKEN lives strictly in server memory (`cfg.discord_bridge_token`, `repr=False`) and is NEVER returned in any API response, error, or log.
  - Key format: `antsdc_<8-hex-id>_<43-base64url-secret>`. Only SHA-256 of secret is stored; verified with `hmac.compare_digest` even on missing IDs.
  - Guild-scoped default-allow with Disallow List (blocklist): all non-category channels in the configured guild (`ANTS_DISCORD_BRIDGE_GUILD` / `ANTS_HUB_DISCORD_GUILD`) that the bot can see are allowed by default unless listed on the Owner's disallow list (`block_all` hides and blocks read/write; `block_write` restricts to read-only). Channels outside the configured guild (or when no guild is configured) are ALWAYS refused.
  - Every mutation requires a write key and writable guild target. Message writes disable mentions.
"""
import asyncio
import hashlib
import hmac
import re
import secrets
import time
import urllib.parse

from . import aikeys, config, discord as discordmod, discordmcp, discordtools, http, limits as limitmod, text as textrules
from .store import StoreError

PREFIX = "/hub/discord/"
KEY_PREFIX = "antsdc_"
KEY_RE = re.compile(r"antsdc_([0-9a-f]{8})_([A-Za-z0-9_-]{43})\Z")
NO_SUCH_DIGEST = hashlib.sha256(b"no such discord bridge key").hexdigest()
DAYS = (7, 30, 90)
CSRF_HEADER = "x-ants-csrf"
DIGITS = re.compile(r"[0-9]{1,9}\Z")
LABEL_MAX = 64
BLOCK_ALL = "block_all"      # Disallowed for both read and write (hidden from list_channels); stored as flag 0
BLOCK_WRITE = "block_write"  # Read-only (visible in list_channels with can_write=False, writes refused); stored as flag 1
CHANNEL_MODES = (BLOCK_ALL, BLOCK_WRITE)
DISCORD_CATEGORY_TYPE = 4
DISCORD_FORUM_TYPE = 15

MANAGE_ROUTES = {
    "/hub/discord/manage/status": ("GET",),
    "/hub/discord/manage/history": ("POST",),
    "/hub/discord/manage/toggle": ("POST",),
    "/hub/discord/manage/keys": ("POST",),
    "/hub/discord/manage/keys/revoke": ("POST",),
    "/hub/discord/manage/channels": ("POST",),
    "/hub/discord/manage/channels/remove": ("POST",),
}
HISTORY_FILTER_KEYS = frozenset(("page", "page_size", "tool", "status", "channel", "key_id", "since", "until", "search"))
TOOL_NAME_RE = re.compile(r"[a-z_]{1,32}\Z")
STATUS_CODE_RE = re.compile(r"[a-z0-9_]{1,32}\Z")
KEY_ID_RE = re.compile(r"[0-9a-f]{8}\Z")
MAX_TIMESTAMP = 4102444800  # 2100-01-01T00:00:00Z
AI_ROUTES = {
    "/hub/discord/mcp": ("POST",),
    "/hub/discord/v1/call": ("POST",),
    "/hub/discord/v1/openapi.json": ("GET",),
}
ROUTES = dict(MANAGE_ROUTES, **AI_ROUTES)


def digest(secret):
    return hashlib.sha256(secret.encode("ascii")).hexdigest()


def new_key():
    """Return `(key_id, full_key, sha256_digest)`."""
    key_id, secret = secrets.token_hex(4), secrets.token_urlsafe(32)
    return key_id, "%s%s_%s" % (KEY_PREFIX, key_id, secret), digest(secret)


def bearer(header):
    """Parse `Authorization: Bearer antsdc_<id>_<secret>` -> `(key_id, secret)` or None."""
    if not isinstance(header, str):
        return None
    scheme, _, value = header.partition(" ")
    found = KEY_RE.match(value) if scheme.lower() == "bearer" and value == value.strip() else None
    return (found.group(1), found.group(2)) if found else None


def judge(store, header, now):
    """Validate bearer header in constant time; returns `DiscordBridgeKey` or None."""
    given = bearer(header)
    row = store.discord_bridge_key(given[0]) if given else None
    kept = row.digest if row is not None else NO_SUCH_DIGEST
    candidate = given[1] if given else ""
    same = hmac.compare_digest(kept.encode("ascii"), digest(candidate).encode("ascii"))
    if row is None or not same or row.revoked or row.ends <= now:
        return None
    return row


class Refused(Exception):
    def __init__(self, answer):
        super().__init__("refused")
        self.answer = answer


class ToolError(Exception):
    def __init__(self, code, message=""):
        super().__init__(code)
        self.code = code
        self.message = message or discordtools.ERRORS[code][1]


class Budgets:
    """Rate limits for AI calls on the Discord bridge."""

    def __init__(self, limits, clock):
        self.clock = clock
        self.keys = limitmod.RateByAccount(limits.discord_bridge_key_burst, limits.discord_bridge_key_refill_seconds)
        self.hour = limitmod.TokenBucket(limits.discord_bridge_hour, 3600.0 / limits.discord_bridge_hour, clock())
        self.writes = limitmod.TokenBucket(limits.discord_bridge_write_burst, limits.discord_bridge_write_refill_seconds, clock())
        self.bad = limitmod.RateByAddress(limits.discord_bridge_bad_burst, limits.discord_bridge_bad_refill_seconds)

    def address_spent(self, address):
        bucket = self.bad.buckets.get(address)
        return bucket is not None and not bucket.ready(self.clock())

    def bad_key(self, address):
        self.bad.take(address, self.clock())

    def take(self, key_id):
        now = self.clock()
        if key_id not in self.keys.buckets:
            if len(self.keys.buckets) >= self.keys.keys_max:
                self.keys.forget_idle(now)
                if len(self.keys.buckets) >= self.keys.keys_max:
                    return False
            self.keys.buckets[key_id] = limitmod.TokenBucket(self.keys.burst, self.keys.refill, now)
        bucket = self.keys.buckets[key_id]
        if not (bucket.ready(now) and self.hour.ready(now)):
            return False
        bucket.take(now)
        self.hour.take(now)
        return True

    def take_write(self):
        return self.writes.take(self.clock())

    def forget_idle(self, now):
        self.keys.forget_idle(now)
        self.bad.forget_idle(now)


class Door:
    def __init__(self, hub, client=None):
        self.hub = hub
        self.client = client if client is not None else discordmod.Discord(hub.cfg, hub.limits)
        self.budgets = Budgets(hub.limits, hub.clock)
        self.manage_rate = limitmod.RateByAddress(hub.limits.discord_bridge_manage_burst, hub.limits.discord_bridge_manage_refill_seconds)
        self.in_flight = 0
        self.bot_identity = None
        self.forum_tag_lock = asyncio.Lock()
        self.csrf_key = None
        self.next_log = float("-inf")

    def forget_idle(self, now):
        self.manage_rate.forget_idle(now)
        self.budgets.forget_idle(now)

    @staticmethod
    def fail(status, code, headers=None):
        return http.response(status, {"error": code}, headers)

    @staticmethod
    def refusal(code, message="", headers=None):
        status, own = discordtools.ERRORS[code]
        extra = dict(headers or {})
        if status == 429:
            extra.setdefault("Retry-After", "5")
        if status == 401:
            extra.setdefault("WWW-Authenticate", "Bearer")
        return http.response(status, {"ok": False, "error": code, "message": message or own}, extra)

    def noted(self, why, address):
        now = self.hub.clock()
        if now >= self.next_log:
            self.next_log = now + 1.0
            self.hub.log.event("discord_bridge_refuse", why=why, tag=self.hub.log.tag(address))

    # ---- request dispatch --------------------------------------------------------------------------------------------------------------------

    async def serve(self, request, reader, address, release=None):
        try:
            path = request.split()[0]
            methods = ROUTES.get(path)
            if methods is None or "?" in request.path:
                return self.fail(404, "not_found")
            if request.method not in methods:
                return self.fail(405, "method", {"Allow": ", ".join(methods)})
            is_manage = path in MANAGE_ROUTES
            limit = self.hub.limits.discord_bridge_manage_body_max if is_manage else self.hub.limits.discord_bridge_body_max
            length = self.framing(request, request.method == "POST", limit)
            if is_manage:
                return await self.manage(request, reader, address, path, length)
            return await self.ai_door(request, reader, address, path, length, release or (lambda: None))
        except Refused as e:
            return e.answer
        except (asyncio.IncompleteReadError, asyncio.TimeoutError):
            return self.fail(400, "body")
        except StoreError as e:
            self.hub.store_trouble(e)
            return self.fail(503, "busy")
        except Exception as e:
            self.hub.log.event("error", kind=type(e).__name__, where="discord_bridge")
            return self.fail(500, "error")

    def framing(self, request, post, limit):
        h = request.headers
        if "transfer-encoding" in h:
            raise Refused(self.fail(400, "body"))
        length = h.get("content-length", "0")
        if not post:
            if length != "0":
                raise Refused(self.fail(400, "body"))
            return 0
        if not DIGITS.match(length) or int(length) < 1:
            raise Refused(self.fail(400, "body"))
        if int(length) > limit:
            raise Refused(self.fail(413, "body"))
        return int(length)

    async def body(self, reader, length):
        return await asyncio.wait_for(reader.readexactly(length), self.hub.limits.handshake_seconds)

    # ---- Owner-only management routes --------------------------------------------------------------------------------------------------------

    def same_origin(self, request, post):
        origin, site = request.headers.get("origin"), request.headers.get("sec-fetch-site")
        if post:
            return bool(origin) and origin == self.hub.cfg.origin and site == "same-origin"
        return (origin is None or (bool(origin) and origin == self.hub.cfg.origin)) and site == "same-origin"

    async def _ensure_csrf_key(self):
        await self.hub.ensure_secret_async()
        if self.csrf_key is None:
            secret = self.hub.chat.secret if self.hub.chat.secret is not None else await self.hub.run_db(self.hub.store.secret)
            self.csrf_key = hmac.new(secret, b"ants-discord-bridge-csrf-v1", hashlib.sha256).digest()

    def csrf_token(self, who):
        if self.csrf_key is None:
            self.csrf_key = hmac.new(self.hub.store.secret(), b"ants-discord-bridge-csrf-v1", hashlib.sha256).digest()
        message = b"dc-csrf1\0" + (who.session or "").encode("ascii") + b"\0" + self.hub.chat.ref(who.account_id).encode("ascii")
        return hmac.new(self.csrf_key, message, hashlib.sha256).hexdigest()

    @staticmethod
    def shown_key(row):
        return {"id": row.id, "name": row.name, "scope": row.scope, "made": row.made, "ends": row.ends, "used": row.used, "calls": row.calls}

    @staticmethod
    def shown_log_entry(entry):
        return {
            "id": entry.id,
            "at": entry.at,
            "key_id": entry.key_id,
            "key_name": entry.key_name,
            "tool": entry.tool,
            "channel_id": entry.channel_id,
            "channel_name": entry.channel_name,
            "thread_id": entry.thread_id,
            "thread_name": entry.thread_name,
            "message_id": entry.message_id,
            "ok": bool(entry.ok),
            "status": entry.status,
            "summary": entry.summary,
            "ms": entry.ms,
        }

    @staticmethod
    def _preview_text(text, limit):
        if not isinstance(text, str) or not text:
            return ""
        compact = " ".join(text.split())
        if len(compact) > limit:
            return compact[: max(0, limit - 3)].rstrip() + "..." if limit >= 3 else compact[: max(0, limit)]
        return compact

    @classmethod
    def _summarize_call(cls, name, norm, result):
        if name == "list_channels":
            n = len(result.get("channels", ()))
            return "Listed %d channel%s" % (n, "" if n == 1 else "s")
        if name == "list_threads":
            n = len(result.get("threads", ()))
            extra = " (incl. archived)" if norm.get("include_archived") else ""
            return "Listed %d thread%s%s" % (n, "" if n == 1 else "s", extra)
        if name == "read_messages":
            n = len(result.get("messages", ()))
            opts = ["limit=%d" % int(norm.get("limit", 20))]
            if norm.get("before"):
                opts.append("before=%s" % norm["before"])
            if norm.get("after"):
                opts.append("after=%s" % norm["after"])
            return "Read %d message%s (%s)" % (n, "" if n == 1 else "s", ", ".join(opts))
        if name == "search_messages":
            n = len(result.get("messages", ()))
            scanned = int(result.get("scanned", 0))
            q = cls._preview_text(norm.get("query", ""), 80)
            author = cls._preview_text(norm.get("author") or "", 40)
            author_part = ' author="%s"' % author if author else ""
            return 'Searched "%s"%s -> %d match%s (scanned %d)' % (q, author_part, n, "" if n == 1 else "es", scanned)
        if name == "post_message":
            parts = []
            content = cls._preview_text(norm.get("content", ""), 240)
            if content:
                parts.append('"%s"' % content)
            embed = norm.get("embed")
            if isinstance(embed, dict):
                eparts = []
                if embed.get("title"):
                    eparts.append('"%s"' % cls._preview_text(embed["title"], 100))
                if embed.get("description"):
                    eparts.append(cls._preview_text(embed["description"], 140))
                fields = embed.get("fields")
                if isinstance(fields, list) and fields:
                    eparts.append("%d field%s" % (len(fields), "" if len(fields) == 1 else "s"))
                parts.append("[Embed: %s]" % (" - ".join(eparts) if eparts else "object"))
            msg_id = result.get("id")
            if isinstance(msg_id, str) and msg_id:
                parts.append("msg %s" % msg_id)
            return "Posted " + " | ".join(parts) if parts else "Posted message"
        # Generic safe fallback for any future tool (e.g. update_thread)
        parts = []
        for k in sorted(norm):
            v = norm[k]
            if k in ("channel_id", "thread_id") or v is None or v == "":
                continue
            if isinstance(v, (str, int, float, bool)):
                parts.append("%s=%s" % (k, cls._preview_text(str(v), 80)))
        return "%s(%s)" % (name, ", ".join(parts)) if parts else name

    @staticmethod
    def _channel_mode(row):
        """Return None (allowed), BLOCK_WRITE (read-only), or BLOCK_ALL (fully blocked)."""
        if row is None:
            return None
        return BLOCK_WRITE if row.allow_write else BLOCK_ALL

    @classmethod
    def shown_channel(cls, row):
        mode = cls._channel_mode(row)
        return {
            "channel_id": row.channel_id,
            "label": row.label,
            "mode": mode,
            "block_read": mode == BLOCK_ALL,
            "block_write": True,
            "added": row.added,
        }

    async def manage(self, request, reader, address, path, length):
        hub, h = self.hub, request.headers
        post = request.method == "POST"
        if not self.manage_rate.take(address, hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "5"})
        if not self.same_origin(request, post):
            return self.fail(403, "origin")
        if post and h.get("content-type", "").split(";")[0].strip().lower() != "application/json":
            return self.fail(415, "type")
        who = await hub.identify(h)
        if who is None or who.kind != "web":
            return self.fail(401, "login")
        # STRICT OWNER-ONLY CHECK: non-owner Admins, Moderators, and regular users ALWAYS receive 403 owner_only.
        if not hub.admin.is_owner(who.account_id):
            return self.fail(403, "owner_only")
        await self._ensure_csrf_key()
        if post:
            given = h.get(CSRF_HEADER)
            if not (given and hmac.compare_digest(given.encode("latin-1"), self.csrf_token(who).encode("ascii"))):
                return self.fail(403, "csrf")

        if path == "/hub/discord/manage/status":
            def _load():
                enabled = hub.store.discord_bridge_enabled()
                keys = [self.shown_key(r) for r in hub.store.discord_bridge_keys()]
                channels = [self.shown_channel(c) for c in hub.store.discord_bridge_channels()]
                entries, log_total = hub.store.discord_bridge_log_query(limit=50, offset=0)
                log_rows = [self.shown_log_entry(e) for e in entries]
                tools = sorted(set(t.name for t in discordtools.TOOLS_LIST) | set(hub.store.discord_bridge_log_tools()))
                return enabled, keys, channels, log_rows, log_total, tools

            enabled, keys, channels, recent_log, log_total, tools = await hub.run_db(_load)
            return http.response(200, {
                "ok": True,
                "configured": hub.cfg.discord_bridge_on,
                "enabled": enabled,
                "active": bool(hub.cfg.discord_bridge_on and enabled),
                "guild_configured": bool(hub.cfg.discord_bridge_guild),
                "guild_id": hub.cfg.discord_bridge_guild,
                "channel_policy": "denylist",
                "keys": keys,
                "channels": channels,
                "recent_log": recent_log,
                "log_total": log_total,
                "tools": tools,
                "max_keys": hub.limits.discord_bridge_keys_live,
                "max_channels": hub.limits.discord_bridge_channels_max,
                "days": list(DAYS),
                "csrf": self.csrf_token(who),
                "untrusted": True,
                "untrusted_fields": [
                    "keys[].name",
                    "channels[].label",
                    "recent_log[].key_name",
                    "recent_log[].channel_name",
                    "recent_log[].thread_name",
                    "recent_log[].summary",
                ],
            })

        data = discordtools.parse(await self.body(reader, length))
        if not isinstance(data, dict):
            return self.fail(400, "bad")

        if path == "/hub/discord/manage/history":
            if not set(data) <= HISTORY_FILTER_KEYS:
                return self.fail(400, "bad")
            page = data.get("page", 1)
            page_size = data.get("page_size", 25)
            tool = data.get("tool", "")
            status_f = data.get("status", "")
            channel_f = data.get("channel", "")
            key_id_f = data.get("key_id", "")
            since = data.get("since", 0)
            until = data.get("until", 0)
            search = data.get("search", "")
            if (
                type(page) is not int or not 1 <= page <= 1000
                or type(page_size) is not int or not 1 <= page_size <= 100
                or not isinstance(tool, str) or (tool != "" and not TOOL_NAME_RE.match(tool))
                or not isinstance(status_f, str) or (status_f != "" and not STATUS_CODE_RE.match(status_f))
                or not isinstance(channel_f, str) or len(channel_f) > 128
                or not isinstance(key_id_f, str) or (key_id_f != "" and not KEY_ID_RE.match(key_id_f))
                or type(since) is not int or not 0 <= since <= MAX_TIMESTAMP
                or type(until) is not int or not 0 <= until <= MAX_TIMESTAMP
                or (since > 0 and until > 0 and since > until)
                or not isinstance(search, str) or len(search) > 128
            ):
                return self.fail(400, "bad")

            offset = (page - 1) * page_size

            def _query_history():
                entries, total = hub.store.discord_bridge_log_query(
                    limit=page_size,
                    offset=offset,
                    tool=tool,
                    status=status_f,
                    channel=channel_f,
                    key_id=key_id_f,
                    since=since,
                    until=until,
                    search=search,
                )
                tools = sorted(set(t.name for t in discordtools.TOOLS_LIST) | set(hub.store.discord_bridge_log_tools()))
                return [self.shown_log_entry(e) for e in entries], total, tools

            entries, total, tools = await hub.run_db(_query_history)
            total_pages = max(1, (total + page_size - 1) // page_size)
            return http.response(200, {
                "ok": True,
                "page": page,
                "page_size": page_size,
                "total": total,
                "total_pages": total_pages,
                "tools": tools,
                "guild_id": hub.cfg.discord_bridge_guild,
                "entries": entries,
                "untrusted": True,
                "untrusted_fields": [
                    "entries[].key_name",
                    "entries[].channel_name",
                    "entries[].thread_name",
                    "entries[].summary",
                ],
            })

        if path == "/hub/discord/manage/toggle":
            if set(data) != {"enabled"} or type(data["enabled"]) is not bool:
                return self.fail(400, "bad")
            await hub.run_db(hub.store.discord_bridge_set_enabled, data["enabled"])
            hub.log.event("discord_bridge_toggle", enabled=int(data["enabled"]))
            return http.response(200, {"ok": True, "enabled": data["enabled"], "active": bool(hub.cfg.discord_bridge_on and data["enabled"])})

        if path == "/hub/discord/manage/keys":
            if set(data) != {"name", "scope", "days"}:
                return self.fail(400, "bad")
            name, _ = aikeys.clean_name(data["name"], hub.limits.discord_bridge_name_chars)
            scope, days = data["scope"], data["days"]
            if name is None or scope not in discordtools.SCOPES or type(days) is not int or days not in DAYS:
                return self.fail(400, "bad")

            def _insert():
                for _ in range(5):
                    kid, raw_key, kept = new_key()
                    added = hub.store.discord_bridge_key_add(kid, name, scope, kept, days * 86400, hub.limits.discord_bridge_keys_live, hub.limits.discord_bridge_keys_day)
                    if added != "id":
                        return kid, raw_key, added
                return kid, raw_key, added

            key_id, raw_key, row = await hub.run_db(_insert)
            if row == "live":
                return self.fail(409, "live")
            if row == "day":
                return self.fail(429, "day", {"Retry-After": "60"})
            if row == "id":
                return self.fail(503, "busy", {"Retry-After": "5"})
            hub.log.event("discord_bridge_key_made", key=key_id, scope=scope, days=days)
            return http.response(200, {"ok": True, "key": raw_key, **self.shown_key(row)})

        if path == "/hub/discord/manage/keys/revoke":
            if set(data) != {"id"} or not isinstance(data["id"], str):
                return self.fail(400, "bad")
            if not await hub.run_db(hub.store.discord_bridge_key_revoke, data["id"]):
                return self.fail(404, "no_key")
            hub.log.event("discord_bridge_key_revoke", key=data["id"])
            return http.response(200, {"ok": True})

        if path == "/hub/discord/manage/channels":
            if not (set(data) <= {"channel_id", "label", "mode"} and "channel_id" in data):
                return self.fail(400, "bad")
            channel_id = data.get("channel_id")
            if not isinstance(channel_id, str) or not config.SNOWFLAKE.match(channel_id):
                return self.fail(400, "bad")
            mode = data.get("mode", BLOCK_ALL)
            if not isinstance(mode, str) or mode not in CHANNEL_MODES:
                return self.fail(400, "bad")
            raw_label = data.get("label", "")
            if raw_label == "":
                label = ""
            else:
                cleaned, _ = textrules.clean_line(raw_label)
                if cleaned is None or len(cleaned) > LABEL_MAX:
                    return self.fail(400, "bad")
                label = cleaned
            # Stored in discord_bridge_channels.allow_write flag: 0 = block_all, 1 = block_write (read-only).
            row = await hub.run_db(hub.store.discord_bridge_channel_set, channel_id, label, mode == BLOCK_WRITE, hub.limits.discord_bridge_channels_max)
            if row == "limit":
                return self.fail(409, "limit")
            hub.log.event("discord_bridge_channel_set", mode=mode)
            return http.response(200, {"ok": True, "channel": self.shown_channel(row)})

        if path == "/hub/discord/manage/channels/remove":
            if set(data) != {"channel_id"} or not isinstance(data["channel_id"], str) or not config.SNOWFLAKE.match(data["channel_id"]):
                return self.fail(400, "bad")
            if not await hub.run_db(hub.store.discord_bridge_channel_remove, data["channel_id"]):
                return self.fail(404, "no_channel")
            hub.log.event("discord_bridge_channel_remove")
            return http.response(200, {"ok": True})

        return self.fail(404, "not_found")

    # ---- AI agent doors (MCP + REST + OpenAPI) -----------------------------------------------------------------------------------------------

    async def is_active(self):
        if not self.hub.cfg.discord_bridge_on:
            return False
        return await self.hub.run_db(self.hub.store.discord_bridge_enabled)

    async def ai_door(self, request, reader, address, path, length, release):
        hub, h = self.hub, request.headers
        if not await self.is_active():
            return self.refusal("bridge_off")
        if path == "/hub/discord/v1/openapi.json":
            return http.response(200, discordmcp.openapi(hub.cfg.origin))
        if self.budgets.address_spent(address):
            self.noted("rate", address)
            return self.refusal("rate", headers={"Retry-After": "10"})
        if h.get("origin") is not None and (not hub.cfg.origin or h.get("origin") != hub.cfg.origin):
            return self.fail(403, "origin")
        if h.get("content-type", "").split(";")[0].strip().lower() != "application/json":
            return self.fail(415, "type")
        key = await hub.run_db(judge, hub.store, h.get("authorization"), hub.store.clock())
        if key is None:
            self.budgets.bad_key(address)
            self.noted("bad_key", address)
            return self.refusal("bad_key")
        if not self.budgets.take(key.id):
            self.noted("rate", address)
            return self.refusal("rate")
        data = discordtools.parse(await self.body(reader, length))
        await hub.run_db(hub.store.discord_bridge_key_use, key.id)
        if path == "/hub/discord/mcp":
            return await self.mcp(key, data, release)
        return await self.plain(key, data, release)

    async def plain(self, key, data, release):
        if not isinstance(data, dict) or not set(data) <= {"tool", "args"} or not isinstance(data.get("tool"), str):
            return self.refusal("bad_request")
        args = data.get("args", {})
        try:
            result = await self.run_tool(key, data["tool"], args, release)
        except ToolError as e:
            return self.refusal(e.code, e.message)
        return http.response(200, {"ok": True, "result": result})

    async def mcp(self, key, message, release):
        if not isinstance(message, dict) or message.get("jsonrpc") != "2.0" or not isinstance(message.get("method"), str) or ("id" in message and type(message["id"]) not in discordmcp.ID_TYPES):
            return http.response(400, discordmcp.rpc_error(None, -32600, "Invalid request: one JSON-RPC 2.0 message at a time"))
        if "id" not in message:
            return http.response(202)
        ident, method, params = message["id"], message["method"], message.get("params", {})
        if not isinstance(params, dict):
            return http.response(200, discordmcp.rpc_error(ident, -32602, "Invalid params"))
        if method == "initialize":
            return http.response(200, discordmcp.rpc_result(ident, discordmcp.initialize(params)))
        if method == "ping":
            return http.response(200, discordmcp.rpc_result(ident, {}))
        if method == "tools/list":
            return http.response(200, discordmcp.rpc_result(ident, discordmcp.tools_list(key.scope)))
        if method != "tools/call":
            return http.response(200, discordmcp.rpc_error(ident, -32601, "Method not found"))
        name, args = params.get("name"), params.get("arguments", {})
        if not isinstance(name, str) or name not in discordtools.TOOLS:
            raw_name = self._preview_text(name, 48) if isinstance(name, str) else ""
            await self._record_audit(
                key,
                "unknown_tool",
                ok=0,
                millis=0,
                status="unknown_tool",
                summary=("unknown_tool (%s): Unknown tool" % raw_name) if raw_name else "unknown_tool: Unknown tool",
            )
            return http.response(200, discordmcp.rpc_error(ident, -32602, "Unknown tool"))
        try:
            result = await self.run_tool(key, name, args, release)
        except ToolError as e:
            return http.response(200, discordmcp.rpc_result(ident, discordmcp.error_result(e.code, e.message)))
        return http.response(200, discordmcp.rpc_result(ident, discordmcp.tool_result(name, result)))

    async def _record_audit(
        self,
        key,
        tool,
        ok,
        millis,
        channel_id="",
        channel_name="",
        thread_id="",
        thread_name="",
        message_id="",
        status="",
        summary="",
    ):
        bot_token = self.hub.cfg.discord_bridge_token
        if bot_token and summary and bot_token in summary:
            summary = summary.replace(bot_token, "[redacted]")
        st = status or ("ok" if ok else "error")
        self.hub.log.event("discord_bridge_call", key=key.id, tool=tool, ok=ok, status=st, ms=millis)
        try:
            await self.hub.run_db(
                self.hub.store.discord_bridge_log_add,
                key.id,
                tool,
                channel_id,
                ok,
                millis,
                key_name=key.name,
                channel_name=channel_name,
                thread_id=thread_id,
                thread_name=thread_name,
                message_id=message_id,
                status=st,
                summary=summary,
            )
        except StoreError as e:
            self.hub.store_trouble(e)

    async def run_tool(self, key, name, args, release):
        started = time.monotonic()
        logged_tool = name if isinstance(name, str) and name in discordtools.TOOLS else "unknown_tool"
        audit = {
            "channel_id": "",
            "channel_name": "",
            "thread_id": "",
            "thread_name": "",
            "message_id": "",
            "status": "error",
            "summary": "",
        }
        if isinstance(args, dict):
            raw_ch = args.get("channel_id")
            if isinstance(raw_ch, str) and config.SNOWFLAKE.match(raw_ch):
                audit["channel_id"] = raw_ch
            raw_th = args.get("thread_id")
            if isinstance(raw_th, str) and config.SNOWFLAKE.match(raw_th):
                audit["thread_id"] = raw_th

        ok = 0
        in_flight_acquired = False
        try:
            tool = discordtools.TOOLS.get(name)
            if tool is None:
                raw_name = self._preview_text(name, 48) if isinstance(name, str) else ""
                raise ToolError("unknown_tool", ("Unknown tool: %s" % raw_name) if raw_name else "Unknown tool.")
            if tool.scope == discordtools.WRITE and key.scope != discordtools.WRITE:
                raise ToolError("read_only")
            err, norm = discordtools.validate_arguments(name, args)
            if err is not None:
                raise ToolError(err[0], err[1])
            disallowed_rows = await self.hub.run_db(self.hub.store.discord_bridge_channels)
            disallowed = {c.channel_id: c for c in disallowed_rows}
            channel_id = norm.get("channel_id", "")
            audit["channel_id"] = channel_id
            if channel_id and channel_id in disallowed and disallowed[channel_id].label:
                audit["channel_name"] = disallowed[channel_id].label
            if channel_id:
                mode = self._channel_mode(disallowed.get(channel_id))
                if mode == BLOCK_ALL:
                    raise ToolError("channel_not_allowed", "This channel is blocked by the server-side disallow list.")
                if tool.scope == discordtools.WRITE and mode == BLOCK_WRITE:
                    raise ToolError("channel_not_allowed", "This channel is marked read-only on the server-side disallow list.")
            thread_id = norm.get("thread_id") or ""
            audit["thread_id"] = thread_id
            if thread_id and thread_id in disallowed and disallowed[thread_id].label:
                audit["thread_name"] = disallowed[thread_id].label
            if thread_id:
                thread_mode = self._channel_mode(disallowed.get(thread_id))
                if thread_mode == BLOCK_ALL:
                    raise ToolError("channel_not_allowed", "This thread is blocked by the server-side disallow list.")
                if tool.scope == discordtools.WRITE and thread_mode == BLOCK_WRITE:
                    raise ToolError("channel_not_allowed", "This thread is marked read-only on the server-side disallow list.")
            if not self.hub.cfg.discord_bridge_guild:
                raise ToolError("channel_not_allowed", "Discord guild ID (ANTS_DISCORD_BRIDGE_GUILD / ANTS_HUB_DISCORD_GUILD) is not configured.")
            if tool.scope == discordtools.WRITE and not self.budgets.take_write():
                raise ToolError("rate", "Write rate limit exceeded. Slow down and try again.")
            if self.in_flight >= self.hub.limits.discord_bridge_in_flight_total:
                raise ToolError("rate")

            self.in_flight += 1
            in_flight_acquired = True
            release()

            token = self.hub.cfg.discord_bridge_token
            if not token:
                raise ToolError("bridge_off")
            live_channels = await self._fetch_guild_channels(token)
            if channel_id and channel_id not in live_channels:
                raise ToolError("channel_not_allowed", "This channel is not in the configured Discord guild.")
            if channel_id and channel_id in live_channels:
                live_name = live_channels[channel_id].get("name")
                if isinstance(live_name, str) and live_name:
                    audit["channel_name"] = live_name

            if name == "list_channels":
                result = self._exec_list_channels(live_channels, disallowed)
            elif name == "list_threads":
                result = await self._exec_list_threads(norm, token, disallowed)
            elif name == "read_messages":
                result = await self._exec_read_messages(norm, token, audit=audit)
            elif name == "search_messages":
                result = await self._exec_search_messages(norm, token, audit=audit)
            elif name == "post_message":
                result = await self._exec_post_message(norm, token, audit=audit)
                if isinstance(result.get("id"), str):
                    audit["message_id"] = result["id"]
            elif name in ("edit_message", "delete_message", "add_reaction", "pin_message"):
                audit["message_id"] = norm["message_id"]
                result = await self._message_action(name, norm, token, audit)
            elif name == "create_thread":
                result = await self._create_thread(norm, live_channels[channel_id], token, audit, disallowed)
            elif name in ("manage_forum_tags", "update_forum_guidelines"):
                if live_channels[channel_id].get("type") != DISCORD_FORUM_TYPE:
                    raise ToolError("bad_args", "A forum channel is required.")
                result = await self._forum_settings(name, norm, token)
            elif name == "update_thread":
                result = await self._exec_update_thread(norm, token, audit=audit)
            else:
                raise ToolError("unknown_tool")
            ok = 1
            audit["status"] = "ok"
            audit["summary"] = self._summarize_call(name, norm, result)
            return discordtools.mark(name, result)
        except ToolError as e:
            audit["status"] = e.code
            audit["summary"] = "%s: %s" % (e.code, e.message)
            raise
        finally:
            if in_flight_acquired:
                self.in_flight -= 1
            millis = max(0, int((time.monotonic() - started) * 1000))
            await self._record_audit(
                key,
                logged_tool,
                ok=ok,
                millis=millis,
                channel_id=audit["channel_id"],
                channel_name=audit["channel_name"],
                thread_id=audit["thread_id"],
                thread_name=audit["thread_name"],
                message_id=audit["message_id"],
                status=audit["status"],
                summary=audit["summary"],
            )

    async def _fetch_guild_channels(self, token):
        """Fetch live non-category channels belonging to the configured Discord guild. Fails closed on missing guild or Discord errors."""
        guild = self.hub.cfg.discord_bridge_guild
        if not guild:
            raise ToolError("channel_not_allowed", "Discord guild ID (ANTS_DISCORD_BRIDGE_GUILD / ANTS_HUB_DISCORD_GUILD) is not configured.")
        try:
            status, data, _ = await self.client.guild_channels(guild, token)
        except discordmod.DiscordError as e:
            raise ToolError("discord_busy" if e.kind == "busy" else "discord_down")
        if status == 429:
            raise ToolError("discord_busy")
        if status in (401, 403):
            raise ToolError("channel_not_allowed", "Discord bot does not have permission to list channels in the configured guild.")
        if status != 200 or not isinstance(data, list):
            raise ToolError("discord_error")
        out = {}
        for ch in data:
            if not isinstance(ch, dict):
                continue
            cid = ch.get("id")
            if not isinstance(cid, str) or not config.SNOWFLAKE.match(cid):
                continue
            ch_guild = ch.get("guild_id")
            if ch_guild is not None and ch_guild != guild:
                continue
            if ch.get("type") == DISCORD_CATEGORY_TYPE:
                continue
            out[cid] = ch
        return out

    def _exec_list_channels(self, live_channels, disallowed):
        out = []
        for cid, info in live_channels.items():
            rule = disallowed.get(cid)
            mode = self._channel_mode(rule)
            if mode == BLOCK_ALL:
                continue
            entry = {"channel_id": cid, "can_write": mode != BLOCK_WRITE}
            if isinstance(info.get("name"), str):
                entry["name"] = info["name"]
            if isinstance(info.get("topic"), str):
                entry["topic"] = info["topic"]
            if type(info.get("type")) is int:
                entry["type"] = info["type"]
            if info.get("type") == DISCORD_FORUM_TYPE and isinstance(info.get("available_tags"), list):
                tags = []
                for tag in info["available_tags"]:
                    if not isinstance(tag, dict):
                        continue
                    tid = tag.get("id")
                    if not isinstance(tid, str) or not config.SNOWFLAKE.match(tid):
                        continue
                    tags.append({
                        "id": tid,
                        "name": str(tag.get("name", "")),
                        "moderated": bool(tag.get("moderated", False)),
                    })
                entry["available_tags"] = tags
            if rule and rule.label:
                entry["label"] = rule.label
            out.append(entry)
        return {"channels": out}

    async def _resolve_target_channel(self, channel_id, thread_id, token, audit=None):
        """Return `channel_id` when no `thread_id` is given, or verify that `thread_id`'s Discord `parent_id` (and `guild_id` if present) matches `channel_id`."""
        if not thread_id:
            return channel_id
        try:
            status, data, _ = await self.client.channel(thread_id, token)
        except discordmod.DiscordError as e:
            raise ToolError("discord_busy" if e.kind == "busy" else "discord_down")
        if status == 429:
            raise ToolError("discord_busy")
        if status != 200 or not isinstance(data, dict):
            raise ToolError("channel_not_allowed", "Thread not found or inaccessible.")
        th_guild = data.get("guild_id")
        if th_guild is not None and th_guild != self.hub.cfg.discord_bridge_guild:
            raise ToolError("channel_not_allowed", "Thread does not belong to the configured guild.")
        if data.get("parent_id") != channel_id:
            raise ToolError("channel_not_allowed", "Thread does not belong to this guild channel.")
        if audit is not None and isinstance(data.get("name"), str) and data["name"]:
            audit["thread_name"] = data["name"]
        return thread_id

    async def _exec_list_threads(self, args, token, disallowed):
        channel_id, limit = args["channel_id"], args["limit"]
        seen, out = set(), []
        guild = self.hub.cfg.discord_bridge_guild
        if guild:
            try:
                status, data, _ = await self.client.guild_active_threads(guild, token)
                if status == 200 and isinstance(data, dict) and isinstance(data.get("threads"), list):
                    for raw in data["threads"]:
                        if isinstance(raw, dict) and raw.get("parent_id") == channel_id:
                            t = discordtools.format_thread(raw)
                            if t and t["id"] not in seen and self._channel_mode(disallowed.get(t["id"])) != BLOCK_ALL:
                                seen.add(t["id"])
                                out.append(t)
            except discordmod.DiscordError:
                pass
        if args["include_archived"] and len(out) < limit:
            try:
                status, data, _ = await self.client.channel_archived_threads(channel_id, token, limit=limit)
                if status == 200 and isinstance(data, dict) and isinstance(data.get("threads"), list):
                    for raw in data["threads"]:
                        t = discordtools.format_thread(raw)
                        if t and t["id"] not in seen and (not t["parent_id"] or t["parent_id"] == channel_id) and self._channel_mode(disallowed.get(t["id"])) != BLOCK_ALL:
                            seen.add(t["id"])
                            out.append(t)
            except discordmod.DiscordError:
                pass
        return {"channel_id": channel_id, "threads": out[:limit]}

    async def _fetch_messages(self, target_id, token, limit, before=None, after=None):
        try:
            status, data, _ = await self.client.channel_messages(target_id, token, limit=limit, before=before, after=after)
        except discordmod.DiscordError as e:
            raise ToolError("discord_busy" if e.kind == "busy" else "discord_down")
        if status == 429:
            raise ToolError("discord_busy")
        if status == 403:
            raise ToolError("channel_not_allowed", "Discord bot does not have permission to read this channel.")
        if status != 200 or not isinstance(data, list):
            raise ToolError("discord_error")
        return [m for m in (discordtools.format_message(raw) for raw in data) if m is not None]

    async def _exec_read_messages(self, args, token, audit=None):
        target_id = await self._resolve_target_channel(args["channel_id"], args.get("thread_id"), token, audit=audit)
        messages = await self._fetch_messages(target_id, token, args["limit"], before=args["before"], after=args["after"])
        out = {"channel_id": args["channel_id"], "messages": messages}
        if args.get("thread_id"):
            out["thread_id"] = args["thread_id"]
        return out

    async def _exec_search_messages(self, args, token, audit=None):
        target_id = await self._resolve_target_channel(args["channel_id"], args.get("thread_id"), token, audit=audit)
        messages = await self._fetch_messages(target_id, token, args["scan_limit"], before=args["before"])
        needle = args["query"].lower()
        author_needle = args["author"].lower() if args["author"] else None
        matched = []
        for m in messages:
            if needle not in m["content"].lower():
                continue
            if author_needle and author_needle not in m["author"].lower():
                continue
            matched.append(m)
            if len(matched) >= args["limit"]:
                break
        out = {"channel_id": args["channel_id"], "scanned": len(messages), "messages": matched}
        if args.get("thread_id"):
            out["thread_id"] = args["thread_id"]
        return out

    async def _exec_post_message(self, args, token, audit=None):
        target_id = await self._resolve_target_channel(args["channel_id"], args.get("thread_id"), token, audit=audit)
        embeds = [args["embed"]] if args["embed"] is not None else None
        try:
            status, data, _ = await self.client.post_message(target_id, token, content=args["content"], embeds=embeds)
        except discordmod.DiscordError as e:
            raise ToolError("discord_busy" if e.kind == "busy" else "discord_down")
        if status == 429:
            raise ToolError("discord_busy")
        if status == 403:
            raise ToolError("channel_not_allowed", "Discord bot does not have permission to post to this channel.")
        if status not in (200, 201) or not isinstance(data, dict) or not isinstance(data.get("id"), str):
            raise ToolError("discord_error")
        out = {"id": data["id"], "channel_id": args["channel_id"], "timestamp": str(data.get("timestamp", ""))}
        if args.get("thread_id"):
            out["thread_id"] = args["thread_id"]
        return out

    async def _exec_update_thread(self, args, token, audit=None):
        target_id = await self._resolve_target_channel(args["channel_id"], args["thread_id"], token, audit=audit)
        try:
            status, data, _ = await self.client.update_thread(target_id, token, args["patch"])
        except discordmod.DiscordError as e:
            raise ToolError("discord_busy" if e.kind == "busy" else "discord_down")
        if status == 429:
            raise ToolError("discord_busy")
        if status == 403:
            raise ToolError("channel_not_allowed", "Discord bot does not have permission to update this thread.")
        if status == 400:
            raise ToolError("bad_args", "Discord rejected the thread update fields.")
        if status not in (200, 201) or not isinstance(data, dict) or not isinstance(data.get("id"), str):
            raise ToolError("discord_error")
        meta = data.get("thread_metadata") if isinstance(data.get("thread_metadata"), dict) else {}
        raw_tags = data.get("applied_tags") if isinstance(data.get("applied_tags"), list) else []
        applied_tags = [t for t in raw_tags if isinstance(t, str) and config.SNOWFLAKE.match(t)]
        return {
            "channel_id": args["channel_id"],
            "thread_id": target_id,
            "archived": bool(meta.get("archived", False)),
            "locked": bool(meta.get("locked", False)),
            "applied_tags": applied_tags,
            "name": str(data.get("name", "")),
        }

    async def _discord_request(self, token, method, path, payload=None):
        """Only return successful Discord objects. Never forward upstream error bodies."""
        try:
            status, data, _ = await self.client.bot_json(method, path, token, payload)
        except discordmod.DiscordError as e:
            raise ToolError("discord_busy" if e.kind == "busy" else "discord_down")
        if status == 429:
            raise ToolError("discord_busy")
        if status in (401, 403, 404):
            raise ToolError("channel_not_allowed", "Discord target is inaccessible or missing.")
        if status == 400:
            raise ToolError("bad_args", "Discord rejected the request.")
        if method in ("DELETE", "PUT") and status == 204:
            return {}
        if status not in (200, 201) or not isinstance(data, dict):
            raise ToolError("discord_error")
        return data

    async def _require_bot_author(self, token, path, target, message_id):
        message = await self._discord_request(token, "GET", path)
        if message.get("id") != message_id or message.get("channel_id") != target:
            raise ToolError("discord_error")
        if self.bot_identity is None or self.bot_identity[0] != token:
            me = await self._discord_request(token, "GET", "/users/@me")
            if not isinstance(me.get("id"), str) or not config.SNOWFLAKE.match(me["id"]):
                raise ToolError("discord_error")
            self.bot_identity = (token, me["id"])
        author = message.get("author")
        if not isinstance(author, dict) or author.get("id") != self.bot_identity[1]:
            raise ToolError("not_bot_author")

    async def _message_action(self, name, args, token, audit):
        target = await self._resolve_target_channel(args["channel_id"], args.get("thread_id"), token, audit)
        mid = args["message_id"]
        base = "/channels/%s/messages" % target
        path = "%s/%s" % (base, mid)
        result = {"channel_id": args["channel_id"], "message_id": mid}
        if args.get("thread_id"):
            result["thread_id"] = target
        if name == "pin_message":
            method = "PUT" if args["pinned"] else "DELETE"
            await self._discord_request(token, method, "%s/pins/%s" % (base, mid))
            result["pinned"] = args["pinned"]
        elif name == "add_reaction":
            emoji = urllib.parse.quote(args["emoji"], safe="")
            await self._discord_request(token, "PUT", path + "/reactions/%s/@me" % emoji)
        else:
            await self._require_bot_author(token, path, target, mid)
            if name == "delete_message":
                await self._discord_request(token, "DELETE", path)
            else:
                payload = {"content": args["content"], "allowed_mentions": {"parse": []}}
                if args["embed"] is not None:
                    payload["embeds"] = [args["embed"]]
                await self._discord_request(token, "PATCH", path, payload)
        return result

    async def _create_thread(self, args, channel, token, audit, disallowed):
        parent = args["channel_id"]
        forum = channel.get("type") == DISCORD_FORUM_TYPE
        payload = {"name": args["name"]}
        message = {"content": args["content"], "allowed_mentions": {"parse": []}}
        if forum:
            payload.update(message=message, applied_tags=args.get("applied_tags", []))
        elif channel.get("type") == 0 and "applied_tags" not in args:
            payload["type"] = 11  # GUILD_PUBLIC_THREAD
        else:
            raise ToolError("bad_args", "Use a text or forum channel. Only forums support applied_tags.")
        data = await self._discord_request(token, "POST", "/channels/%s/threads" % parent, payload)
        tid = data.get("id")
        if (not isinstance(tid, str) or not config.SNOWFLAKE.match(tid) or data.get("parent_id") != parent
                or data.get("guild_id", self.hub.cfg.discord_bridge_guild) != self.hub.cfg.discord_bridge_guild
                or tid in disallowed):
            raise ToolError("discord_error")
        audit.update(thread_id=tid, thread_name=args["name"])
        if not forum:
            try:
                await self._discord_request(token, "POST", "/channels/%s/messages" % tid, message)
            except ToolError as e:
                raise ToolError(e.code, "Thread %s was created but its first message failed. Retry with post_message." % tid)
        return {"channel_id": parent, "thread_id": tid}

    async def _forum_settings(self, name, args, token):
        cid = args["channel_id"]
        path = "/channels/%s" % cid
        if name == "update_forum_guidelines":
            await self._discord_request(token, "PATCH", path, {"topic": args["topic"]})
            return {"channel_id": cid}
        # Discord replaces the entire list. Serialize read/modify/write within this bridge.
        async with self.forum_tag_lock:
            current = await self._discord_request(token, "GET", path)
            if (current.get("id") != cid or current.get("type") != DISCORD_FORUM_TYPE
                    or current.get("guild_id", self.hub.cfg.discord_bridge_guild) != self.hub.cfg.discord_bridge_guild):
                raise ToolError("channel_not_allowed")
            tags = self._forum_tags(current)
            requested = {tag.casefold(): tag for tag in args["tags"]}
            existing = {tag["name"].casefold(): tag for tag in tags}
            action = args["action"]
            if action == "remove":
                tags = [tag for tag in tags if tag["name"].casefold() not in requested]
            elif action == "add":
                tags.extend({"name": label} for key, label in requested.items() if key not in existing)
            else:
                tags = [existing.get(key, {"name": label}) for key, label in requested.items()]
            if len(tags) > 20:
                raise ToolError("bad_args", "A forum supports at most 20 tags.")
            updated = await self._discord_request(token, "PATCH", path, {"available_tags": tags})
        return {"channel_id": cid, "available_tags": [
            {"id": tag["id"], "name": tag["name"], "moderated": bool(tag.get("moderated"))}
            for tag in self._forum_tags(updated)
        ]}

    @staticmethod
    def _forum_tags(channel):
        raw = channel.get("available_tags")
        if not isinstance(raw, list):
            raise ToolError("discord_error")
        tags = []
        for tag in raw:
            if (not isinstance(tag, dict) or not isinstance(tag.get("name"), str)
                    or not isinstance(tag.get("id"), str) or not config.SNOWFLAKE.match(tag["id"])):
                raise ToolError("discord_error")
            tags.append({k: tag[k] for k in ("id", "name", "moderated", "emoji_id", "emoji_name") if k in tag})
        return tags
