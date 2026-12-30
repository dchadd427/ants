"""The hub process: HTTP head, WebSocket upgrade, one task per socket, and a clock that pings, drops the silent, counts who is online and keeps the database tidy.

The door of the chat is wss://<site>/hub/ws (docker/nginx.conf passes it here, with the visitor's address in X-Client-Address, and nothing else of the request but the headers named in
docs/HUB.md). Every refusal is an HTTP answer before the upgrade: 403 for an Origin that is not the site, 429 for a ninth socket of one address, 503 for the 301st socket. The pages of the
Discord login (hub/login.py) are the other five paths that nginx passes: each is one request and one answer, and a hub without the login has none of them.
"""
import asyncio
from concurrent.futures import ThreadPoolExecutor
import functools
import json
import os
import signal
import sys
import threading
import time

from . import turnstile
from . import activematch as activematchmod, admindoor, aidoor, analytics as analyticsmod, analytics_store, analyticsdoor, channels as channelsmod, chat as chatmod, config as configmod, discorddoor, gamedoor, geodata, http, images as imagesmod, imgdoor, likedoor, limits as limitmod, namepass, roles as rolesmod, session as sessionmod, settingsdoor, shards as shardsmod, store as storemod, text as textrules, ws
from . import bot_challenge
from .log import Log

WS_PATH = "/hub/ws"
PICTURE_PREFIX = "/hub/pic/"                          # the pictures (hub/pictures.py): one route for every path under it, which shapes the name itself
DESKTOP_PREFIX = "/hub/desktop/"                      # the native desktop login handoff and Bearer session routes (hub/login.py)
CONFIRM_PATH = "/hub/login/confirm"                   # the desktop login confirmation form POST (hub/login.py)
HEALTH_PATH = "/hub/healthz"
HEALTH_DEEP_PATH = "/hub/healthz?deep=1"
MAX_ASYNC_DB_WORKERS = 16                             # cap hub MariaDB worker threads well below the container pids_limit (96)
_EMPTY_PING_FRAME = ws.encode_frame(ws.PING)          # untagged RFC 6455 PING sentinel; Peer.write replaces it with a 4-byte sequence token to measure IO-thread RTT


class Peer:
    """One open WebSocket (the object that hub.chat talks to)."""

    def __init__(self, hub, writer, key, tag, identity, now):
        self.hub = hub
        self.writer = writer
        self.key = key
        self.moderation_ip = ""
        self.tag = tag
        self.identity = identity
        self.parser = ws.Parser(hub.limits.frame_max)
        self.frames = limitmod.TokenBucket(hub.limits.frame_burst, hub.limits.frame_refill_seconds, now)
        self.strikes = limitmod.Strikes(hub.limits.violations, hub.limits.violation_window)
        self.last_rx = now
        self.last_ping = now
        self.ping_seq = 0
        self.ping_pending = {}
        self.server_rtt_ms = None
        self.closed = False
        self.closed_at = None                       # when it was closed (the hub cuts a closed socket whose output is still unsent after a while)

    @property
    def closed(self):
        return self._closed

    @closed.setter
    def closed(self, value):
        self._closed = value
        peers = getattr(getattr(self.hub, "chat", None), "peers", None)
        if hasattr(peers, "version"):
            peers.version += 1                      # (a closed socket is nobody: the number of people is counted again)

    def send_text(self, data):
        self.write(ws.encode_frame(ws.TEXT, data))

    def strike(self):
        if self.strikes.add(self.hub.clock()):
            self.close(1008, "too many mistakes")

    def charge(self):
        """A refusal that is no mistake of the client's (the hub is busy, the database is full or locked) costs one frame of its budget more, so a client that keeps asking is no cheaper than one
        that makes mistakes: when the budget is gone, it is a mistake."""
        if not self.frames.take(self.hub.clock()):
            self.strike()

    def write(self, frame):
        if self.closed or self.writer.is_closing():
            return
        if self.writer.transport.get_write_buffer_size() > self.hub.limits.write_buffer_max:
            self.hub.log.event("drop", why="slow", tag=self.tag)
            self.closed = True
            self.writer.transport.abort()                # (cut at once: there is no grace to wait for)
            return
        self.writer.write(self._tag_ping_frame(frame))

    def _tag_ping_frame(self, frame):
        """Attach a 4-byte sequence token to outgoing server RFC 6455 PING frames so matching PONG replies measure true network RTT unaffected by client background throttling."""
        if frame != _EMPTY_PING_FRAME:
            return frame
        self.ping_seq = (self.ping_seq + 1) & 0xFFFFFFFF
        token = self.ping_seq.to_bytes(4, "big")
        if len(self.ping_pending) >= 4:
            self.ping_pending.pop(next(iter(self.ping_pending)))
        self.ping_pending[token] = self.hub.clock()
        return ws.encode_frame(ws.PING, token)

    def _on_pong(self, payload, now):
        sent = self.ping_pending.pop(payload, None)
        if sent is None:
            return
        rtt = int(round((now - sent) * 1000))
        if rtt < 0:
            rtt = 0
        elif rtt > 9999:
            rtt = 9999
        self.server_rtt_ms = rtt

    def close(self, code, reason=""):
        """Send a close frame and let the socket go (what is already written is still sent)."""
        if self.closed:
            return
        self.closed = True
        self.closed_at = self.hub.clock()
        self.hub.log.event("close", code=code, tag=self.tag)
        self.writer.write(ws.encode_close(code, reason))
        self.writer.close()

    async def run(self, reader):
        while not self.closed:
            data = await reader.read(4096)
            if not data:
                return
            now = self.hub.clock()
            self.last_rx = now
            for opcode, payload in self.parser.feed(data):
                if self.closed:
                    break
                if not self.frames.take(now):
                    self.strike()
                elif opcode == ws.TEXT:
                    if self.hub.db_adapter is not None:
                        await self.hub.chat.on_text_async(self, payload, self.hub.run_db)
                    else:
                        self.hub.chat.on_text(self, payload)
                    # Probe once on first presence, before the normal keepalive is due.
                    # Native and minimized clients may have no application-level RTT.
                    if not self.ping_seq and self in self.hub.chat.presence.where:
                        self.last_ping = self.hub.clock()
                        self.write(_EMPTY_PING_FRAME)
                elif opcode == ws.PING:
                    self.write(ws.encode_frame(ws.PONG, payload))
                elif opcode == ws.PONG:
                    self._on_pong(payload, now)
                elif opcode == ws.CLOSE:
                    self.close(payload[0])
                    self.hub.chat.presence.transport_lost(self)
            if self.parser.error and not self.closed:
                self.hub.log.event("protocol", code=self.parser.error.code, tag=self.tag)
                self.close(self.parser.error.code, self.parser.error.reason)


class _LockedCollector:
    """Serializes blocking Collector methods under an RLock while keeping admit/refuse off the DB lock."""

    def __init__(self, collector, lock):
        object.__setattr__(self, "_collector", collector)
        object.__setattr__(self, "_lock", lock)
        object.__setattr__(self, "_fast_lock", threading.Lock())
        object.__setattr__(self, "_refused_pending", 0)

    def admit(self):
        collector = object.__getattribute__(self, "_collector")
        with object.__getattribute__(self, "_fast_lock"):
            return collector.bucket.take(collector.clock())

    def refuse(self):
        with object.__getattribute__(self, "_fast_lock"):
            n = object.__getattribute__(self, "_refused_pending")
            object.__setattr__(self, "_refused_pending", n + 1)

    def _drain_refused(self):
        with object.__getattribute__(self, "_fast_lock"):
            n = object.__getattribute__(self, "_refused_pending")
            if n:
                object.__setattr__(self, "_refused_pending", 0)
        if n:
            object.__getattribute__(self, "_collector").pending["refused"] += n

    def __getattr__(self, name):
        collector = object.__getattribute__(self, "_collector")
        lock = object.__getattribute__(self, "_lock")
        attr = getattr(collector, name)
        if not callable(attr):
            return attr

        @functools.wraps(attr)
        def synced(*args, **kwargs):
            with lock:
                self._drain_refused()
                return attr(*args, **kwargs)

        return synced

    def __setattr__(self, name, value):
        setattr(object.__getattribute__(self, "_collector"), name, value)


class _AsyncAnalyticsDoor:
    """Wraps analyticsdoor.Door so MariaDB analytics writes never block the asyncio loop."""

    def __init__(self, door, run_analytics):
        self._door = door
        self._run_analytics = run_analytics

    @property
    def collector(self):
        return self._door.collector

    def forget_idle(self, now):
        self._door.forget_idle(now)

    async def serve(self, request, reader, address, ip, client_header=analyticsdoor._RAW_HEADER):
        door = self._door
        try:
            if request.split()[0] != analyticsdoor.PATH or "?" in request.path:
                return door.fail(404, "not_found")
            if request.method != "POST":
                return door.fail(405, "method", {"Allow": "POST"})
            header_addr = request.headers.get("x-client-address") if client_header is analyticsdoor._RAW_HEADER else client_header
            if limitmod.address_key(header_addr, "") == "unknown":
                door.address_missing()
                return door.fail(400, "address")
            if not door.rate.take(address, door.hub.clock()) or not door.collector.admit():
                return door.fail(429, "rate", {"Retry-After": "5"})
            h = request.headers
            if h.get("origin") != door.hub.cfg.origin or not door.hub.cfg.origin or h.get("sec-fetch-site") != "same-origin":
                return door.refused(403, "origin")
            if h.get("content-type", "").split(";")[0].strip().lower() not in analyticsdoor.TYPES:
                return door.refused(415, "type")
            length = h.get("content-length", "")
            if "transfer-encoding" in h or not analyticsdoor.DIGITS.match(length) or int(length) < 1:
                return door.refused(400, "body")
            if int(length) > analyticsdoor.MAX_BODY:
                return door.refused(413, "body")
            body = await asyncio.wait_for(reader.readexactly(int(length)), door.hub.limits.handshake_seconds)
            try:
                data = json.loads(body.decode("utf-8"), parse_constant=analyticsdoor.refuse_constant, object_pairs_hook=analyticsdoor.no_duplicates)
            except (ValueError, UnicodeDecodeError, RecursionError):
                return door.refused(400, "body")
            answer = await self._run_analytics(door.collector.accept, ip, h.get("user-agent", ""), door.untracked(h), data)
            if answer == "shape":
                return door.fail(400, "shape")
            if answer == "busy":
                return door.fail(503, "busy")
            return http.response(204)
        except (asyncio.IncompleteReadError, asyncio.TimeoutError):
            return door.refused(400, "body")
        except Exception as e:
            door.hub.log.event("error", kind=type(e).__name__, where="analytics")
            return door.fail(500, "error")


class Hub:
    def __init__(self, cfg, store, sessions, log, limits=None, clock=time.monotonic, roles=None):
        self.cfg = cfg
        self.store = store
        self.sessions = sessions
        self.log = log
        self.limits = limits or limitmod.Limits()
        self.clock = clock
        self.admission = turnstile.Admission(clock, cfg, self.limits)
        self.started_at = clock()
        self.chat = chatmod.Chat(store, roles or rolesmod.Roles(cfg, self.limits, clock, log), self.limits, clock, sessions.login)
        grace_s = max(0, int(getattr(cfg, "join_leave_grace_seconds", configmod.DEFAULT_JOIN_LEAVE_GRACE_SECONDS)))
        self.chat.presence.startup_grace_until = (self.started_at + grace_s) if grace_s > 0 else None
        self.chat.on_store_error = self.store_trouble
        if cfg.admin_gate_on:
            self.chat.nicknames.pass_maker = namepass.Maker(cfg.admin_gate_secret)      # (the game server takes a name only with the pass that the key it shares with the hub signs: hub/namepass.py)
        self.chat.on_command_error = self.command_trouble
        self.chat.end_ai = lambda account: self.ai.relay.end(account=account)         # (a kick and a ban disarm the person's Map Maker tab: hub/airelay.py)
        self.chat.end_logins = self.end_logins            # (a switch of the shown name closes the account's sockets with the call that a logout uses)
        self.next_trouble_log = float("-inf")
        self.next_presence_log = float("-inf")
        self.next_roles_log = float("-inf")
        self.next_command_log = float("-inf")
        self.next_pictures_log = float("-inf")
        self.per_address = limitmod.PerAddress(self.limits.sockets_per_address)
        self.pending = 0
        self.pending_health = 0
        self.pending_per_peer = limitmod.PerAddress(self.limits.pending_per_address)
        self.pending_per_client = limitmod.PerAddress(self.limits.pending_per_address)
        self.server = None
        self.ticker = None
        self.port = None
        self.online_shown = 0
        self.online_at = float("-inf")
        self.next_deletions = self.next_forget = self.next_purge = self.next_checkpoint = self.next_crowded = self.next_room = float("-inf")
        self.pruning = False                        # True while the oldest lines are being deleted to make room (from prune_from_percent of the limit down to prune_to_percent)
        self.routes = getattr(sessions, "routes", None) or {}
        if isinstance(store, storemod.MariaDbStore):
            pool_size = cfg.mariadb_hub.pool_size if cfg.mariadb_hub is not None else getattr(getattr(store, "config", None), "pool_size", 8)
            self.db_adapter = storemod.AsyncStoreAdapter(store, max_workers=max(1, min(int(pool_size), MAX_ASYNC_DB_WORKERS)))
            self.chat.run_db = self.run_db
            self.chat.presence.sync_restricted = False
        else:
            self.db_adapter = None
        self._analytics_lock = threading.RLock()
        self._analytics_executor = None
        self.analytics = self._make_analytics()        # (the counter of the site's visits and its door, /hub/a: hub/analyticsdoor.py, docs/ANALYTICS.md; Off when it is switched off)
        self.admin = admindoor.Door(self)                # (the admin page's door: hub/admindoor.py)
        self.settings_door = settingsdoor.Door(self)     # (authenticated cloud-synced user preferences: hub/settingsdoor.py)
        self.likes = likedoor.Door(self)                 # (the likes' gate, and Forget me's call to the counts door: hub/likedoor.py)
        self.ai = aidoor.Door(self)                      # (the doors of the AI keys, and the relay to the armed tab: hub/aidoor.py, hub/airelay.py, docs/MAP_AI.md)
        self.discord_bridge = discorddoor.Door(self)     # (Owner-only Discord MCP + REST bridge: hub/discorddoor.py, docs/DISCORD_BRIDGE.md)
        self.active_match = activematchmod.Door(self)    # (account-tied active match rejoin sync: hub/activematch.py, Issue #90)
        self.channels = channelsmod.DiscordChannels(cfg, store, self.limits, clock, log)
        self.channels.on_change = lambda payload: self.chat.broadcast(dict({"t": "channels"}, **payload))
        self.chat.channels = self.channels
        shard_dir = shardsmod.ShardDirectory(cfg.server_shards, limits=self.limits, clock=clock, poll_seconds=cfg.server_shards_poll_seconds, log=log) if cfg.shards_configured else None
        self.shards = shardsmod.ShardDoor(self, shard_dir)       # (multi-shard aggregator & drain-aware placement door: hub/shards.py, docs/LOAD_BALANCING.md)
        self.chat.commands.is_owner = self.admin.is_owner
        self.converter = imgdoor.Converter(cfg.image_converter_url, self.limits)       # (the images: hub/images.py says who may post and keeps the files, hub/imgdoor.py is the upload and the call to the converter)
        self.images = imagesmod.Images(cfg, self.limits, store, self.chat.roles, clock, store.clock, log, self.chat.ref, self.admin.is_owner, self.chat.key_of)
        self.chat.images = self.images
        self.chat.roles.watch_images = self.images.on             # (a person's pages are told when their images' state changes: a first answer of Discord, a role that ran out)
        self.image_door = imgdoor.Door(self)
        self.next_images_log = float("-inf")
        self.chat.commands.door = gamedoor.GameDoor(cfg.game_admin_url, cfg.admin_gate_secret if cfg.admin_gate_on else "", self.limits, clock, store.clock, self.chat.ref, self.admin.is_owner)       # (`/bots`: hub/gamedoor.py)
        if hasattr(sessions, "attach"):
            sessions.attach(self)
        if self.db_adapter is not None and getattr(sessions, "pictures", None) is not None and hasattr(sessions.pictures, "run_db"):
            sessions.pictures.run_db = self.run_db

    def _make_analytics(self):
        cfg = self.cfg
        if cfg.mariadb_analytics is None:
            return analyticsdoor.make(self)
        if not cfg.analytics:
            return analyticsdoor.Off()
        astore = None
        try:
            astore = analytics_store.open_store(cfg.mariadb_analytics, self.store.clock)
            collector = _LockedCollector(
                analyticsmod.Collector(astore, geodata.Geo.open(cfg.geo_file), cfg.origin, self.store.clock, self.log),
                self._analytics_lock,
            )
        except Exception as e:
            if astore is not None:
                astore.close()
            self.log.event("warning", what="analytics_off_its_file_cannot_be_opened", kind=type(e).__name__)
            return analyticsdoor.Off()
        self._analytics_executor = ThreadPoolExecutor(max_workers=1, thread_name_prefix="ants-analytics")
        return _AsyncAnalyticsDoor(analyticsdoor.Door(self, collector), self.run_analytics)

    async def run_db(self, fn, *args, **kwargs):
        """Run a blocking store call off the asyncio loop when MariaDB is active."""
        if self.db_adapter is not None:
            return await self.db_adapter.run(fn, *args, **kwargs)
        return fn(*args, **kwargs)

    async def run_analytics(self, fn, *args, **kwargs):
        """Run a blocking analytics call off the asyncio loop (serialized) when MariaDB is active."""
        if self._analytics_executor is None:
            return fn(*args, **kwargs)

        def locked():
            with self._analytics_lock:
                return fn(*args, **kwargs)

        return await asyncio.get_running_loop().run_in_executor(self._analytics_executor, locked)

    async def ensure_secret_async(self):
        if self.db_adapter is not None and self.chat.secret is None:
            self.chat.secret = await self.run_db(self.store.secret)

    async def you_of_async(self, who):
        await self.ensure_secret_async()
        nick_row = await self.run_db(self.chat.nicknames.row, who.account_id) if who.nick else None
        return self.chat.you_of(who, nick_row=nick_row)

    async def sync_pictures_async(self):
        pictures = getattr(self.sessions, "pictures", None)
        if pictures is not None:
            try:
                await pictures.sync_async(self.run_db)
            except storemod.StoreError as e:
                self.store_trouble(e)

    async def sync_images_async(self):
        if self.images.on:
            try:
                changed = await self.images.sync_async(self.run_db)
                self.chat.images_changed(changed)
            except storemod.StoreError as e:
                self.store_trouble(e)

    async def sync_deletions_async(self):
        await self.chat.sync_deletions_async(self.run_db)

    async def start(self, host, port):
        self.chat.ip_bans = dict(await self.run_db(self.store.ip_bans))
        self.chat.restore_guest_bans(await self.run_db(self.store.guest_bans))
        self.server = await asyncio.start_server(self.handle, host, port, limit=8192, backlog=128)
        self.port = self.server.sockets[0].getsockname()[1]
        await self.converter.resolve_peers()
        if self.db_adapter is not None:
            try:
                await self.ensure_secret_async()
            except Exception as e:
                self.store_trouble(e)
            try:
                await self.chat.presence.refresh_restricted_async(self.run_db)
            except Exception as e:
                self.presence_trouble(self.clock(), e)
        self.ticker = asyncio.ensure_future(self.tick())
        self.chat.roles.start()
        self.shards.start()
        self.challenge_task = asyncio.create_task(bot_challenge.poll(self))
        self.channels.maybe_refresh(self.clock(), self.run_db if self.db_adapter is not None else None)
        if self.images.files:
            try:
                if self.images.on:
                    await self.images.sync_async(self.run_db)                               # (the flags are read before the first socket: until they are, nobody but the operator's account may post)
                await self.run_db(self.images.sweep)                                        # (what a crash left: the files of the images whose lines are gone)
            except Exception as e:
                self.images_trouble(self.clock(), e)
        return self.port

    async def stop(self):
        if self.server:
            self.server.close()
        if self.ticker:
            self.ticker.cancel()
        self.chat.roles.stop()
        accounts = getattr(self.sessions, "accounts", None)
        if accounts and accounts.pending:
            await asyncio.gather(*accounts.pending, return_exceptions=True)
        if getattr(self.sessions, "pictures", None) is not None:
            self.sessions.pictures.stop()
        for task in list(self.chat.busy.values()):
            task.cancel()
        for task in list(self.chat.bg_tasks):
            task.cancel()
        self.chat.commands.stop()
        self.likes.stop()
        self.ai.relay.stop()
        self.shards.stop()
        if getattr(self, "challenge_task", None):
            self.challenge_task.cancel()
            await asyncio.gather(self.challenge_task, return_exceptions=True)
        self.channels.stop()
        for peer in list(self.chat.peers):
            peer.close(1001, "the hub restarts")
        await asyncio.sleep(0.05)
        if self.analytics.collector is not None:
            await self.run_analytics(self.analytics.collector.stop)
        if self._analytics_executor is not None:
            self._analytics_executor.shutdown(wait=True)
        if self.db_adapter is not None:
            self.db_adapter.close(close_store=False)

    # ---- one connection -------------------------------------------------------------------------------------------------------------------

    async def handle(self, reader, writer):
        peername = writer.get_extra_info("peername")
        peer_addr = peername[0] if peername else ""
        if self.pending >= self.limits.pending_total:
            if self.can_use_health_reserve(peer_addr) and self.pending_health < self.limits.pending_health_reserve:
                self.pending_health += 1
                try:
                    head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), min(0.25, self.limits.handshake_seconds))
                    request = http.parse_head(head)
                    if request.path == HEALTH_PATH and request.method == "GET":
                        writer.write(http.response(200, {"ok": True}))
                    elif request.path == HEALTH_DEEP_PATH and request.method == "GET":
                        writer.write(await self.health_deep_response())
                except Exception:
                    pass
                finally:
                    self.pending_health -= 1
                    writer.close()
                return
            return writer.close()
        direct_peer_key = None
        if not limitmod.is_trusted_proxy(peer_addr, self.cfg.trusted_proxies) or self.converter.speaks_for_nobody(peer_addr):
            direct_peer_key = limitmod.address_key(None, peer_addr)
            if not self.pending_per_peer.try_add(direct_peer_key):
                return writer.close()
        self.pending += 1
        pending = True
        client_pending_key = None
        peer = None

        def release():
            nonlocal pending, direct_peer_key, client_pending_key
            if pending:
                self.pending -= 1
                pending = False
            if direct_peer_key is not None:
                self.pending_per_peer.remove(direct_peer_key)
                direct_peer_key = None
            if client_pending_key is not None:
                self.pending_per_client.remove(client_pending_key)
                client_pending_key = None

        try:
            try:
                head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), self.limits.handshake_seconds)
            except asyncio.TimeoutError:
                raise http.HttpError(408, "timeout")
            except asyncio.LimitOverrunError:
                raise http.HttpError(431, "head")
            request = http.parse_head(head)
            if request.path == HEALTH_PATH and request.method == "GET":
                return writer.write(http.response(200, {"ok": True}))
            if request.path == HEALTH_DEEP_PATH and request.method == "GET":
                return writer.write(await self.health_deep_response())
            address = self.address_of(request.headers, writer)
            if not self.pending_per_client.try_add(address):
                raise http.HttpError(429, "rate", {"Retry-After": "5"})
            client_pending_key = address
            path = request.split()[0]
            if path.startswith("/hub/auth/") and hasattr(self.sessions, "accounts"):
                return writer.write(await self.sessions.accounts.serve(request, reader, address))
            if path == bot_challenge.PATH:
                return writer.write(await bot_challenge.serve(self, request))
            if path == "/hub/config":
                headers = request.headers
                if request.method == "POST":
                    if not self.cfg.origin or headers.get("origin") != self.cfg.origin:
                        raise http.HttpError(403, "origin")
                    return writer.write(await self.admission.verify(
                        headers, address, self.moderation_address(headers, writer)))
                if request.method != "GET":
                    raise http.HttpError(405, "method")
                site = self.admission.site
                if site and request.path == "/hub/config?widget":
                    return writer.write(self.admission.widget("guest"))
                if site and (self.admission.trusted(headers, address) or await self.identify(headers)):
                    site = ""
                return writer.write(http.response(200, {"turnstileSiteKey": site}))
            if path == "/hub/game/gate":
                if request.method != "GET":
                    raise http.HttpError(405, "method")
                who = await asyncio.wait_for(self.sessions.identify(request.headers), self.limits.identify_seconds)
                self.admission.join(request.headers, address, who)
                if await self.entry_restriction(who, address, self.moderation_address(request.headers, writer)):
                    raise http.HttpError(403, "restricted")
                return writer.write(http.response(204))
            if path == aidoor.WS_PATH:
                tab = await self.ai.relay.upgrade(request, writer, address)            # (the socket of an armed Map Maker tab: its own limits and frames, docs/MAP_AI.md)
                release()
                return await tab.run(reader)
            if path.startswith(aidoor.PREFIX):
                return await self.ai_page(request, reader, writer, release)
            if path.startswith(discorddoor.PREFIX):
                return await self.discord_bridge_page(request, reader, writer, release)
            if path == analyticsdoor.PATH:                                           # (the counter's door: the place of the connection is kept until it is answered)
                return await self.analytics_page(request, reader, writer)
            if path.startswith(admindoor.ROUTE_PREFIX):                              # (the place of the connection is kept until it is answered: a body that is promised and not sent holds a place, not a free one)
                return await self.admin_page(request, reader, writer)
            if path.startswith(likedoor.ROUTE_PREFIX):                               # (the same: the place of the connection is kept until it is answered)
                return await self.likes_page(request, writer)
            if path == imgdoor.UP_PATH:
                return await self.image_page(request, reader, writer)
            if path == settingsdoor.PATH:
                return await self.settings_page(request, reader, writer)
            if path == CONFIRM_PATH:
                return await self.confirm_page(request, reader, writer)
            if path in (activematchmod.WEB_PATH, activematchmod.DESKTOP_PATH):
                return await self.active_match_page(request, reader, writer)
            if path.startswith(DESKTOP_PREFIX):
                return await self.desktop_page(request, reader, writer)
            if path == shardsmod.ROUTE_PREFIX or path.startswith(shardsmod.ROUTE_PREFIX + "/"):
                return await self.shards_page(request, writer)
            route = self.routes.get(path)
            if route is None and path.startswith(PICTURE_PREFIX):
                route = getattr(self.sessions, "picture_route", None)
            if route is not None:
                if path == "/hub/callback":
                    release()                                                        # (/hub/callback is bounded by login_inflight and may wait for Discord)
                return await self.page(route, request, writer)
            if request.path != WS_PATH:
                raise http.HttpError(404, "not_found")
            peer = await self.upgrade(request, reader, writer)
            release()
            await peer.run(reader)
        except http.HttpError as e:
            self.log.event("refuse", status=e.status, why=e.code)
            writer.write(http.response(e.status, {"error": e.code}, e.headers))
        except (asyncio.IncompleteReadError, ConnectionError, asyncio.CancelledError):
            pass
        except Exception as e:                                       # (a bug costs one socket and never the process; the class of the error is all that is logged)
            self.log.event("error", kind=type(e).__name__)
            if peer is not None:
                peer.close(1011, "internal error")
        finally:
            release()
            if peer is not None:
                transport_lost = not peer.closed  # EOF/reset, as opposed to a server-initiated close
                peer.closed = True
                if transport_lost:
                    self.chat.presence.transport_lost(peer)
                self.chat.peers.discard(peer)
                self.chat.on_close(peer)
                self.per_address.remove(peer.key)
                self.log.event("gone", tag=peer.tag, sockets=len(self.chat.peers))
            writer.close()

    def can_use_health_reserve(self, peer_addr):
        """Whether TCP peer `peer_addr` may use the reserved saturation health slots: loopback, or a configured trusted proxy (never the image converter)."""
        if configmod.is_loopback(peer_addr):
            return True
        return limitmod.is_trusted_proxy(peer_addr, self.cfg.trusted_proxies) and not self.converter.speaks_for_nobody(peer_addr)

    async def health_deep_response(self):
        """Bounded database liveness check for GET /hub/healthz?deep=1; never exposes error details, hostnames, or credentials."""
        try:
            await asyncio.wait_for(self.run_db(self.store.last_deletion), self.limits.health_deep_seconds)
            return http.response(200, {"ok": True, "db": True})
        except Exception as e:
            self.store_trouble(e)
            return http.response(503, {"ok": False, "db": False})

    def trusted_client_address(self, headers, writer):
        """The X-Client-Address header when the TCP peer belongs to `trusted_proxies` and is not the image converter, else None."""
        peername = writer.get_extra_info("peername")
        peer = peername[0] if peername else ""
        if not limitmod.is_trusted_proxy(peer, self.cfg.trusted_proxies) or self.converter.speaks_for_nobody(peer):
            return None
        return headers.get("x-client-address")

    def moderation_address(self, headers, writer):
        # Rate limits group IPv6 clients by prefix. An explicit IP ban must match only one host.
        peer = writer.get_extra_info("peername")
        return limitmod.raw_address(self.trusted_client_address(headers, writer), peer[0] if peer else "")

    def address_of(self, headers, writer):
        """The key that counts the visitor of a request: the X-Client-Address set by a trusted reverse proxy, else the peer's own address. A request from an untrusted peer or the image converter is counted under its TCP peer address whatever the header says."""
        peername = writer.get_extra_info("peername")
        peer = peername[0] if peername else ""
        return limitmod.address_key(self.trusted_client_address(headers, writer), peer)

    async def page(self, route, request, writer):
        """One of the login's pages: no body is read (one that is sent is refused), and the answer ends the connection."""
        h = request.headers
        if h.get("content-length", "0") != "0" or "transfer-encoding" in h:
            raise http.HttpError(400, "body")
        writer.write(await route(request, self.address_of(h, writer)))

    async def admin_page(self, request, reader, writer):
        """One request of the admin page's door: the gate, or the page's API (its POST has a body, which hub/admindoor.py reads); the answer ends the connection."""
        h = request.headers
        writer.write(await self.admin.serve(request, reader, self.address_of(h, writer), client_header=self.trusted_client_address(h, writer)))

    async def analytics_page(self, request, reader, writer):
        """One event for the counter (hub/analyticsdoor.py): its body is read there; the address for the country is the visitor's whole address, which the door forgets when it has answered."""
        h = request.headers
        peername = writer.get_extra_info("peername")
        peer = peername[0] if peername else ""
        client_header = self.trusted_client_address(h, writer)
        ip = limitmod.raw_address(client_header, peer)
        writer.write(await self.analytics.serve(request, reader, limitmod.address_key(client_header, peer), ip, client_header=client_header))

    async def likes_page(self, request, writer):
        """One request of the likes' gate (hub/likedoor.py): it takes no body (one that is sent is refused there), and the answer ends the connection."""
        h = request.headers
        writer.write(await self.likes.serve(request, self.address_of(h, writer), client_header=self.trusted_client_address(h, writer)))

    async def ai_page(self, request, reader, writer, release):
        """One request of the AI keys' doors (hub/aidoor.py): the key pages of the Map Maker and the doors that an AI uses with a key; the body of a POST is read there, the answer ends the connection."""
        writer.write(await self.ai.serve(request, reader, self.address_of(request.headers, writer), release))

    async def discord_bridge_page(self, request, reader, writer, release):
        """One request of the Owner-only Discord MCP/REST bridge (hub/discorddoor.py)."""
        writer.write(await self.discord_bridge.serve(request, reader, self.address_of(request.headers, writer), release))

    async def image_page(self, request, reader, writer):
        """The upload of an image (hub/imgdoor.py): the body is read there, after the cheap checks; the answer ends the connection, and the place of the connection is kept until it is answered."""
        writer.write(await self.image_door.serve(request, reader, self.address_of(request.headers, writer)))

    async def settings_page(self, request, reader, writer):
        """Cloud-synced user preferences (`GET`/`PUT /hub/settings`, hub/settingsdoor.py)."""
        writer.write(await self.settings_door.serve(request, reader, self.address_of(request.headers, writer)))

    async def confirm_page(self, request, reader, writer):
        """POST /hub/login/confirm: explicit user confirmation for desktop login handoff (hub/login.py); 404 when Discord login is not on."""
        serve = getattr(self.sessions, "confirm_serve", None)
        if serve is None:
            raise http.HttpError(404, "not_found")
        writer.write(await serve(request, reader, self.address_of(request.headers, writer)))

    async def desktop_page(self, request, reader, writer):
        """The native desktop login handoff and Bearer session routes (hub/login.py): body (if any) is read there after cheap checks; 404 when Discord login is not on."""
        serve = getattr(self.sessions, "desktop_serve", None)
        if serve is None:
            raise http.HttpError(404, "not_found")
        writer.write(await serve(request, reader, self.address_of(request.headers, writer)))

    async def active_match_page(self, request, reader, writer):
        """Account-tied active match rejoin routes (/hub/active-match and /hub/desktop/active-match, hub/activematch.py)."""
        writer.write(await self.active_match.serve(request, reader, self.address_of(request.headers, writer)))

    async def shards_page(self, request, writer):
        """Shard directory, merged lobbies/live/busy views, and drain-aware placement (`/hub/shards*`, hub/shards.py)."""
        writer.write(await self.shards.serve(request, self.address_of(request.headers, writer)))

    async def entry_restriction(self, identity, address, ip):
        banned = identity is not None and await self.run_db(self.store.is_banned, identity.account_id)
        return self.chat.restriction(identity, address, banned or ip in self.chat.ip_bans)

    async def upgrade(self, request, reader, writer):
        """Check the handshake and take the socket in: an HttpError says no; otherwise the 101 and the welcome are written and the Peer is returned."""
        h = request.headers
        if request.method != "GET":
            raise http.HttpError(405, "method", {"Allow": "GET"})
        if not self.cfg.origin:
            raise http.HttpError(403, "origin")
        if "origin" in h:
            if h.get("origin") != self.cfg.origin:
                raise http.HttpError(403, "origin")
            if h.get("sec-fetch-site", "same-origin") != "same-origin":      # (a browser that says that the page is of another site: its Origin was the site's, but this is not the site's page)
                raise http.HttpError(403, "fetch_site")
        else:
            # Native desktop handshake: browsers always send Origin on WebSocket upgrades.
            # Require no Cookie and no Sec-Fetch-Site so browser credentials can never be sent without Origin.
            if "cookie" in h or "sec-fetch-site" in h:
                raise http.HttpError(403, "origin")
        if h.get("content-length", "0") != "0" or "transfer-encoding" in h:
            raise http.HttpError(400, "body")
        if h.get("upgrade", "").lower() != "websocket" or not request.has_token("connection", "upgrade"):
            raise http.HttpError(426, "upgrade", {"Upgrade": "websocket"})
        if h.get("sec-websocket-version") != "13":
            raise http.HttpError(426, "version", {"Sec-WebSocket-Version": "13"})
        key = h.get("sec-websocket-key", "")
        if not ws.valid_key(key):
            raise http.HttpError(400, "key")
        if len(self.chat.peers) >= self.limits.sockets_total:
            raise http.HttpError(503, "full", {"Retry-After": "30"})
        address = self.address_of(h, writer)
        if not self.per_address.try_add(address):
            raise http.HttpError(429, "address", {"Retry-After": "10"})
        peer = None
        try:                                                         # (the place of the address is given back whatever goes wrong from here)
            identity = await self.identify(h)
            self.admission.join(h, address, identity)
            if len(self.chat.peers) >= self.limits.sockets_total:      # (others were let in while the login layer was asked)
                raise http.HttpError(503, "full", {"Retry-After": "30"})
            if self.db_adapter is not None:
                await self.ensure_secret_async()
                pictures = getattr(self.sessions, "pictures", None)
                if pictures is not None and pictures.seen is None:
                    await pictures.first_look_async(self.run_db)
                if self.chat.presence.limited_seq is None:
                    await self.chat.presence.refresh_restricted_async(self.run_db)
                nick_row = None
                names = None
                if identity is not None:
                    if identity.nick:
                        nick_row = await self.run_db(self.chat.nicknames.row, identity.account_id)
                    if self.chat.is_mod(identity.account_id):
                        lines = [l for l in self.chat.recent() if not self.chat.commands.hides(l, identity)]
                        names = await self.chat.usernames_async([l.account for l in lines], self.run_db)
                if len(self.chat.peers) >= self.limits.sockets_total:
                    raise http.HttpError(503, "full", {"Retry-After": "30"})
            ip = self.moderation_address(h, writer)
            refusal = await self.entry_restriction(identity, address, ip)
            if len(self.chat.peers) >= self.limits.sockets_total:
                raise http.HttpError(503, "full", {"Retry-After": "30"})
            peer = Peer(self, writer, address, self.log.tag(address), identity, self.clock())
            peer.moderation_ip = ip
            writer.write(http.response(101, headers={"Upgrade": "websocket", "Connection": "Upgrade", "Sec-WebSocket-Accept": ws.accept_key(key)}))
            if refusal:
                # Browsers hide failed upgrade bodies. Send only the notice, never a welcome or presence.
                peer.send_text(chatmod.dumps(refusal))
                peer.close(1000, refusal["why"])
                return peer
            self.chat.peers.add(peer)
            if identity is not None:
                self.chat.presence.reconnecting.pop(identity.account_id, None)
            if self.db_adapter is not None:
                peer.send_text(chatmod.dumps(self._welcome_payload(peer, names=names, nick_row=nick_row, want_picture=False)))
                self.chat.commands.send_list(peer)
                await self.chat.people.send_list_async(peer, self.run_db, force=False)
                await self.chat.follows.send_list_async(peer, self.run_db)
                await self.chat.messages.send_list_async(peer, self.run_db)
                if identity is not None and pictures is not None:
                    await pictures.want_async(identity.account_id)
            else:
                peer.send_text(chatmod.dumps(self._welcome_payload(peer)))
                self.chat.commands.send_list(peer)                       # (the commands that the account has: none for a reader)
                self.chat.people.send_list(peer, force=False)            # (the account's alerts, for the bell: none for a reader, and nothing when the list is empty)
                self.chat.follows.send_list(peer)                        # (the people that the account follows, to its own sockets: nothing for a reader, and nothing when the list is empty)
                self.chat.messages.send_list(peer)                       # (its private conversations: the same)
        except BaseException:
            self.per_address.remove(address)
            if peer is not None:
                peer.closed = True
                self.chat.peers.discard(peer)
                self.chat.on_close(peer)
            raise
        self.log.event("open", tag=peer.tag, sockets=len(self.chat.peers), account="yes" if peer.identity else "no")
        return peer

    def join_leave_grace_seconds(self):
        return max(0, int(getattr(self.cfg, "join_leave_grace_seconds", configmod.DEFAULT_JOIN_LEAVE_GRACE_SECONDS)))

    def join_leave_grace_active(self, now=None):
        """True while the Hub is within its post-startup grace window suppressing main-lobby join/leave chat notices."""
        grace_s = self.join_leave_grace_seconds()
        if grace_s <= 0:
            return False
        t = self.clock() if now is None else now
        return (t - self.started_at) < grace_s

    def _welcome_payload(self, peer, **kwargs):
        frame = self.chat.welcome(peer, **kwargs)
        frame["uptime"] = max(0, int(self.clock() - self.started_at))
        frame["join_leave_grace"] = self.join_leave_grace_seconds()
        frame["client_proto"] = True
        game_proto = self.shards.live_protocol() if getattr(self, "shards", None) is not None else None
        if game_proto is not None:
            frame["game_protocol"] = game_proto
        game_ver = self.shards.live_version() if getattr(self, "shards", None) is not None else None
        if game_ver is not None:
            frame["game_version"] = game_ver
        return frame

    def store_trouble(self, error):
        """The database could not be used for a message: one line in the log every ten seconds at the most (the class of the error, which says locked or full or refused)."""
        now = self.clock()
        if now >= self.next_trouble_log:
            self.next_trouble_log = now + 10.0
            self.log.event("error", kind=type(error).__name__, where="store")

    def presence_trouble(self, now, error):
        """The list of the front page failed in the clock's work: one line in the log every ten seconds at the most, however long it goes on (the class of the error, never its text)."""
        if now >= self.next_presence_log:
            self.next_presence_log = now + 10.0
            self.log.event("error", kind=type(error).__name__, where="presence")

    def command_trouble(self, error):
        """A moderator's command that waited for a lookup failed for a bug: one line in the log every ten seconds at the most (the class of the error, never its text)."""
        now = self.clock()
        if now >= self.next_command_log:
            self.next_command_log = now + 10.0
            self.log.event("error", kind=type(error).__name__, where="command")

    def images_trouble(self, now, error):
        """The images' work in the clock failed: one line in the log every ten seconds at the most (the class of the error, never its text)."""
        if now >= self.next_images_log:
            self.next_images_log = now + 10.0
            self.log.event("error", kind=type(error).__name__, where="images")

    def pictures_trouble(self, now, error):
        """The pictures' look in the clock failed (the database refused): one line in the log every ten seconds at the most (the class of the error, never its text)."""
        if now >= self.next_pictures_log:
            self.next_pictures_log = now + 10.0
            self.log.event("error", kind=type(error).__name__, where="pictures")

    def roles_trouble(self, now, error):
        """The roles' work in the clock failed: one line in the log every ten seconds at the most (the class of the error, never its text)."""
        if now >= self.next_roles_log:
            self.next_roles_log = now + 10.0
            self.log.event("error", kind=type(error).__name__, where="roles")

    def end_logins(self, session=None, account=None):
        """The sockets of a login that was ended (its session key), or of every login of an account, are closed: a socket never outlives the login that it was let in with. The page
        connects again, as a reader."""
        for peer in list(self.chat.peers):
            who = peer.identity
            if who is not None and not peer.closed and ((session is not None and who.session == session) or (account is not None and who.account_id == account)):
                peer.close(1000, "logged out")
                self.chat.presence.forget(who.account_id)               # (a login that ended is not kept as Away)
        if session is not None:
            for pending, (_, who, _) in list(self.chat.presence.reconnecting.items()):
                if who.session == session:
                    self.chat.presence.forget(pending)
        self.ai.relay.end(session=session, account=account)             # (and its armed tabs: no AI keeps working in a tab of a login that ended)
        if account is not None:
            self.chat.presence.forget(account)                          # (an account that has no socket open, and is Away, is taken from the list too)

    @staticmethod
    def believable(who):
        """Whether what the login layer handed out is an identity: an account id; a username (`valid_name`), which is what a moderator addresses the account by; the name that is shown, which is
        that username or a display name that the text rules of a shown name leave as it is; and, for an account that has both, which one is shown and the other one."""
        if not (configmod.ACCOUNT_ID.match(who.account_id) and textrules.valid_name(who.username) and (who.name == who.username or textrules.valid_shown(who.name))):
            return False
        if who.pick == "" and who.other == "":
            return True
        return who.pick in ("display", "username") and (who.other == who.username or textrules.valid_shown(who.other)) and who.other != who.name

    async def identify(self, headers):
        try:
            who = await asyncio.wait_for(self.sessions.identify(headers), self.limits.identify_seconds)
            if who is not None and self.believable(who):
                return await self.run_db(self.chat.nicknames.dress, who)             # (a nickname and a tag, when the account has them: docs/HUB_NICKNAMES.md)
        except Exception as e:                                       # (a login that fails or is late, or hands out what is not an identity: the visitor reads, and cannot write)
            self.log.event("error", kind=type(e).__name__, where="session")
        return None

    # ---- the clock ------------------------------------------------------------------------------------------------------------------------

    async def tick(self):
        while True:
            await asyncio.sleep(self.limits.tick_seconds)
            try:
                await self.on_tick_async(self.clock())
            except Exception as e:
                self.log.event("error", kind=type(e).__name__, where="tick")

    async def on_tick_async(self, now):
        """Async clock step: uses sync on_tick for SQLite, or offloads MariaDB maintenance off the loop."""
        if self.db_adapter is None and self._analytics_executor is None:
            self.on_tick(now)
            return
        wall = self.store.clock()
        for peer in list(self.chat.peers):
            if peer.closed:
                if peer.closed_at is not None and now - peer.closed_at >= self.limits.close_grace_seconds:
                    peer.writer.transport.abort()
            elif peer.identity is not None and peer.identity.expires and wall >= peer.identity.expires:
                peer.close(1000, "the login ran out")
                self.chat.presence.forget(peer.identity.account_id)
            elif now - peer.last_rx >= self.limits.silence_seconds:
                peer.close(1001, "silent")
            elif now - peer.last_ping >= self.limits.ping_seconds:
                peer.last_ping = now
                peer.write(ws.encode_frame(ws.PING))
        try:
            self.chat.roles.on_tick(now)
        except Exception as e:
            self.roles_trouble(now, e)
        try:
            self.ai.relay.on_tick(now)
        except Exception as e:
            self.log.event("error", kind=type(e).__name__, where="ai")
        try:
            self.likes.on_tick(now)
        except Exception as e:
            self.log.event("error", kind=type(e).__name__, where="likes")
        pictures = getattr(self.sessions, "pictures", None)
        if pictures is not None:
            try:
                if hasattr(pictures, "sync_async"):
                    await pictures.sync_async(self.run_db)
                else:
                    pictures.sync()
            except Exception as e:
                self.pictures_trouble(now, e)
        if self.analytics.collector is not None:
            try:
                await self.run_analytics(self.analytics.collector.on_tick)
            except Exception as e:
                self.log.event("error", kind=type(e).__name__, where="analytics")
        try:
            if self.images.on:
                changed = await self.images.sync_async(self.run_db)
                self.chat.images_changed(changed)
            await self.run_db(self.images.on_tick, now)
        except Exception as e:
            self.images_trouble(now, e)
        try:
            await self.chat.presence.refresh_restricted_async(self.run_db)
            count = self.chat.presence.people()
            if count != self.online_shown and now - self.online_at >= self.limits.online_seconds:
                self.online_shown, self.online_at = count, now
                self.chat.online()
            await self.chat.presence.flush_async(now, self.run_db)
            await self.chat.people.sweep_async(now, self.run_db)
        except Exception as e:
            self.presence_trouble(now, e)
        if now >= self.next_deletions:
            self.next_deletions = now + self.limits.deletions_seconds
            await self.chat.sync_deletions_async(self.run_db)
        if now >= self.next_forget:
            self.next_forget = now + 60.0
            for lim in (
                self.chat.account_limits, self.chat.pick_limits, self.chat.pics_limits, self.chat.wait_limits,
                self.images.uploads, self.image_door, self.chat.delimg_limits, self.chat.named_limits,
                self.chat.commands, self.chat.people, self.chat.follows, self.chat.nicknames, self.chat.messages,
                self.chat.reactions, self.chat.whispers,
                self.admin, self.settings_door, self.likes, self.analytics, self.ai, self.discord_bridge, self.shards, self.active_match,
            ):
                lim.forget_idle(now)
            self.channels.maybe_refresh(now, self.run_db)
            if hasattr(self.sessions, "forget_idle_async"):
                await self.sessions.forget_idle_async(now, wall)
            elif hasattr(self.sessions, "forget_idle"):
                self.sessions.forget_idle(now, wall)
        if now >= self.next_purge:
            self.next_purge = now + self.limits.purge_failure_seconds
            gone = await self.run_db(self.store.purge, self.limits.purge_chunk)
            self.next_purge = now + (self.limits.tick_seconds if gone >= self.limits.purge_chunk else self.limits.purge_seconds)
            self.next_checkpoint = now + self.limits.checkpoint_retry_seconds
            if gone:
                self.log.event("purge", lines=gone)
            await self.chat.people.store_dropped_async(self.run_db)
            await self.chat.messages.after_purge_async(self.run_db)
        elif self.store.unsettled and now >= self.next_checkpoint:
            self.next_checkpoint = now + self.limits.checkpoint_retry_seconds
            await self.run_db(self.store.checkpoint)
        if now >= self.next_room:
            self.next_room = now + self.limits.tick_seconds
            used = await self.run_db(self.store.size)
            if self.pruning or used >= self.limits.prune_from_bytes:
                self.next_room = now + self.limits.purge_failure_seconds
                gone = await self.run_db(self.store.make_room, self.limits.prune_to_bytes, self.limits.purge_chunk, self.limits.keep_lines)
                self.pruning = gone > 0
                self.next_room = now + self.limits.tick_seconds
                if gone:
                    self.log.event("prune", lines=gone)
                    await self.chat.people.store_dropped_async(self.run_db)
                else:
                    after = await self.run_db(self.store.size)
                    if after >= self.limits.prune_from_bytes:
                        held = self.store.unsettled
                        self.next_room = now + (self.limits.checkpoint_retry_seconds if held else self.limits.purge_failure_seconds)
                        if after >= self.limits.db_max_bytes:
                            self.log.event("warning", what="database_full_a_reader_holds_the_log_file" if held else "database_full_and_no_line_to_delete")
        if now >= self.next_crowded:
            self.next_crowded = now + self.limits.crowded_log_seconds
            biggest = max(self.per_address.counts.values(), default=0)
            if biggest > self.limits.crowded_sockets:
                self.log.event("crowded", sockets=biggest, groups=len(self.per_address.counts))

    def on_tick(self, now):
        wall = self.store.clock()
        for peer in list(self.chat.peers):
            if peer.closed:
                if peer.closed_at is not None and now - peer.closed_at >= self.limits.close_grace_seconds:
                    peer.writer.transport.abort()                     # (a closed socket whose reader never takes the rest of the output would stay for ever)
            elif peer.identity is not None and peer.identity.expires and wall >= peer.identity.expires:
                peer.close(1000, "the login ran out")                  # (a login of 30 days, and a socket that is older than that)
                self.chat.presence.forget(peer.identity.account_id)
            elif now - peer.last_rx >= self.limits.silence_seconds:
                peer.close(1001, "silent")
            elif now - peer.last_ping >= self.limits.ping_seconds:
                peer.last_ping = now
                peer.write(ws.encode_frame(ws.PING))
        try:                                             # (the roles that ran out are told to the pages, and the people who left are forgotten)
            self.chat.roles.on_tick(now)
        except Exception as e:
            self.roles_trouble(now, e)
        try:
            self.ai.relay.on_tick(now)                   # (the armed tabs: pings, the silent, an hour with no call, a login that ran out)
        except Exception as e:
            self.log.event("error", kind=type(e).__name__, where="ai")
        try:                                             # (the likes of replays that the counts door could not take back at Forget me: hub/likedoor.py)
            self.likes.on_tick(now)
        except Exception as e:
            self.log.event("error", kind=type(e).__name__, where="likes")
        pictures = getattr(self.sessions, "pictures", None)
        if pictures is not None:
            try:                                         # (the pictures are read again once a tick when something changed, here or in the command line: the pages of an account whose picture changed are told, and the list's rows read this)
                pictures.sync()
            except Exception as e:
                self.pictures_trouble(now, e)
        if self.analytics.collector is not None:
            try:                                         # (the counter's counters, the new day, the hour's work: hub/analytics.py)
                self.analytics.collector.on_tick()
            except Exception as e:
                self.log.event("error", kind=type(e).__name__, where="analytics")
        try:                                             # (the flags that take posting of images away: read again when the counter says that they changed, here or in the command line; the pages of those accounts are told)
            if self.images.on:
                self.chat.images_changed(self.images.sync())
            self.images.on_tick(now)
        except Exception as e:
            self.images_trouble(now, e)
        try:                                             # (the count of people and the list of the front page, on their own: a bug in them never stops the retention below, and a failing purge never stops them)
            count = self.chat.presence.people()
            if count != self.online_shown and now - self.online_at >= self.limits.online_seconds:
                self.online_shown, self.online_at = count, now
                self.chat.online()
            self.chat.presence.flush(now)
            self.chat.people.sweep(now)                                # (an invitation whose room is gone ends)
        except Exception as e:
            self.presence_trouble(now, e)
        if now >= self.next_deletions:
            self.next_deletions = now + self.limits.deletions_seconds
            self.chat.sync_deletions()
        if now >= self.next_forget:
            self.next_forget = now + 60.0
            self.chat.account_limits.forget_idle(now)
            self.chat.pick_limits.forget_idle(now)
            self.chat.pics_limits.forget_idle(now)
            self.chat.wait_limits.forget_idle(now)
            self.images.uploads.forget_idle(now)
            self.image_door.forget_idle(now)
            self.chat.delimg_limits.forget_idle(now)
            self.chat.named_limits.forget_idle(now)
            self.chat.commands.forget_idle(now)
            self.chat.people.forget_idle(now)
            self.chat.follows.forget_idle(now)
            self.chat.nicknames.forget_idle(now)
            self.chat.messages.forget_idle(now)
            self.chat.reactions.forget_idle(now)
            self.chat.whispers.forget_idle(now)
            self.channels.maybe_refresh(now)
            self.admin.forget_idle(now)
            self.settings_door.forget_idle(now)
            self.likes.forget_idle(now)
            self.analytics.forget_idle(now)
            self.ai.forget_idle(now)
            self.discord_bridge.forget_idle(now)
            self.shards.forget_idle(now)
            self.active_match.forget_idle(now)
            if hasattr(self.sessions, "forget_idle"):
                self.sessions.forget_idle(now, wall)
        if now >= self.next_purge:
            self.next_purge = now + self.limits.purge_failure_seconds         # (set first: a purge that fails is tried again in a minute, not at every tick)
            gone = self.store.purge(self.limits.purge_chunk)
            self.next_purge = now + (self.limits.tick_seconds if gone >= self.limits.purge_chunk else self.limits.purge_seconds)      # (a long backlog goes a chunk at a time)
            self.next_checkpoint = now + self.limits.checkpoint_retry_seconds
            if gone:
                self.log.event("purge", lines=gone)
            self.chat.people.store_dropped()                           # (the mention of a line that the purge deleted went with it: the open pages are sent their lists again)
            self.chat.messages.after_purge()                           # (the messages past their 7 days went with it: the open pages are sent their conversations again)
        elif self.store.unsettled and now >= self.next_checkpoint:
            self.next_checkpoint = now + self.limits.checkpoint_retry_seconds
            self.store.checkpoint()
        if now >= self.next_room:
            self.next_room = now + self.limits.tick_seconds
            if self.pruning or self.store.size() >= self.limits.prune_from_bytes:
                self.next_room = now + self.limits.purge_failure_seconds         # (set first, as for the purge: a database that refuses is tried again in a minute, not at every tick)
                gone = self.store.make_room(self.limits.prune_to_bytes, self.limits.purge_chunk, self.limits.keep_lines)
                self.pruning = gone > 0                                           # (a chunk a tick, until the store is down to prune_to_percent or no line may go)
                self.next_room = now + self.limits.tick_seconds
                if gone:
                    self.log.event("prune", lines=gone)
                    self.chat.people.store_dropped()
                elif self.store.size() >= self.limits.prune_from_bytes:           # (nothing went and it is still over the mark: it is not asked again at every tick)
                    held = self.store.unsettled                                    # (make_room has just tried to cut the log file: if that was refused, a reader holds the database)
                    self.next_room = now + (self.limits.checkpoint_retry_seconds if held else self.limits.purge_failure_seconds)
                    if self.store.size() >= self.limits.db_max_bytes:
                        self.log.event("warning", what="database_full_a_reader_holds_the_log_file" if held else "database_full_and_no_line_to_delete")
        if now >= self.next_crowded:
            self.next_crowded = now + self.limits.crowded_log_seconds
            biggest = max(self.per_address.counts.values(), default=0)
            if biggest > self.limits.crowded_sockets:
                self.log.event("crowded", sockets=biggest, groups=len(self.per_address.counts))      # (no address: see docs/HUB.md, "Behind a reverse proxy")


def scrubbed_error(log, context):
    """What the event loop reports of a task or a callback that failed without anybody reading it (asyncio's own report holds the text of the error and its traceback, and a text can hold an
    id): the class of the error, in the log, and nothing else."""
    error = context.get("exception")
    log.event("error", kind=type(error).__name__ if error is not None else "none", where="loop")


async def serve(cfg, store, sessions, log):
    hub = Hub(cfg, store, sessions, log)
    port = await hub.start(cfg.host, cfg.port)
    log.event("listening", port=port)
    stop = asyncio.Event()
    loop = asyncio.get_running_loop()
    loop.set_exception_handler(lambda _loop, context: scrubbed_error(log, context))
    for sig in (signal.SIGTERM, signal.SIGINT):
        loop.add_signal_handler(sig, stop.set)
    await stop.wait()
    log.event("stopping")
    await hub.stop()


def main(env=None):
    try:
        cfg = configmod.load(os.environ if env is None else env)
    except configmod.ConfigError as e:
        print("hub: %s" % e, file=sys.stderr)
        return 2
    log = Log()
    log.event("start", **cfg.summary())
    log.event("note", what="sockets_are_counted_for_each_X-Client-Address_that_nginx_sets_see_docs/HUB.md")
    if cfg.test_login:
        log.event("warning", what="test_login_is_on")
    if cfg.discord_test_url:
        log.event("warning", what="a_fake_discord_is_on")
    if (cfg.login_client_id or cfg.login_client_secret) and not cfg.login_on:
        log.event("warning", what="discord_login_off_needs_id_secret_and_site_address")
    admindoor.warn(cfg, log)
    if cfg.game_admin_url and not cfg.admin_gate_on:
        log.event("warning", what="bots_command_off_no_good_admin_key")
    if cfg.counts_url and not cfg.admin_gate_on:
        log.event("warning", what="forget_me_cannot_reach_the_likes_no_good_admin_key")
    if cfg.roles_partial:
        log.event("warning", what="discord_roles_off_needs_token_server_and_a_role")
    if cfg.mariadb_hub is not None:
        store = storemod.MariaDbStore(cfg.mariadb_hub)
    else:
        store = storemod.Store(cfg.db, busy_ms=300)                      # (the one thread of the hub waits at most this long for another process's write)
    try:
        if cfg.mariadb_hub is None:
            store.checkpoint()                  # (what a crash left in the log file)
        asyncio.run(serve(cfg, store, sessionmod.make(cfg), log))
    finally:
        store.close()
    return 0
