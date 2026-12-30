"""Multi-shard game server directory, aggregator, and drain-aware placement door (Phase 2A, docs/LOAD_BALANCING.md).

Maintains a configured list of `ants_server` shards (parsed from `ANTS_SERVER_SHARDS`, defaulting to the
single-shard `ants-server` when unset), polls `/readyz`, `/busy`, `/lobbies`, and `/live` across shards,
merges public/private lobbies and live matches with `shard` and `ws_path` metadata, and selects the
least-loaded ready shard for new room placement while skipping draining (`503 /readyz`) or unreachable shards.

No internal hostnames, ports, or upstream error text are ever exposed in HTTP responses or logs.
"""
import asyncio
import dataclasses
import ipaddress
import json
import re
import time

from . import discord as discordmod, http, limits as limitmod

ROUTE_PREFIX = "/hub/shards"
SHARD_ID = re.compile(r"[a-z0-9_-]{1,32}\Z")
SHARD_HOST = re.compile(r"[A-Za-z0-9](?:[A-Za-z0-9.-]{0,251}[A-Za-z0-9])?\Z")
LIVE_ID_RE = re.compile(r"[A-Za-z0-9_]{1,24}-[0-9]{8}-[0-9]{6}Z(?:-[0-9]{1,4})?\Z")
APP_VERSION_RE = re.compile(r"[vV]?(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})(?:-([0-9A-Za-z.-]{1,32}))?\Z")
X_ANTS_LIVE_RE = re.compile(r"now=[0-9]{1,9}; shown=[0-9]{1,9}; delay=[0-9]{1,9}\Z")
LIVE_SNAPSHOT_MAX_BYTES = 17 * 1024 * 1024
DEFAULT_WS_PORT = 4002
DEFAULT_REPLAY_PORT = 4020
MAX_SHARDS = 64
MIN_POLL_SECONDS = 0.5
MAX_POLL_SECONDS = 60.0
DEFAULT_POLL_SECONDS = 2.0
USER_AGENT = "AntsHub/1"
read_answer = discordmod.Discord.read_answer


def _refuse_constant(name):
    raise ValueError(name)


def _safe_int(value, default=0):
    if isinstance(value, bool):
        return default
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


def _parse_app_version(raw):
    """Validate and normalize a release version string (`v0.30.3` / `0.30.3`) into `(sort_key, 'vMAJOR.MINOR.PATCH')`."""
    if not isinstance(raw, str):
        return None
    m = APP_VERSION_RE.match(raw.strip())
    if not m:
        return None
    major, minor, patch = int(m.group(1)), int(m.group(2)), int(m.group(3))
    pre = m.group(4) or ""
    tag = "v%d.%d.%d%s" % (major, minor, patch, ("-" + pre) if pre else "")
    sort_key = (major, minor, patch, 0 if pre else 1, pre)
    return sort_key, tag


def _valid_host(host):
    if not host:
        return False
    if host.startswith("[") and host.endswith("]"):
        inner = host[1:-1]
        try:
            ip = ipaddress.ip_address(inner)
        except ValueError:
            return False
        return ip.version == 6 and not (ip.ipv4_mapped or ip).is_link_local
    if ":" in host:
        return False
    if not SHARD_HOST.match(host):
        return False
    # Reject malformed dotted-quads like 999.999.999.999 or leading-zero octets
    if all(c.isdigit() or c == "." for c in host):
        try:
            ip = ipaddress.ip_address(host)
        except ValueError:
            return False
        return ip.version == 4 and not ip.is_link_local
    return ".." not in host and not any(label.startswith("-") or label.endswith("-") for label in host.split("."))


def _parse_port(text):
    if not text or not text.isdigit() or (len(text) > 1 and text.startswith("0")):
        return None
    port = int(text)
    return port if 1 <= port <= 65535 else None


@dataclasses.dataclass(frozen=True)
class ShardSpec:
    """Immutable configuration for one `ants_server` shard."""
    id: str
    host: str
    ws_port: int = DEFAULT_WS_PORT
    replay_port: int = DEFAULT_REPLAY_PORT
    ws_path: str = ""

    def __post_init__(self):
        if not self.ws_path:
            object.__setattr__(self, "ws_path", "/ws/" + self.id)


DEFAULT_SINGLE_SHARD = ShardSpec(
    id="default",
    host="ants-server",
    ws_port=DEFAULT_WS_PORT,
    replay_port=DEFAULT_REPLAY_PORT,
    ws_path="/ws",
)


def _parse_host_ports(target):
    """Parse `host`, `host:ws_port`, or `host:ws_port:replay_port` (supporting bracketed IPv6)."""
    if not target:
        return None
    if target.startswith("["):
        end = target.find("]")
        if end < 0:
            return None
        host = target[:end + 1]
        rest = target[end + 1:]
        if not rest:
            ports = []
        elif rest.startswith(":"):
            ports = rest[1:].split(":")
        else:
            return None
    else:
        parts = target.split(":")
        host = parts[0]
        ports = parts[1:]
    if not _valid_host(host) or len(ports) > 2:
        return None
    ws_port = DEFAULT_WS_PORT
    replay_port = DEFAULT_REPLAY_PORT
    if len(ports) >= 1:
        ws_port = _parse_port(ports[0])
        if ws_port is None:
            return None
    if len(ports) == 2:
        replay_port = _parse_port(ports[1])
        if replay_port is None:
            return None
    return host, ws_port, replay_port


def parse_shards(raw):
    """Parse `ANTS_SERVER_SHARDS` into a tuple of `ShardSpec`.

    Format: comma-separated `id=host[:ws_port[:replay_port]]` entries, e.g.:
      `s1=ants-server-1,s2=ants-server-2`
      `s1=127.0.0.1:4102:4120,s2=127.0.0.1:4202:4220`

    Returns `()` when `raw` is empty/whitespace. Raises `ValueError` on invalid syntax,
    duplicate shard IDs, or exceeding `MAX_SHARDS` (never echoing the raw value).
    """
    text = (raw or "").strip()
    if not text:
        return ()
    problem = ValueError(
        "ANTS_SERVER_SHARDS must be a comma-separated list of id=host[:ws_port[:replay_port]] entries "
        "(id: 1-32 lowercase letters, digits, '-' or '_'; up to %d shards)" % MAX_SHARDS
    )
    entries = text.split(",")
    if len(entries) > MAX_SHARDS:
        raise problem
    seen = set()
    out = []
    for entry in entries:
        item = entry.strip()
        if not item or "=" not in item:
            raise problem
        shard_id, _, target = item.partition("=")
        shard_id = shard_id.strip()
        target = target.strip()
        if not SHARD_ID.match(shard_id) or shard_id in seen:
            raise problem
        parsed = _parse_host_ports(target)
        if parsed is None:
            raise problem
        host, ws_port, replay_port = parsed
        seen.add(shard_id)
        out.append(ShardSpec(id=shard_id, host=host, ws_port=ws_port, replay_port=replay_port, ws_path="/ws/" + shard_id))
    return tuple(out)


def resolve_shards(raw):
    """Parse `ANTS_SERVER_SHARDS`, defaulting to `(DEFAULT_SINGLE_SHARD,)` when unset/empty."""
    specs = parse_shards(raw)
    return specs if specs else (DEFAULT_SINGLE_SHARD,)


@dataclasses.dataclass
class ShardState:
    """Latest polled health, readiness, load, and room lists for one shard."""
    spec: ShardSpec
    reachable: bool = False
    ready: bool = False
    draining: bool = False
    restoring: int = 0
    matches: int = 0
    players: int = 0
    lobbies: tuple = ()
    public_lobby_count: int = 0
    live: tuple = ()
    sim_rules: int = None
    protocol: int = None
    version: str = None
    stats: dict = dataclasses.field(default_factory=dict)
    last_poll: float = float("-inf")
    last_ok: float = float("-inf")

    @property
    def drain_safe(self):
        """True when this shard is reachable, draining, and has zero active matches and zero restoring rooms."""
        return bool(self.reachable and self.draining and self.matches == 0 and self.restoring == 0)


async def fetch_json(host, port, path, body_max, connect_seconds=2.0, total_seconds=3.0):
    """Strict HTTP/1.1 GET returning `(status, dict)` or `None` on error/timeout/invalid JSON."""
    connect_host = host[1:-1] if host.startswith("[") and host.endswith("]") else host
    host_header = "%s:%d" % (host, port)
    lines = [
        "GET %s HTTP/1.1" % path,
        "Host: " + host_header,
        "User-Agent: " + USER_AGENT,
        "Accept: application/json",
        "Accept-Encoding: identity",
        "Connection: close",
    ]
    raw_req = ("\r\n".join(lines) + "\r\n\r\n").encode("ascii")

    async def _exchange():
        reader, writer = await asyncio.wait_for(asyncio.open_connection(connect_host, port, limit=65536), connect_seconds)
        try:
            writer.write(raw_req)
            await writer.drain()
            status, body, _ = await read_answer(None, reader, body_max)
        finally:
            writer.transport.abort()
        if 300 <= status < 400:
            return None
        data = json.loads(body.decode("utf-8"), parse_constant=_refuse_constant) if body else None
        if not isinstance(data, dict):
            return None
        return status, data

    try:
        return await asyncio.wait_for(_exchange(), total_seconds)
    except (asyncio.TimeoutError, OSError, ValueError, EOFError, UnicodeError, RecursionError, discordmod.DiscordError):
        return None


async def fetch_raw(host, port, path, body_max, connect_seconds=2.0, total_seconds=10.0, accept="*/*"):
    """Strict HTTP/1.1 GET returning `(status, body_bytes, headers_dict)` or `None` on error/timeout."""
    connect_host = host[1:-1] if host.startswith("[") and host.endswith("]") else host
    host_header = "%s:%d" % (host, port)
    lines = [
        "GET %s HTTP/1.1" % path,
        "Host: " + host_header,
        "User-Agent: " + USER_AGENT,
        "Accept: " + accept,
        "Accept-Encoding: identity",
        "Connection: close",
    ]
    raw_req = ("\r\n".join(lines) + "\r\n\r\n").encode("ascii")

    async def _exchange():
        reader, writer = await asyncio.wait_for(asyncio.open_connection(connect_host, port, limit=65536), connect_seconds)
        try:
            writer.write(raw_req)
            await writer.drain()
            status, body, fields = await read_answer(None, reader, body_max)
        finally:
            writer.transport.abort()
        if 300 <= status < 400:
            return None
        return status, body, fields

    try:
        return await asyncio.wait_for(_exchange(), total_seconds)
    except (asyncio.TimeoutError, OSError, ValueError, EOFError, UnicodeError, RecursionError, discordmod.DiscordError):
        return None


def _binary_response(status, payload, content_type="application/octet-stream", headers=None):
    """Build an HTTP/1.1 binary response with strict header validation and no-store/nosniff defaults."""
    lines = [
        "HTTP/1.1 %d %s" % (status, http.REASONS.get(status, "Status")),
        "Content-Type: " + content_type,
        "Content-Length: %d" % len(payload),
        "Cache-Control: no-store",
        "X-Content-Type-Options: nosniff",
        "Connection: close",
    ]
    for name, value in (headers or {}).items():
        if not http.HEADER_NAME.match(name) or not http.HEADER_VALUE.match(str(value)):
            raise ValueError("unsafe header")
        lines.append("%s: %s" % (name, value))
    return ("\r\n".join(lines) + "\r\n\r\n").encode("latin-1") + payload


class ShardDirectory:
    """Polls configured `ants_server` shards, merges lobbies/live/stats views, and performs drain-aware placement."""

    def __init__(self, specs=None, *, limits=None, clock=time.monotonic, poll_seconds=DEFAULT_POLL_SECONDS,
                 stale_seconds=None, fetcher=None, raw_fetcher=None, log=None):
        resolved = tuple(specs) if specs else (DEFAULT_SINGLE_SHARD,)
        self.specs = resolved
        self.limits = limits or limitmod.Limits()
        self.clock = clock
        self.poll_seconds = float(poll_seconds)
        self.stale_seconds = float(stale_seconds) if stale_seconds is not None else max(15.0, self.poll_seconds * 5.0)
        self.fetcher = fetcher
        self.raw_fetcher = raw_fetcher
        self.log = log
        self.states = tuple(ShardState(spec=s) for s in self.specs)
        self._by_id = {st.spec.id: st for st in self.states}
        self._task = None
        self._pick_counter = 0
        self._pick_seq = {}

    @classmethod
    def from_env(cls, env, **kwargs):
        raw = env.get("ANTS_SERVER_SHARDS", "") if env else ""
        return cls(resolve_shards(raw), **kwargs)

    @property
    def is_single_default(self):
        return len(self.specs) == 1 and self.specs[0].ws_path == "/ws"

    def state_of(self, shard_id):
        return self._by_id.get(shard_id)

    def _is_fresh(self, state, now):
        return state.reachable and (now - state.last_ok) <= self.stale_seconds

    async def _get_json(self, host, port, path, body_max):
        if self.fetcher is not None:
            return await self.fetcher(host, port, path, body_max)
        return await fetch_json(
            host,
            port,
            path,
            body_max,
            connect_seconds=self.limits.shard_connect_seconds,
            total_seconds=self.limits.shard_poll_timeout_seconds,
        )

    async def _get_raw(self, host, port, path, body_max):
        if self.raw_fetcher is not None:
            return await self.raw_fetcher(host, port, path, body_max)
        return await fetch_raw(
            host,
            port,
            path,
            body_max,
            connect_seconds=self.limits.shard_connect_seconds,
            total_seconds=max(10.0, self.limits.shard_poll_timeout_seconds),
        )

    def register_shard(self, spec):
        """Dynamically add or update a shard at runtime without restarting the hub.

        Returns `(created_bool, ShardState)`. Raises `ValueError` if invalid or over `MAX_SHARDS`.
        """
        if not isinstance(spec, ShardSpec) or not SHARD_ID.match(spec.id) or not _valid_host(spec.host):
            raise ValueError("invalid shard spec")
        existing = self._by_id.get(spec.id)
        if existing is not None:
            updated = ShardState(spec=spec)
            self.states = tuple(updated if st.spec.id == spec.id else st for st in self.states)
            self.specs = tuple(st.spec for st in self.states)
            self._by_id[spec.id] = updated
            return False, updated
        if len(self.states) >= MAX_SHARDS:
            raise ValueError("too many shards")
        added = ShardState(spec=spec)
        self.states = self.states + (added,)
        self.specs = tuple(st.spec for st in self.states)
        self._by_id[spec.id] = added
        return True, added

    def unregister_shard(self, shard_id, *, force=False, now=None):
        """Dynamically remove a shard from the directory.

        Returns `"missing"` if absent, `"busy"` if `not force` and the shard is fresh with active matches
        or restoring rooms (guarding zero-drop scale-down), or `"removed"` once dropped.
        """
        st = self._by_id.get(shard_id)
        if st is None:
            return "missing"
        now = self.clock() if now is None else now
        if not force and self._is_fresh(st, now) and (st.matches > 0 or st.restoring > 0):
            return "busy"
        self.states = tuple(item for item in self.states if item.spec.id != shard_id)
        self.specs = tuple(item.spec for item in self.states)
        self._by_id.pop(shard_id, None)
        self._pick_seq.pop(shard_id, None)
        return "removed"

    async def poll_shard(self, state):
        """Poll one shard's `/readyz`, `/busy`, `/stats`, `/lobbies`, and `/live` endpoints."""
        spec = state.spec
        body_max = self.limits.shard_body_max
        ready_res = await self._get_json(spec.host, spec.ws_port, "/readyz", body_max)
        now = self.clock()
        state.last_poll = now
        if ready_res is None:
            state.reachable = False
            state.ready = False
            state.lobbies = ()
            state.public_lobby_count = 0
            state.live = ()
            state.stats = {}
            return state
        status, rdata = ready_res
        if status not in (200, 503):
            state.reachable = False
            state.ready = False
            state.lobbies = ()
            state.public_lobby_count = 0
            state.live = ()
            state.stats = {}
            return state

        draining = bool(rdata.get("draining", False))
        restoring = max(0, _safe_int(rdata.get("restoring", 0), 0))
        ready = (status == 200) and (rdata.get("ok") is True) and (not draining) and (restoring == 0)
        state.reachable = True
        state.ready = ready
        state.draining = draining
        state.restoring = restoring
        state.last_ok = now

        async def occupancy():
            # A launch between reads can produce an overlap (live wins in the
            # grid). Reading live first could instead lose both rows.
            lobbies = await self._get_json(spec.host, spec.replay_port, "/lobbies", body_max)
            live = await self._get_json(spec.host, spec.replay_port, "/live", body_max)
            return lobbies, live

        busy_res, stats_res, (lobbies_res, live_res) = await asyncio.gather(
            self._get_json(spec.host, spec.ws_port, "/busy", body_max),
            self._get_json(spec.host, spec.ws_port, "/stats", body_max),
            occupancy(),
        )

        if busy_res is not None and busy_res[0] == 200:
            bdata = busy_res[1]
            state.matches = max(0, _safe_int(bdata.get("matches", 0), 0))
            state.players = max(0, _safe_int(bdata.get("players", 0), 0))

        if stats_res is not None and stats_res[0] == 200 and isinstance(stats_res[1], dict):
            cleaned = {}
            for k, v in stats_res[1].items():
                if isinstance(k, str) and len(k) <= 48 and isinstance(v, int) and not isinstance(v, bool) and v >= 0:
                    cleaned[k] = v
            state.stats = cleaned
        else:
            state.stats = {}

        if lobbies_res is not None and lobbies_res[0] == 200 and isinstance(lobbies_res[1].get("lobbies"), list):
            raw_lobbies = [row for row in lobbies_res[1]["lobbies"] if isinstance(row, dict)]
            state.lobbies = tuple(raw_lobbies)
            state.public_lobby_count = sum(1 for row in raw_lobbies if not row.get("private"))
        else:
            state.lobbies = ()
            state.public_lobby_count = 0

        if live_res is not None and live_res[0] == 200 and isinstance(live_res[1].get("live"), list):
            raw_live = [row for row in live_res[1]["live"] if isinstance(row, dict)]
            state.live = tuple(raw_live)
            sr = live_res[1].get("sim_rules")
            if isinstance(sr, int) and not isinstance(sr, bool):
                state.sim_rules = sr
            proto = live_res[1].get("protocol")
            if isinstance(proto, int) and not isinstance(proto, bool) and 1 <= proto <= 65535:
                state.protocol = proto
            parsed_ver = _parse_app_version(live_res[1].get("version"))
            if parsed_ver is not None:
                state.version = parsed_ver[1]
        else:
            state.live = ()

        return state

    async def poll_once(self):
        """Poll all configured shards concurrently."""
        await asyncio.gather(*(self.poll_shard(st) for st in self.states), return_exceptions=True)

    async def _loop(self):
        while True:
            try:
                await self.poll_once()
            except asyncio.CancelledError:
                raise
            except Exception as e:
                if self.log is not None:
                    self.log.event("error", kind=type(e).__name__, where="shards")
            await asyncio.sleep(self.poll_seconds)

    def start(self):
        if self._task is None or self._task.done():
            self._task = asyncio.ensure_future(self._loop())

    def stop(self):
        if self._task is not None:
            self._task.cancel()
            self._task = None

    # ---- Aggregated views & placement --------------------------------------------------------------------------

    def live_protocol(self, now=None):
        """Return the live game protocol version reported by fresh shards (preferring ready non-draining shards)."""
        now = self.clock() if now is None else now
        fresh = [st for st in self.states if self._is_fresh(st, now) and st.protocol is not None]
        if not fresh:
            return None
        for st in fresh:
            if st.ready and not st.draining and st.restoring == 0:
                return st.protocol
        return fresh[0].protocol

    def live_version(self, now=None):
        """Return the live release version (`vMAJOR.MINOR.PATCH`) reported by fresh shards (preferring ready non-draining shards and highest semver)."""
        now = self.clock() if now is None else now
        fresh = []
        for st in self.states:
            if not self._is_fresh(st, now) or not st.version:
                continue
            parsed = _parse_app_version(st.version)
            if parsed is not None:
                fresh.append((st, parsed[0], parsed[1]))
        if not fresh:
            return None
        ready = [item for item in fresh if item[0].ready and not item[0].draining and item[0].restoring == 0]
        pool = ready if ready else fresh
        return max(pool, key=lambda item: item[1])[2]

    def merged_lobbies(self, now=None):
        """Merge public and private lobbies across all fresh reachable shards (including draining shards).

        Public rows come first (with `count` counting public rows only), followed by private rows.
        Every row is tagged with `shard` and `ws_path`. Returns `None` if no shard is reachable/fresh.
        """
        now = self.clock() if now is None else now
        fresh = [st for st in self.states if self._is_fresh(st, now)]
        if not fresh:
            return None
        public_rows = []
        private_rows = []
        for st in fresh:
            for row in st.lobbies:
                tagged = dict(row)
                tagged["shard"] = st.spec.id
                tagged["ws_path"] = st.spec.ws_path
                if tagged.get("private"):
                    private_rows.append(tagged)
                else:
                    public_rows.append(tagged)
        out = {"format": 1, "lobbies": public_rows + private_rows, "count": len(public_rows)}
        proto = self.live_protocol(now)
        if proto is not None:
            out["protocol"] = proto
        ver = self.live_version(now)
        if ver is not None:
            out["version"] = ver
        return out

    def merged_live(self, now=None):
        """Merge live matches across all fresh reachable shards (including draining shards).

        Tags each row with `shard`, `ws_path`, `raw_id`, and `live_path`. In multi-shard mode,
        `id` is shard-prefixed (`<shard>/<raw_id>`); in default single-shard mode, `id` stays `<raw_id>`.
        Returns `None` if no shard is reachable/fresh.
        """
        now = self.clock() if now is None else now
        fresh = [st for st in self.states if self._is_fresh(st, now)]
        if not fresh:
            return None
        rows = []
        sim_rules = None
        single = self.is_single_default
        for st in fresh:
            if sim_rules is None and st.sim_rules is not None:
                sim_rules = st.sim_rules
            for row in st.live:
                tagged = dict(row)
                raw_id = str(row.get("id", ""))
                tagged["shard"] = st.spec.id
                tagged["ws_path"] = st.spec.ws_path
                tagged["raw_id"] = raw_id
                if not raw_id:
                    tagged["id"] = ""
                    tagged["live_path"] = ""
                elif single:
                    tagged["id"] = raw_id
                    tagged["live_path"] = "/live/" + raw_id
                else:
                    prefixed = "%s/%s" % (st.spec.id, raw_id)
                    tagged["id"] = prefixed
                    tagged["live_path"] = ROUTE_PREFIX + "/live/" + prefixed
                rows.append(tagged)
        out = {"count": len(rows), "live": rows}
        if sim_rules is not None:
            out["sim_rules"] = sim_rules
        proto = self.live_protocol(now)
        if proto is not None:
            out["protocol"] = proto
        ver = self.live_version(now)
        if ver is not None:
            out["version"] = ver
        return out

    def aggregated_stats(self, now=None):
        """Aggregate numeric `/stats` counters across all fresh reachable shards."""
        now = self.clock() if now is None else now
        fresh = [st for st in self.states if self._is_fresh(st, now)]
        if not fresh:
            return None
        totals = {}
        for st in fresh:
            for k, v in st.stats.items():
                totals[k] = totals.get(k, 0) + v
        totals["ready_shards"] = sum(1 for st in fresh if st.ready and not st.draining and st.restoring == 0)
        totals["draining_shards"] = sum(1 for st in fresh if st.draining)
        totals["reachable_shards"] = len(fresh)
        totals["total_shards"] = len(self.states)
        return totals

    async def fetch_live_snapshot(self, shard_id, raw_id):
        """Fetch raw live snapshot bytes (and validated `X-Ants-Live` header) from a specific shard."""
        if not SHARD_ID.match(shard_id or "") or not LIVE_ID_RE.match(raw_id or ""):
            return None
        st = self._by_id.get(shard_id)
        if st is None:
            return None
        res = await self._get_raw(st.spec.host, st.spec.replay_port, "/live/" + raw_id, LIVE_SNAPSHOT_MAX_BYTES)
        if res is None:
            return None
        status, body, fields = res
        live_hdr = fields.get("x-ants-live") if isinstance(fields, dict) else None
        if live_hdr is not None and not X_ANTS_LIVE_RE.match(live_hdr):
            live_hdr = None
        return status, body, live_hdr

    def aggregated_busy(self, now=None):
        """Aggregate active match/player counts and shard readiness across all configured shards."""
        now = self.clock() if now is None else now
        fresh = [st for st in self.states if self._is_fresh(st, now)]
        if not fresh:
            return None
        return {
            "matches": sum(st.matches for st in fresh),
            "players": sum(st.players for st in fresh),
            "ready_shards": sum(1 for st in fresh if st.ready and not st.draining and st.restoring == 0),
            "draining_shards": sum(1 for st in fresh if st.draining),
            "reachable_shards": len(fresh),
            "total_shards": len(self.states),
        }

    def pick_shard(self, now=None, exclude=None):
        """Choose the least-loaded ready shard for hosting a new room, skipping draining/restoring/unreachable shards.

        Load key: `(matches, players, public_lobby_count)` ascending; exact ties rotate via least-recently-picked
        so burst room creations spread evenly across idle shards. Returns `None` if no shard is ready.
        """
        now = self.clock() if now is None else now
        blocked = set(exclude) if exclude else ()
        candidates = [
            st for st in self.states
            if self._is_fresh(st, now)
            and st.ready
            and not st.draining
            and st.restoring == 0
            and st.spec.id not in blocked
        ]
        if not candidates:
            return None
        chosen = min(
            candidates,
            key=lambda st: (st.matches, st.players, st.public_lobby_count, self._pick_seq.get(st.spec.id, 0), st.spec.id),
        )
        self._pick_counter += 1
        self._pick_seq[chosen.spec.id] = self._pick_counter
        return chosen

    def snapshot(self, now=None):
        """Public directory status snapshot (safe to return over HTTP: no hostnames or ports)."""
        now = self.clock() if now is None else now
        items = []
        ready_count = 0
        total_matches = total_players = total_lobbies = total_live = 0
        for st in self.states:
            fresh = self._is_fresh(st, now)
            ready = bool(fresh and st.ready and not st.draining and st.restoring == 0)
            if ready:
                ready_count += 1
            if fresh:
                total_matches += st.matches
                total_players += st.players
                total_lobbies += st.public_lobby_count
                total_live += len(st.live)
            items.append({
                "id": st.spec.id,
                "ws_path": st.spec.ws_path,
                "reachable": fresh,
                "ready": ready,
                "draining": bool(fresh and st.draining),
                "restoring": st.restoring if fresh else 0,
                "matches": st.matches if fresh else 0,
                "players": st.players if fresh else 0,
                "lobbies": st.public_lobby_count if fresh else 0,
                "live": len(st.live) if fresh else 0,
                "drain_safe": bool(fresh and st.drain_safe),
            })
        return {
            "shards": items,
            "ready_count": ready_count,
            "total_count": len(items),
            "totals": {
                "matches": total_matches,
                "players": total_players,
                "lobbies": total_lobbies,
                "live": total_live,
            },
        }


class ShardDoor:
    """HTTP door mounted on the hub at `/hub/shards*`."""

    def __init__(self, hub, directory=None):
        self.hub = hub
        self.directory = directory
        self.rate = limitmod.RateByAddress(hub.limits.shards_burst, hub.limits.shards_refill_seconds)

    def start(self):
        if self.directory is not None:
            self.directory.start()

    def stop(self):
        if self.directory is not None:
            self.directory.stop()

    def forget_idle(self, now):
        self.rate.forget_idle(now)

    def ensure_directory(self):
        """Promote single-shard fallback to an active `ShardDirectory` when shards are dynamically added."""
        if self.directory is None:
            self.directory = ShardDirectory(
                (),
                limits=self.hub.limits,
                clock=self.hub.clock,
                poll_seconds=self.hub.cfg.server_shards_poll_seconds,
                log=self.hub.log,
            )
            self.directory.specs = ()
            self.directory.states = ()
            self.directory._by_id = {}
        return self.directory

    def register_shard(self, raw_spec):
        """Parse and dynamically register a single `id=host[:ws[:replay]]` shard without restarting the hub."""
        specs = parse_shards(raw_spec)
        if len(specs) != 1:
            raise ValueError("expected exactly one shard spec")
        directory = self.ensure_directory()
        created, state = directory.register_shard(specs[0])
        if getattr(self.hub, "server", None) is not None:
            directory.start()
        return created, state

    def unregister_shard(self, shard_id, *, force=False):
        """Dynamically remove a shard; returns `'missing'`, `'busy'`, or `'removed'`."""
        if not SHARD_ID.match(shard_id or "") or self.directory is None:
            return "missing"
        outcome = self.directory.unregister_shard(shard_id, force=force, now=self.hub.clock())
        if outcome == "removed" and not self.directory.states:
            self.directory.stop()
            self.directory = None
        return outcome

    def live_protocol(self):
        """Return the live game protocol reported by configured shards, or None in single-shard mode."""
        if self.directory is None:
            return None
        return self.directory.live_protocol(self.hub.clock())

    def live_version(self):
        """Return the live release version reported by configured shards, or None in single-shard mode."""
        if self.directory is None:
            return None
        return self.directory.live_version(self.hub.clock())

    def status_snapshot(self):
        """Current directory status for both public `/hub/shards` and authenticated `/hub/admin/api/shards`."""
        if self.directory is None:
            return {
                "shards": [{
                    "id": DEFAULT_SINGLE_SHARD.id,
                    "ws_path": DEFAULT_SINGLE_SHARD.ws_path,
                    "reachable": True,
                    "ready": True,
                    "draining": False,
                    "restoring": 0,
                    "drain_safe": False,
                }],
                "ready_count": 1,
                "total_count": 1,
                "single_shard": True,
            }
        return self.directory.snapshot(self.hub.clock())

    async def serve(self, request, address):
        path, query = request.split()
        if query:
            return http.response(404, {"error": "not_found"})
        if request.method != "GET":
            return http.response(405, {"error": "method"}, {"Allow": "GET"})
        h = request.headers
        if h.get("content-length", "0") != "0" or "transfer-encoding" in h:
            return http.response(400, {"error": "body"})
        if not self.rate.take(address, self.hub.clock()):
            return http.response(429, {"error": "rate"}, {"Retry-After": "2"})

        live_prefix = ROUTE_PREFIX + "/live/"
        if self.directory is None:
            # Backward-compatible single-shard fallback when ANTS_SERVER_SHARDS is unset
            if path == ROUTE_PREFIX:
                return http.response(200, self.status_snapshot())
            if path == ROUTE_PREFIX + "/assign":
                return http.response(200, {
                    "shard": DEFAULT_SINGLE_SHARD.id,
                    "ws_path": DEFAULT_SINGLE_SHARD.ws_path,
                    "single_shard": True,
                })
            if path in (ROUTE_PREFIX + "/lobbies", ROUTE_PREFIX + "/live", ROUTE_PREFIX + "/busy", ROUTE_PREFIX + "/stats") or path.startswith(live_prefix):
                return http.response(503, {"error": "shards_off"})
            return http.response(404, {"error": "not_found"})

        now = self.hub.clock()
        if path == ROUTE_PREFIX:
            return http.response(200, self.directory.snapshot(now))
        if path == ROUTE_PREFIX + "/assign":
            chosen = self.directory.pick_shard(now)
            if chosen is None:
                return http.response(503, {"error": "no_ready_shard"})
            return http.response(200, {
                "shard": chosen.spec.id,
                "ws_path": chosen.spec.ws_path,
                "matches": chosen.matches,
                "players": chosen.players,
            })
        if path == ROUTE_PREFIX + "/lobbies":
            merged = self.directory.merged_lobbies(now)
            if merged is None:
                return http.response(503, {"error": "shards_unavailable"})
            return http.response(200, merged)
        if path == ROUTE_PREFIX + "/live":
            merged = self.directory.merged_live(now)
            if merged is None:
                return http.response(503, {"error": "shards_unavailable"})
            return http.response(200, merged)
        if path.startswith(live_prefix):
            rest = path[len(live_prefix):]
            if "/" not in rest:
                return http.response(404, {"error": "no_such_live_match", "ended": False, "replay": ""})
            shard_id, _, raw_id = rest.partition("/")
            if "/" in raw_id or not SHARD_ID.match(shard_id) or not LIVE_ID_RE.match(raw_id):
                return http.response(404, {"error": "no_such_live_match", "ended": False, "replay": ""})
            snap = await self.directory.fetch_live_snapshot(shard_id, raw_id)
            if snap is None:
                return http.response(404, {"error": "no_such_live_match", "ended": False, "replay": ""})
            status, body, live_hdr = snap
            if status == 200:
                hdrs = {"X-Ants-Live": live_hdr} if live_hdr else {}
                return _binary_response(200, body, "application/octet-stream", hdrs)
            if status == 404:
                try:
                    parsed = json.loads(body.decode("utf-8"), parse_constant=_refuse_constant) if body else None
                except (ValueError, UnicodeDecodeError, RecursionError):
                    parsed = None
                if isinstance(parsed, dict) and "ended" in parsed:
                    return http.response(404, parsed)
            return http.response(404, {"error": "no_such_live_match", "ended": False, "replay": ""})
        if path == ROUTE_PREFIX + "/busy":
            busy = self.directory.aggregated_busy(now)
            if busy is None:
                return http.response(503, {"error": "shards_unavailable"})
            return http.response(200, busy)
        if path == ROUTE_PREFIX + "/stats":
            stats = self.directory.aggregated_stats(now)
            if stats is None:
                return http.response(503, {"error": "shards_unavailable"})
            return http.response(200, stats)
        return http.response(404, {"error": "not_found"})
