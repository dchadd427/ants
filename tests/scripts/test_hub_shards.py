#!/usr/bin/env python3
"""Unit and integration tests for Phase 2A multi-shard aggregator and drain-aware routing (hub/shards.py).

Covers:
  - ANTS_SERVER_SHARDS parsing, strict validation (no raw-value echo), and single-shard default fallback
  - Concurrent polling of /readyz, /busy, /lobbies, and /live across configured shards
  - Merging public/private lobbies and live matches with `shard` and `ws_path` metadata
  - Drain-aware least-loaded room placement (skipping 503 /readyz draining/restoring/stale shards)
  - Zero-drop scale-down lifecycle (draining shard keeps existing lobbies/live visible until matches == 0 -> drain_safe)
  - End-to-end Hub HTTP door (/hub/shards, /hub/shards/assign, /hub/shards/lobbies, /hub/shards/live, /hub/shards/busy)
    against real loopback fake shards, plus HTTP method/query/body/rate-limit hardening.
"""
import asyncio
import io
import json
import os
import sys
import tempfile
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, REPO)
sys.path.insert(0, HERE)

from hub import config as configmod, limits as limitmod, session as sessionmod, shards as shardsmod, store as storemod  # noqa: E402
from hub.log import Log  # noqa: E402
from hub.server import Hub  # noqa: E402


class FakeClock:
    def __init__(self, now=100.0):
        self.now = float(now)

    def __call__(self):
        return self.now

    def advance(self, seconds):
        self.now += float(seconds)


class FakeShardServer:
    """Minimal loopback HTTP/1.1 server mimicking one ants_server shard (ws_port + replay_port)."""

    def __init__(self, *, ready=True, draining=False, restoring=0, matches=0, players=0, lobbies=None, live=None, sim_rules=12, stats=None, live_blobs=None):
        self.ready = ready
        self.draining = draining
        self.restoring = restoring
        self.matches = matches
        self.players = players
        self.lobbies = list(lobbies or [])
        self.live = list(live or [])
        self.sim_rules = sim_rules
        self.stats = dict(stats or {})
        self.live_blobs = dict(live_blobs or {})
        self.replay_enabled = True
        self._ws_server = None
        self._replay_server = None
        self.ws_port = None
        self.replay_port = None

    async def start(self):
        self._ws_server = await asyncio.start_server(self._handle_ws_port, "127.0.0.1", 0)
        self._replay_server = await asyncio.start_server(self._handle_replay_port, "127.0.0.1", 0)
        self.ws_port = self._ws_server.sockets[0].getsockname()[1]
        self.replay_port = self._replay_server.sockets[0].getsockname()[1]

    async def stop(self):
        for srv in (self._ws_server, self._replay_server):
            if srv is not None:
                srv.close()
                await srv.wait_closed()

    @staticmethod
    def _encode_json(status, obj):
        reason = {200: "OK", 404: "Not Found", 503: "Service Unavailable"}.get(status, "Status")
        body = json.dumps(obj, separators=(",", ":")).encode("utf-8")
        head = (
            "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n"
            % (status, reason, len(body))
        ).encode("ascii")
        return head + body

    async def _read_path(self, reader):
        head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 2.0)
        first = head.split(b"\r\n", 1)[0].decode("ascii", "replace")
        parts = first.split(" ")
        return parts[1] if len(parts) >= 2 else ""

    async def _handle_ws_port(self, reader, writer):
        try:
            path = await self._read_path(reader)
            if path == "/readyz":
                ok = self.ready and not self.draining and self.restoring == 0
                status = 200 if ok else 503
                writer.write(self._encode_json(status, {"ok": ok, "restoring": self.restoring, "draining": self.draining}))
            elif path == "/busy":
                writer.write(self._encode_json(200, {"matches": self.matches, "players": self.players}))
            elif path == "/stats":
                writer.write(self._encode_json(200, self.stats))
            else:
                writer.write(self._encode_json(404, {"error": "not_found"}))
            await writer.drain()
        except Exception:
            pass
        finally:
            writer.close()

    async def _handle_replay_port(self, reader, writer):
        try:
            path = await self._read_path(reader)
            if not self.replay_enabled:
                writer.write(self._encode_json(404, {"error": "off"}))
            elif path == "/lobbies":
                pub_count = sum(1 for row in self.lobbies if not row.get("private"))
                writer.write(self._encode_json(200, {"format": 1, "lobbies": self.lobbies, "count": pub_count}))
            elif path == "/live":
                writer.write(self._encode_json(200, {"count": len(self.live), "live": self.live, "sim_rules": self.sim_rules}))
            elif path.startswith("/live/"):
                raw_id = path[len("/live/"):]
                blob = self.live_blobs.get(raw_id)
                if blob is not None:
                    data, live_hdr = blob
                    hdr = (
                        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %d\r\n"
                        "X-Ants-Live: %s\r\nConnection: close\r\n\r\n" % (len(data), live_hdr)
                    ).encode("ascii")
                    writer.write(hdr + data)
                else:
                    writer.write(self._encode_json(404, {"error": "no such live match", "ended": True, "turns": 800, "replay": "ants-M1-20261215-010000Z.antsrep"}))
            else:
                writer.write(self._encode_json(404, {"error": "not_found"}))
            await writer.drain()
        except Exception:
            pass
        finally:
            writer.close()


async def raw_http_request(port, method, path, headers=None, body=b""):
    reader, writer = await asyncio.open_connection("127.0.0.1", port)
    try:
        lines = ["%s %s HTTP/1.1" % (method, path), "Host: 127.0.0.1:%d" % port, "Connection: close"]
        for k, v in (headers or {}).items():
            lines.append("%s: %s" % (k, v))
        if body:
            lines.append("Content-Length: %d" % len(body))
        writer.write(("\r\n".join(lines) + "\r\n\r\n").encode("ascii") + body)
        await writer.drain()
        data = await asyncio.wait_for(reader.read(65536), 3.0)
    finally:
        writer.close()
    head, _, payload = data.partition(b"\r\n\r\n")
    status = int(head.split(b"\r\n", 1)[0].split(b" ")[1])
    return status, json.loads(payload.decode("utf-8")) if payload else None


class ConfigParsing(unittest.TestCase):
    def test_unset_or_empty_defaults_to_single_shard_ants_server(self):
        self.assertEqual(shardsmod.parse_shards(""), ())
        self.assertEqual(shardsmod.parse_shards("   "), ())
        resolved = shardsmod.resolve_shards("")
        self.assertEqual(resolved, (shardsmod.DEFAULT_SINGLE_SHARD,))
        self.assertEqual(resolved[0].id, "default")
        self.assertEqual(resolved[0].host, "ants-server")
        self.assertEqual(resolved[0].ws_port, 4002)
        self.assertEqual(resolved[0].replay_port, 4020)
        self.assertEqual(resolved[0].ws_path, "/ws")

        cfg = configmod.load({})
        self.assertFalse(cfg.shards_configured)
        self.assertEqual(cfg.server_shards, ())
        self.assertEqual(cfg.effective_shards, (shardsmod.DEFAULT_SINGLE_SHARD,))
        self.assertEqual(cfg.summary()["shards_configured"], 0)

    def test_valid_multi_shard_specs_and_ports(self):
        raw = "s1=ants-server-1, s2=10.0.0.12:4102, s3=127.0.0.1:4202:4220, eu_west-1=[::1]:4302:4320"
        specs = shardsmod.parse_shards(raw)
        self.assertEqual(len(specs), 4)
        self.assertEqual(specs[0], shardsmod.ShardSpec("s1", "ants-server-1", 4002, 4020, "/ws/s1"))
        self.assertEqual(specs[1], shardsmod.ShardSpec("s2", "10.0.0.12", 4102, 4020, "/ws/s2"))
        self.assertEqual(specs[2], shardsmod.ShardSpec("s3", "127.0.0.1", 4202, 4220, "/ws/s3"))
        self.assertEqual(specs[3], shardsmod.ShardSpec("eu_west-1", "[::1]", 4302, 4320, "/ws/eu_west-1"))

        cfg = configmod.load({"ANTS_SERVER_SHARDS": raw, "ANTS_SERVER_SHARDS_POLL_SECONDS": "1.5"})
        self.assertTrue(cfg.shards_configured)
        self.assertEqual(cfg.effective_shards, specs)
        self.assertEqual(cfg.server_shards_poll_seconds, 1.5)
        self.assertEqual(cfg.summary()["shards_configured"], 4)

    def test_invalid_shard_specs_fail_closed_without_echoing_input(self):
        bad_values = [
            "ants-server-1",                         # missing id=
            "=ants-server-1",                        # empty id
            "S1=ants-server-1",                      # uppercase id
            "s1/bad=ants-server-1",                  # slash in id
            "s1..=ants-server-1",                    # dots in id
            ("a" * 33) + "=ants-server-1",           # id > 32 chars
            "s1=ants-server-1,s1=ants-server-2",     # duplicate id
            "s1=http://ants-server-1:4002",          # scheme not allowed
            "s1=ants-server-1/ws",                   # path not allowed
            "s1=ants-server-1:0",                    # port 0
            "s1=ants-server-1:65536",                # port > 65535
            "s1=ants-server-1:04002",                # leading zero port
            "s1=ants-server-1:4002:4020:4030",       # too many ports
            "s1=999.999.999.999",                    # bad IPv4
            "s1=169.254.169.254:80",
            "s1=169.254.0.1",
            "s1=[fe80::1]",
            "s1=[febf::1]",
            "s1=[::ffff:169.254.169.254]",
            "s1=-badhost",                           # leading hyphen
            "s1=bad..host",                          # double dot
            "s1=[::1",                               # unclosed IPv6
            "s1=ants-server-1\r\nX-Evil: 1",         # CRLF injection
            "s1=ants-server-1,",                     # trailing comma
            ",".join("s%d=host-%d" % (i, i) for i in range(shardsmod.MAX_SHARDS + 1)),
        ]
        for bad in bad_values:
            with self.subTest(bad=bad):
                with self.assertRaises(configmod.ConfigError) as ctx:
                    configmod.load({"ANTS_SERVER_SHARDS": bad})
                self.assertNotIn("X-Evil", str(ctx.exception))
                self.assertNotIn("ants-server-1", str(ctx.exception))

    def test_invalid_poll_interval_rejected(self):
        for bad in ("0", "0.1", "61", "abc", "nan", "inf"):
            with self.subTest(bad=bad):
                with self.assertRaises(configmod.ConfigError):
                    configmod.load({"ANTS_SERVER_SHARDS_POLL_SECONDS": bad})


class ShardDirectoryLogic(unittest.IsolatedAsyncioTestCase):
    async def test_launch_during_lobbies_read_cannot_leave_both_feeds_empty(self):
        launched = False

        async def fetch(host, port, path, body_max):
            nonlocal launched
            if path == "/lobbies":
                await asyncio.sleep(0)  # A concurrent live read would see the old state.
                launched = True
                return 200, {"lobbies": []}
            if path == "/live":
                return 200, {"live": [{"slot": 7, "id": "new"}] if launched else []}
            return 200, {"ok": True}

        directory = shardsmod.ShardDirectory(shardsmod.parse_shards("s1=shard-1:4002:4020"), fetcher=fetch)
        await directory.poll_once()
        self.assertEqual(directory.merged_lobbies()["lobbies"], [])
        self.assertEqual([row["slot"] for row in directory.merged_live()["live"]], [7])

    async def test_merges_lobbies_and_live_and_picks_least_loaded_ready_shard(self):
        clock = FakeClock(100.0)
        specs = shardsmod.parse_shards("s1=shard-1:4002:4020,s2=shard-2:4002:4020")
        responses = {
            ("shard-1", 4002, "/readyz"): (200, {"ok": True, "restoring": 0, "draining": False}),
            ("shard-1", 4002, "/busy"): (200, {"matches": 3, "players": 10}),
            ("shard-1", 4020, "/lobbies"): (200, {
                "format": 1,
                "count": 1,
                "lobbies": [
                    {"code": "ALPHA1", "host": "Alice", "map": "classic.lvl", "people": 2, "bots": 0, "free": 2, "size": 4},
                    {"private": True, "host": "SecretHost", "map": "classic.lvl", "people": 2, "bots": 0, "free": 2, "size": 4},
                ],
            }),
            ("shard-1", 4020, "/live"): (200, {
                "count": 1,
                "sim_rules": 12,
                "protocol": 36,
                "version": "v0.30.3",
                "live": [{"id": "CLASSIC-20261215-010203Z", "map": "CLASSIC", "players": ["Alice", "Bob"], "turns": 120}],
            }),
            ("shard-2", 4002, "/readyz"): (200, {"ok": True, "restoring": 0, "draining": False}),
            ("shard-2", 4002, "/busy"): (200, {"matches": 1, "players": 2}),
            ("shard-2", 4020, "/lobbies"): (200, {
                "format": 1,
                "count": 1,
                "lobbies": [
                    {"code": "BETA22", "host": "Carol", "map": "island.lvl", "people": 1, "bots": 0, "free": 3, "size": 4},
                ],
            }),
            ("shard-2", 4020, "/live"): (200, {
                "count": 1,
                "sim_rules": 12,
                "protocol": 36,
                "version": "v0.30.4",
                "live": [{"id": "ISLAND-20261215-010204Z", "map": "ISLAND", "players": ["Carol", "Dave"], "turns": 60}],
            }),
        }

        async def fake_fetch(host, port, path, _body_max):
            return responses.get((host, port, path))

        directory = shardsmod.ShardDirectory(specs, clock=clock, fetcher=fake_fetch)
        await directory.poll_once()

        # Lobbies: public rows first, private rows last, count == public count, shard + ws_path tagged
        lobbies = directory.merged_lobbies()
        self.assertEqual(lobbies["format"], 1)
        self.assertEqual(lobbies["count"], 2)
        self.assertEqual(lobbies["protocol"], 36)
        self.assertEqual(lobbies["version"], "v0.30.4")
        self.assertEqual(directory.live_protocol(), 36)
        self.assertEqual(directory.live_version(), "v0.30.4")
        self.assertEqual(len(lobbies["lobbies"]), 3)
        self.assertEqual([r.get("code") for r in lobbies["lobbies"][:2]], ["ALPHA1", "BETA22"])
        self.assertEqual([r["shard"] for r in lobbies["lobbies"][:2]], ["s1", "s2"])
        self.assertEqual([r["ws_path"] for r in lobbies["lobbies"][:2]], ["/ws/s1", "/ws/s2"])
        self.assertTrue(lobbies["lobbies"][2].get("private"))
        self.assertEqual(lobbies["lobbies"][2]["shard"], "s1")

        # Live matches: shard-prefixed IDs + raw_id + live_path + ws_path
        live = directory.merged_live()
        self.assertEqual(live["count"], 2)
        self.assertEqual(live["sim_rules"], 12)
        self.assertEqual(live["protocol"], 36)
        self.assertEqual(live["version"], "v0.30.4")
        self.assertEqual(live["live"][0]["id"], "s1/CLASSIC-20261215-010203Z")
        self.assertEqual(live["live"][0]["raw_id"], "CLASSIC-20261215-010203Z")
        self.assertEqual(live["live"][0]["live_path"], "/hub/shards/live/s1/CLASSIC-20261215-010203Z")
        self.assertEqual(live["live"][0]["ws_path"], "/ws/s1")
        self.assertEqual(live["live"][1]["id"], "s2/ISLAND-20261215-010204Z")

        # A numbered match can occupy a slot without having a stream to route.
        directory.states[0].live += ({"slot": 3, "id": "", "spectatable": False, "live_delay_remaining_s": 0},)
        locked = directory.merged_live()["live"][1]
        self.assertEqual((locked["slot"], locked["id"], locked["live_path"]), (3, "", ""))
        self.assertFalse(locked["spectatable"])
        directory.states[0].live = directory.states[0].live[:-1]

        # Aggregated busy counts
        busy = directory.aggregated_busy()
        self.assertEqual(busy, {
            "matches": 4,
            "players": 12,
            "ready_shards": 2,
            "draining_shards": 0,
            "reachable_shards": 2,
            "total_shards": 2,
        })

        # Placement picks s2 (1 match < 3 matches)
        chosen = directory.pick_shard()
        self.assertIsNotNone(chosen)
        self.assertEqual(chosen.spec.id, "s2")
        self.assertEqual(chosen.spec.ws_path, "/ws/s2")

        # Snapshot never exposes internal hostnames or ports
        snap_text = json.dumps(directory.snapshot())
        self.assertNotIn("shard-1", snap_text)
        self.assertNotIn("shard-2", snap_text)
        self.assertNotIn("4002", snap_text)

    async def test_draining_shard_skipped_for_new_rooms_but_keeps_existing_lobbies_and_live(self):
        clock = FakeClock(200.0)
        specs = shardsmod.parse_shards("s1=shard-1,s2=shard-2")
        s1_draining = True
        s1_matches = 2

        async def fake_fetch(host, port, path, _body_max):
            if host == "shard-1":
                if path == "/readyz":
                    return (503, {"ok": False, "restoring": 0, "draining": s1_draining})
                if path == "/busy":
                    return (200, {"matches": s1_matches, "players": s1_matches * 2})
                if path == "/lobbies":
                    return (200, {"format": 1, "count": 1, "lobbies": [{"code": "DRAIN1", "host": "H1"}]})
                if path == "/live":
                    return (200, {"count": 1, "live": [{"id": "LIVE-1", "map": "M1"}]})
            else:
                if path == "/readyz":
                    return (200, {"ok": True, "restoring": 0, "draining": False})
                if path == "/busy":
                    return (200, {"matches": 5, "players": 16})
                if path == "/lobbies":
                    return (200, {"format": 1, "count": 0, "lobbies": []})
                if path == "/live":
                    return (200, {"count": 0, "live": []})
            return None

        directory = shardsmod.ShardDirectory(specs, clock=clock, fetcher=fake_fetch)
        await directory.poll_once()

        # Even though s1 has fewer matches (2 < 5), it is draining so new rooms go to s2
        chosen = directory.pick_shard()
        self.assertIsNotNone(chosen)
        self.assertEqual(chosen.spec.id, "s2")

        # Existing lobby & live match on draining s1 are still visible
        self.assertEqual(directory.merged_lobbies()["count"], 1)
        self.assertEqual(directory.merged_lobbies()["lobbies"][0]["code"], "DRAIN1")
        self.assertEqual(directory.merged_live()["count"], 1)
        self.assertEqual(directory.merged_live()["live"][0]["id"], "s1/LIVE-1")

        # Not yet safe to shut down s1 while matches == 2
        self.assertFalse(directory.state_of("s1").drain_safe)

        # Once s1 finishes all active matches, drain_safe flips True
        s1_matches = 0
        await directory.poll_once()
        self.assertTrue(directory.state_of("s1").drain_safe)
        snap = directory.snapshot()
        s1_snap = [s for s in snap["shards"] if s["id"] == "s1"][0]
        self.assertTrue(s1_snap["draining"])
        self.assertFalse(s1_snap["ready"])
        self.assertTrue(s1_snap["drain_safe"])

    async def test_equal_load_ties_rotate_round_robin_for_bursts(self):
        clock = FakeClock(300.0)
        specs = shardsmod.parse_shards("s1=h1,s2=h2,s3=h3")

        async def fake_fetch(host, port, path, _body_max):
            if path == "/readyz":
                return (200, {"ok": True, "restoring": 0, "draining": False})
            if path == "/busy":
                return (200, {"matches": 0, "players": 0})
            if path == "/lobbies":
                return (200, {"format": 1, "count": 0, "lobbies": []})
            if path == "/live":
                return (200, {"count": 0, "live": []})
            return None

        directory = shardsmod.ShardDirectory(specs, clock=clock, fetcher=fake_fetch)
        await directory.poll_once()
        picks = [directory.pick_shard().spec.id for _ in range(6)]
        self.assertEqual(picks, ["s1", "s2", "s3", "s1", "s2", "s3"])

    async def test_restoring_unreachable_and_stale_shards_are_skipped(self):
        clock = FakeClock(400.0)
        specs = shardsmod.parse_shards("s1=h1,s2=h2,s3=h3")

        async def fake_fetch(host, port, path, _body_max):
            if host == "h1":
                return (503, {"ok": False, "restoring": 2, "draining": False}) if path == "/readyz" else (200, {"matches": 0, "players": 0})
            if host == "h2":
                return None  # unreachable
            if host == "h3":
                if path == "/readyz":
                    return (200, {"ok": True, "restoring": 0, "draining": False})
                if path == "/busy":
                    return (200, {"matches": 1, "players": 2})
                return (404, {"error": "off"})  # replay port disabled
            return None

        directory = shardsmod.ShardDirectory(specs, clock=clock, stale_seconds=10.0, fetcher=fake_fetch)
        await directory.poll_once()

        # Only s3 is ready (even with replay port returning 404)
        self.assertEqual(directory.pick_shard().spec.id, "s3")
        self.assertEqual(directory.merged_lobbies()["count"], 0)
        self.assertEqual(directory.merged_live()["count"], 0)

        # Advance clock beyond stale_seconds -> no shard is fresh -> placement returns None
        clock.advance(11.0)
        self.assertIsNone(directory.pick_shard())
        self.assertIsNone(directory.merged_lobbies())
        self.assertIsNone(directory.merged_live())
        self.assertIsNone(directory.aggregated_busy())

    async def test_single_shard_default_preserves_unprefixed_live_id_and_ws_path(self):
        clock = FakeClock(500.0)

        async def fake_fetch(host, port, path, _body_max):
            self.assertEqual(host, "ants-server")
            if path == "/readyz":
                return (200, {"ok": True, "restoring": 0, "draining": False})
            if path == "/busy":
                return (200, {"matches": 1, "players": 2})
            if path == "/lobbies":
                return (200, {"format": 1, "count": 1, "lobbies": [{"code": "ONE1"}]})
            if path == "/live":
                return (200, {"count": 1, "live": [{"id": "MAP-20261215-000000Z"}]})
            return None

        directory = shardsmod.ShardDirectory.from_env({}, clock=clock, fetcher=fake_fetch)
        self.assertTrue(directory.is_single_default)
        await directory.poll_once()
        chosen = directory.pick_shard()
        self.assertEqual(chosen.spec.ws_path, "/ws")
        live = directory.merged_live()
        self.assertEqual(live["live"][0]["id"], "MAP-20261215-000000Z")
        self.assertEqual(live["live"][0]["live_path"], "/live/MAP-20261215-000000Z")


class RealHttpAndHubIntegration(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self._tmp = tempfile.TemporaryDirectory(prefix="ants_hub_shards.")
        self._hubs = []
        self._stores = []
        self._shards = []

    async def asyncTearDown(self):
        for hub in self._hubs:
            await hub.stop()
        for store in self._stores:
            store.close()
        for sh in self._shards:
            await sh.stop()
        self._tmp.cleanup()

    async def _start_hub(self, env_overrides=None, limits=None):
        env = {
            "ANTS_HUB_HOST": "127.0.0.1",
            "ANTS_HUB_PORT": "0",
            "ANTS_HUB_DB": os.path.join(self._tmp.name, "hub-%d.db" % len(self._hubs)),
            "ANTS_HUB_ANALYTICS": "off",
        }
        if env_overrides:
            env.update(env_overrides)
        cfg = configmod.load(env)
        store = storemod.Store(cfg.db)
        self._stores.append(store)
        hub = Hub(cfg, store, sessionmod.make(cfg), Log(io.StringIO()), limits=limits or limitmod.Limits())
        await hub.start("127.0.0.1", 0)
        self._hubs.append(hub)
        return hub

    async def test_multi_shard_end_to_end_and_drain_scale_down(self):
        s1 = FakeShardServer(
            matches=2,
            players=6,
            lobbies=[{"code": "ROOM1", "host": "Alice", "map": "m1.lvl"}],
            live=[{"id": "M1-20261215-010000Z", "map": "M1", "players": ["Alice", "Bob"]}],
        )
        s2 = FakeShardServer(
            matches=0,
            players=0,
            lobbies=[{"code": "ROOM2", "host": "Carol", "map": "m2.lvl"}],
            live=[],
        )
        await s1.start()
        await s2.start()
        self._shards.extend([s1, s2])

        shards_env = "s1=127.0.0.1:%d:%d,s2=127.0.0.1:%d:%d" % (s1.ws_port, s1.replay_port, s2.ws_port, s2.replay_port)
        hub = await self._start_hub({"ANTS_SERVER_SHARDS": shards_env, "ANTS_SERVER_SHARDS_POLL_SECONDS": "60"})
        await hub.shards.directory.poll_once()

        # Assign picks least-loaded ready shard (s2: 0 matches < s1: 2 matches)
        st, body = await raw_http_request(hub.port, "GET", "/hub/shards/assign")
        self.assertEqual(st, 200)
        self.assertEqual(body["shard"], "s2")
        self.assertEqual(body["ws_path"], "/ws/s2")

        # Merged lobbies & live over HTTP
        st, lobbies = await raw_http_request(hub.port, "GET", "/hub/shards/lobbies")
        self.assertEqual(st, 200)
        self.assertEqual(lobbies["count"], 2)
        self.assertEqual({r["code"] for r in lobbies["lobbies"]}, {"ROOM1", "ROOM2"})

        st, live = await raw_http_request(hub.port, "GET", "/hub/shards/live")
        self.assertEqual(st, 200)
        self.assertEqual(live["count"], 1)
        self.assertEqual(live["live"][0]["id"], "s1/M1-20261215-010000Z")

        st, busy = await raw_http_request(hub.port, "GET", "/hub/shards/busy")
        self.assertEqual(st, 200)
        self.assertEqual(busy["matches"], 2)
        self.assertEqual(busy["players"], 6)
        self.assertEqual(busy["ready_shards"], 2)

        # Drain s2 (0 matches -> immediately drain_safe); new rooms now route to s1!
        s2.draining = True
        await hub.shards.directory.poll_once()

        st, assign = await raw_http_request(hub.port, "GET", "/hub/shards/assign")
        self.assertEqual(st, 200)
        self.assertEqual(assign["shard"], "s1")
        self.assertEqual(assign["ws_path"], "/ws/s1")

        st, snap = await raw_http_request(hub.port, "GET", "/hub/shards")
        self.assertEqual(st, 200)
        by_id = {s["id"]: s for s in snap["shards"]}
        self.assertTrue(by_id["s2"]["draining"])
        self.assertTrue(by_id["s2"]["drain_safe"])
        self.assertFalse(by_id["s1"]["draining"])

        # Drain s1 too -> no ready shard -> 503 no_ready_shard
        s1.draining = True
        await hub.shards.directory.poll_once()
        st, err = await raw_http_request(hub.port, "GET", "/hub/shards/assign")
        self.assertEqual(st, 503)
        self.assertEqual(err["error"], "no_ready_shard")

    async def test_unconfigured_single_shard_fallback_and_http_hardening(self):
        hub = await self._start_hub(limits=limitmod.Limits(shards_burst=6, shards_refill_seconds=60.0))

        # Single-shard backward-compatible defaults
        st, assign = await raw_http_request(hub.port, "GET", "/hub/shards/assign")
        self.assertEqual(st, 200)
        self.assertEqual(assign, {"shard": "default", "ws_path": "/ws", "single_shard": True})

        st, snap = await raw_http_request(hub.port, "GET", "/hub/shards")
        self.assertEqual(st, 200)
        self.assertTrue(snap["single_shard"])
        self.assertEqual(snap["shards"][0]["ws_path"], "/ws")

        st, off = await raw_http_request(hub.port, "GET", "/hub/shards/lobbies")
        self.assertEqual(st, 503)
        self.assertEqual(off["error"], "shards_off")

        # Hardening: non-GET -> 405, query -> 404, body -> 400, unknown subpath -> 404
        st, _ = await raw_http_request(hub.port, "POST", "/hub/shards/assign")
        self.assertEqual(st, 405)
        st, _ = await raw_http_request(hub.port, "GET", "/hub/shards?foo=1")
        self.assertEqual(st, 404)
        st, _ = await raw_http_request(hub.port, "GET", "/hub/shards", body=b"{}")
        self.assertEqual(st, 400)
        st, _ = await raw_http_request(hub.port, "GET", "/hub/shards/unknown")
        self.assertEqual(st, 404)

        # Rate limit enforcement (burst=6: first 6 requests already spent 3 above, next 3 pass, then 429)
        statuses = []
        for _ in range(5):
            s, _ = await raw_http_request(hub.port, "GET", "/hub/shards/assign")
            statuses.append(s)
        self.assertIn(429, statuses)

    async def test_stats_aggregation_live_snapshot_proxy_and_dynamic_registry(self):
        s1 = FakeShardServer(
            matches=2, players=6,
            stats={"online": 100, "local": 50},
            live=[{"id": "M1-20261215-010000Z", "map": "TREASURE.LVL", "turns": 400}],
            live_blobs={"M1-20261215-010000Z": (b"ANTSREP\x00\x01\x02", "now=400; shown=400; delay=0")},
        )
        s2 = FakeShardServer(
            matches=0, players=0,
            stats={"online": 25, "local": 15},
        )
        await s1.start()
        await s2.start()
        self._shards.extend([s1, s2])
        shards_env = "s1=127.0.0.1:%d:%d" % (s1.ws_port, s1.replay_port)
        hub = await self._start_hub({"ANTS_SERVER_SHARDS": shards_env, "ANTS_SERVER_SHARDS_POLL_SECONDS": "60"})
        await hub.shards.directory.poll_once()

        # Dynamic registration of s2 without restarting hub
        created, state2 = hub.shards.register_shard("s2=127.0.0.1:%d:%d" % (s2.ws_port, s2.replay_port))
        self.assertTrue(created)
        await hub.shards.directory.poll_shard(state2)

        # /hub/shards/stats sums counters across s1 + s2
        st, stats_body = await raw_http_request(hub.port, "GET", "/hub/shards/stats")
        self.assertEqual(st, 200)
        self.assertEqual(stats_body["online"], 125)
        self.assertEqual(stats_body["local"], 65)
        self.assertEqual(stats_body["ready_shards"], 2)

        # /hub/shards/live/<shard>/<raw_id> proxies binary snapshot bytes + X-Ants-Live header
        reader, writer = await asyncio.open_connection("127.0.0.1", hub.port)
        try:
            req = ("GET /hub/shards/live/s1/M1-20261215-010000Z HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nConnection: close\r\n\r\n" % hub.port).encode("ascii")
            writer.write(req)
            await writer.drain()
            raw = await asyncio.wait_for(reader.read(65536), 3.0)
        finally:
            writer.close()
        head, _, payload = raw.partition(b"\r\n\r\n")
        head_text = head.decode("latin-1")
        self.assertTrue(head_text.startswith("HTTP/1.1 200 OK"))
        self.assertIn("X-Ants-Live: now=400; shown=400; delay=0", head_text)
        self.assertEqual(payload, b"ANTSREP\x00\x01\x02")

        # Unknown match on known shard forwards ended=true JSON 404; bad shard/path returns 404
        st, ended = await raw_http_request(hub.port, "GET", "/hub/shards/live/s1/OTHER-20261215-010000Z")
        self.assertEqual(st, 404)
        self.assertTrue(ended.get("ended"))
        st, bad = await raw_http_request(hub.port, "GET", "/hub/shards/live/nope/M1-20261215-010000Z")
        self.assertEqual(st, 404)
        self.assertFalse(bad.get("ended"))
        st, _ = await raw_http_request(hub.port, "GET", "/hub/shards/live/s1/../etc")
        self.assertEqual(st, 404)

        # Dynamic removal refuses busy shard s1 unless forced, allows drained/idle shard s2
        self.assertEqual(hub.shards.unregister_shard("s1"), "busy")
        self.assertEqual(hub.shards.unregister_shard("s2"), "removed")
        self.assertEqual(hub.shards.unregister_shard("s2"), "missing")
        self.assertEqual(hub.shards.unregister_shard("s1", force=True), "removed")
        self.assertIsNone(hub.shards.directory)

    async def test_admin_door_dynamic_shard_add_list_remove_and_modlog(self):
        s1 = FakeShardServer(matches=1, players=2)
        s2 = FakeShardServer(matches=0, players=0)
        await s1.start()
        await s2.start()
        self._shards.extend([s1, s2])
        owner_id = "900000000000000001"
        hub = await self._start_hub({
            "ANTS_HUB_PUBLIC_URL": "https://play.playants.org",
            "ANTS_HUB_OWNER": owner_id,
            "ANTS_ADMIN_GATE_SECRET": "test-shard-admin-secret-0123456789abcdef",
            "ANTS_HUB_TEST_LOGIN": "1",
            "ANTS_SERVER_SHARDS_POLL_SECONDS": "60",
        })
        base_hdrs = {
            "Origin": "https://play.playants.org",
            "Sec-Fetch-Site": "same-origin",
            "X-Hub-Test-Login": "%s:owner" % owner_id,
            "X-Client-Address": "127.0.0.1",
        }
        st, me = await raw_http_request(hub.port, "GET", "/hub/admin/api/me", headers=base_hdrs)
        self.assertEqual(st, 200)
        csrf = me["csrf"]
        post_hdrs = dict(base_hdrs, **{"Content-Type": "application/json", "X-Ants-Csrf": csrf})

        # Initially single-shard fallback
        st, snap0 = await raw_http_request(hub.port, "GET", "/hub/admin/api/shards", headers=base_hdrs)
        self.assertEqual(st, 200)
        self.assertTrue(snap0.get("single_shard"))

        # Add s1 and s2 dynamically without restarting hub
        st, add1 = await raw_http_request(
            hub.port, "POST", "/hub/admin/api/shardadd", headers=post_hdrs,
            body=json.dumps({"spec": "s1=127.0.0.1:%d:%d" % (s1.ws_port, s1.replay_port)}).encode("utf-8"),
        )
        self.assertEqual(st, 200)
        self.assertEqual(add1["shard"], "s1")
        self.assertTrue(add1["created"])

        st, add2 = await raw_http_request(
            hub.port, "POST", "/hub/admin/api/shardadd", headers=post_hdrs,
            body=json.dumps({"spec": "s2=127.0.0.1:%d:%d" % (s2.ws_port, s2.replay_port)}).encode("utf-8"),
        )
        self.assertEqual(st, 200)
        self.assertEqual(add2["shard"], "s2")

        for spec in ("BAD=evil;host", "meta=169.254.169.254:80", "local=[fe80::1]"):
            with self.subTest(spec=spec):
                st, _ = await raw_http_request(
                    hub.port, "POST", "/hub/admin/api/shardadd", headers=post_hdrs,
                    body=json.dumps({"spec": spec}).encode("utf-8"),
                )
                self.assertEqual(st, 400)

        # Busy shard s1 refused 409 shard_busy unless force=true; idle s2 removed cleanly
        st, busy_err = await raw_http_request(
            hub.port, "POST", "/hub/admin/api/shardremove", headers=post_hdrs,
            body=json.dumps({"id": "s1"}).encode("utf-8"),
        )
        self.assertEqual(st, 409)
        self.assertEqual(busy_err["error"], "shard_busy")

        st, rm2 = await raw_http_request(
            hub.port, "POST", "/hub/admin/api/shardremove", headers=post_hdrs,
            body=json.dumps({"id": "s2"}).encode("utf-8"),
        )
        self.assertEqual(st, 200)
        self.assertEqual(rm2["shard"], "s2")

        # Modlog recorded shard_add and shard_remove with shard id only (no host/port)
        actions = [(a.action, a.detail) for a in hub.store.actions(0, 20)]
        self.assertIn(("shard_add", "s1"), actions)
        self.assertIn(("shard_add", "s2"), actions)
        self.assertIn(("shard_remove", "s2"), actions)


class NginxShardsConfig(unittest.TestCase):
    def test_nginx_exposes_hub_shards_door_with_strict_guards(self):
        with open(os.path.join(REPO, "docker", "nginx.conf"), encoding="utf-8") as f:
            conf = f.read()
        self.assertIn("zone=ants_hub_shards:1m rate=30r/s;", conf)
        self.assertIn('map "$request_method $uri" $hub_shards_call {', conf)
        self.assertIn("location ~ ^(?:/hub/shards|/hub/bot-challenge/leaderboard)$ {", conf)
        self.assertIn("location ^~ /hub/shards/ {", conf)
        self.assertIn("shards", conf.split('$hub_admin_call {')[1].split("}")[0])
        self.assertIn("shardadd|shardremove", conf.split('$hub_admin_call {')[1].split("}")[0])


if __name__ == "__main__":
    unittest.main()
