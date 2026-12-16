# Load Balancing and Scaling

This guide explains how to place an external load balancer, CDN, or reverse proxy in front of the self-hosted **Ants** Docker stack, which tiers scale horizontally today, how health/readiness probes and graceful draining work, and the phased roadmap for multi-shard game servers and multi-instance chat hubs.

See [Self-hosting with Docker](BUILD_AND_RUN_DOCKER.md), [The dedicated server](SERVER.md), [The chat hub](HUB.md), and [Images in the chat](HUB_IMAGES.md) for single-host deployment details.

## Architecture Tiers: Stateless vs. Stateful

The stack in `docker-compose.stack.yml` splits into four services with distinct scaling properties:

| Service | Container / Port | State | Horizontal Scaling Status |
|---|---|---|---|
| **Web / Edge (`ants-beta`)** | Nginx (`:80`) | Stateless static assets, WASM bundle, map library pages, reverse proxy (local `limit_req`/`proxy_cache` zones; reads chat images from `ants-hub-images`) | **Scale horizontally now** behind an external L7 load balancer or CDN (`docker-compose.scale.yml`). |
| **Image Converter (`ants-img`)** | `imgconv` (`:4050`, `img-network` internal) | 100% stateless, read-only FS, no volumes, no secrets | **Scale horizontally now** via DNS round-robin or internal LB (`docker-compose.scale.yml`). |
| **Dedicated Game Server (`ants-server`)** | `ants_server` (`:4002` WS/HTTP, `:4010` control, `:4020` replays, `:4030`–`:4032` admin/test/counts) | Single-threaded network/I/O event loop + multi-threaded per-room lock-step simulation worker pool (`--sim-threads`), in-memory rooms (`RoomManager`), live spectating (`LiveBoard`), exclusive `flock` on `/results/restart/.lock`, local `/results/replays`, local SQLite `ants.db` | **Scales vertically across CPU cores via `--sim-threads`** (default auto) and horizontally across shards via `/ws/<shard>`, `ANTS_SERVER_SHARDS`, and zero-drop rolling drain (`POST /drain`, `SIGUSR2`). |
| **Chat Hub (`ants-hub`)** | Python `asyncio` (`:4040`) | Persistent data supports external MariaDB (`ANTS_DB_HOST`); in-memory WebSocket fan-out, presence, rate-limit buckets, transient OAuth/desktop login state, chat image uploads on `/images` | **Single vertical replica today** (handles thousands of concurrent sockets with MariaDB); Phase 3 adds Redis pub/sub for multi-instance hubs. |

## Health and Readiness Endpoints

All four services expose non-blocking HTTP probes designed for Docker `HEALTHCHECK`, Kubernetes `livenessProbe` / `readinessProbe`, AWS ALB target groups, HAProxy, and Traefik:

| Service | Endpoint | Method | Healthy Response | Unhealthy / Not Ready | Notes |
|---|---|---|---|---|---|
| **Nginx (`ants-beta`)** | `/healthz` (`:80`) | `GET` | `200` `{"ok":true}` | Non-200 / timeout | `access_log off`. Used by `Dockerfile` `HEALTHCHECK`. |
| **Game Server (`ants-server`)** | `/healthz` (`:4002`) | `GET` | `200` `{"ok":true}` | Non-200 / timeout | Unauthenticated event-loop liveness probe (stays `200` while draining; non-GET returns `405`). `Dockerfile.server` `HEALTHCHECK` probes TCP `:4001` and HTTP `GET /healthz` on `:4002`. |
| **Game Server (`ants-server`)** | `/readyz` (`:4002`) | `GET` | `200` `{"ok":true,"restoring":0,"draining":false}` | `503` `{"ok":false,"restoring":<N>,"draining":<bool>}` | Returns `503` while restoring restart records (`restoring > 0`) or while draining (`draining: true`); non-GET returns `405`. |
| **Chat Hub (`ants-hub`)** | `/hub/healthz` (`:4040`) | `GET` | `200` `{"ok":true}` | Non-200 / timeout | Ultra-fast memory-only liveness check. Uses 2 reserved saturation slots (`pending_health_reserve`) for loopback and configured `ANTS_HUB_TRUSTED_PROXIES` (untrusted peers and `ants-img` are denied). |
| **Chat Hub (`ants-hub`)** | `/hub/healthz?deep=1` (`:4040`) | `GET` | `200` `{"ok":true,"db":true}` | `503` `{"ok":false,"db":false}` | Runs a bounded O(1) database probe (2 s timeout off the event loop) without leaking exception text, hostnames, or credentials. `python -m hub.health --deep` (or `ANTS_HUB_HEALTH_DEEP=1`) checks this probe. |
| **Image Converter (`ants-img`)** | `/health` (`:4050`) | `GET` | `200` `{"ok":true}` | Non-200 / timeout | Served by `ThreadingHTTPServer`, bypassing the conversion semaphores so `/health` responds immediately even during a 10 s image conversion. Excess concurrent conversions return `503 {"error":"busy"}` with `Retry-After: 1`. Clean `SIGTERM`/`SIGINT` exits `0`. |

## Vertical Scaling: Multi-Threaded Room Simulation (`--sim-threads`)

Before adding extra server shards, each `ants_server` instance automatically scales its CPU-bound match simulation and bot AI across multiple CPU cores using an in-process worker thread pool (`--sim-threads N`):

- **Default (`--sim-threads 0`, auto):** Resolves to `max(1, min(8, hardware_concurrency - 1))` (or `1` on a 1-vCPU host), leaving headroom for the OS and sidecar services while utilizing remaining cores for active matches.
- **Single-threaded (`--sim-threads 1`):** Runs all rooms inline on the main loop with zero background threads or synchronization overhead (ideal for deterministic profiling, debugging, or 1-vCPU hosts).
- **Explicit tuning (`--sim-threads 2..64`):** Spawns `N - 1` background worker threads; the main event-loop thread participates as the `N`th worker during the simulation barrier so total active threads never exceed `N`.
- **Thread safety and 100% deterministic lockstep parity:** Every room update is split into three phases inside `RoomManager::update()`:
  1. **Prepare (main thread):** Socket/WebSocket polling, lobby events, match starts, turn sealing, restart-record writes, and abandoned-room evictions.
  2. **Simulate (worker pool):** Pure CPU per-room `LockstepRunner` / `SimulationEngine` ticks, `BotController` AI decisions, and in-memory `Recorder` appends — each room mutates only its own engine and controllers with zero shared mutable state between rooms, dynamically balanced via an atomic work-stealing index.
  3. **Finish (main thread):** Deferred `LiveBoard` score publishing, client hash judging, restart-record `fsync`, replay finalization, SQLite history updates, and room expiration.
- **Clean shutdown:** Worker threads are cleanly joined in `SimThreadPool::~SimThreadPool()` on `SIGTERM`, `SIGINT`, `SIGUSR2`, and `POST /drain` with no detached threads.

## Graceful Drain for `ants_server`

For zero-drop rolling deployments under Kubernetes (`preStop`), ECS, systemd, or Docker Compose, put `ants_server` into drain mode before stopping it:

- **Authenticated Control Door (`:4010`):** Send `POST /drain` (empty body or `{}`) with the same `Authorization: Bearer <secret>` header used by other control endpoints (see [The control interface](SERVER.md#the-control-interface)). Idempotent; returns `200` `{"ok":true,"draining":true,"matches":<N>,"restoring":<M>}`.
- **Signal (`SIGUSR2`):** Send `SIGUSR2` to the `ants_server` process (handled via an async-signal-safe flag on the next event-loop pass).

While draining:

1. `GET /readyz` immediately returns `503` with `"draining":true` so load balancers stop routing new traffic (while `GET /healthz` stays `200`).
2. New room creations (control `503`, public/lobby rooms) and new/scheduled bot matches are rejected or paused, while existing lobbies, active matches, player rejoins, restoring records, and rematch lobbies continue undisturbed.
3. Once active matches and restoring rooms both reach `0` (waiting lobbies without an active match do not block shutdown, matching `GET /busy`), the server flushes state and exits cleanly with status `0`.
4. If a container runtime sends `SIGTERM` before drain finishes, `ants_server` still flushes durable restart records (`/results/restart/`) within `stop_grace_period: 15s` so the replacement instance restores running matches.

## External Load Balancer and Reverse Proxy Setup

### Trusted Proxies and Real Client IP

By default, `docker/nginx.conf` loads `docker/trusted-proxies.conf`, which trusts RFC 1918 and loopback ranges (`127.0.0.0/8`, `10.0.0.0/8`, `172.16.0.0/12`, `192.168.0.0/16`, `::1`, `fc00::/7`) via `X-Forwarded-For` (`real_ip_recursive on`). Ready-to-use presets are included in `docker/`:

- `docker/trusted-proxies-cloudflare.conf`: Cloudflare edge IP ranges + private proxy networks (documents `CF-Connecting-IP` vs. `X-Forwarded-For` behavior; keep edge origin-authenticated so untrusted clients cannot spoof headers).
- `docker/trusted-proxies-alb.conf`: AWS ALB / VPC private CIDR ranges.
- `docker/trusted-proxies-k8s.conf`: Kubernetes Ingress / Pod and Service CIDR ranges.

Mount a customized file (using an absolute host path) via `ANTS_TRUSTED_PROXIES_FILE=/abs/path/to/proxies.conf`. Because `ants-server` and `ants-hub` receive the resolved client IP from Nginx in `X-Client-Address`, also keep `ANTS_TRUSTED_PROXIES` (and optionally `ANTS_HUB_TRUSTED_PROXIES`) restricted to the network(s) where `ants-beta` connects from.

### Configurable DNS Resolver and Upstream Hosts

In Kubernetes, ECS, Nomad, or custom networks where Docker's `127.0.0.11` DNS resolver or default Compose service names differ, set optional environment variables on `ants-beta`:

| Variable | Default | Purpose |
|---|---|---|
| `ANTS_DNS_RESOLVER` | `127.0.0.11` | DNS resolver IP/host (with optional `:port`, `1`–`65535`) used by Nginx for dynamic upstream resolution (for example, `kube-dns.kube-system.svc.cluster.local` or VPC DNS `169.254.169.253`). |
| `ANTS_SERVER_HOST` | `ants-server` | Hostname or IP (no port) for `ants_server` ports (`4002`, `4020`, `4030`–`4032`). |
| `ANTS_HUB_HOST` | `ants-hub` | Hostname or IP (no port) for the chat hub (`4040`). |
| `ANTS_ASSET_ORIGIN` | *(empty — same-origin)* | Optional dedicated CDN/asset origin (strict `http(s)://host[:port]`, e.g., `https://assets.playants.org`) for content-hashed `/assets/<sha8>/index.{data,wasm,js}` game downloads. When unset, assets load from the same origin with zero behavior change. |
| `ANTS_ASSET_ALLOW_ORIGIN` | *(empty)* | Optional extra site origin (`http(s)://host[:port]`) allowlisted for hashed-asset `Access-Control-Allow-Origin` when self-hosting on a custom domain behind a dedicated asset host. |

Values are strictly validated in `docker/web-log.sh` against a safe hostname/IP/origin allowlist before starting Nginx (invalid values fail closed with exit status `1`). When non-default overrides are set, `docker/web-log.sh` renders the runtime configuration (and stamped game HTML when `ANTS_ASSET_ORIGIN` is set) under `/tmp/ants-nginx`, keeping `read_only: true` containers intact.

### Content-Hashed Immutable Game Assets & Optional CDN Origin

During Docker and `build_web.sh` builds, `tools/hash_game_assets.py` computes an independent 8-character SHA-256 prefix for each heavy WebAssembly payload file and exposes hardlinked copies alongside `/index.*`:

- `/assets/<data_sha8>/index.data` (and pre-compressed `.gz`)
- `/assets/<wasm_sha8>/index.wasm` (and pre-compressed `.gz`)
- `/assets/<js_sha8>/index.js` (and pre-compressed `.gz`)

Because `index.data`, `index.wasm`, and `index.js` are hashed independently, C++-only deploys do not bust browser or CDN caches for the 24+ MB `index.data` bundle, while `/play` (`index.html` / `play.html`) remains unhashed with `Cache-Control: no-cache, must-revalidate`.

`docker/nginx.conf` serves `/assets/<sha8>/index.{data,wasm,js}` with:

- `Cache-Control: public, max-age=31536000, immutable` (200 responses only — 404s are never cached immutably)
- `Cross-Origin-Resource-Policy: cross-origin` (required when `/play` runs under `Cross-Origin-Embedder-Policy: require-corp`)
- Exact allowlisted `Access-Control-Allow-Origin` + `Vary: Origin` (no credentials)
- Pre-compressed `gzip_static on` copies and explicit MIME types (`application/octet-stream`, `application/wasm`, `application/javascript`)

To offload game downloads to a CDN/asset host (such as `https://assets.playants.org` fronting the same Nginx origin or an object-storage mirror), set `ANTS_ASSET_ORIGIN=https://assets.playants.org` on the `ants` web container. `docker/web-log.sh` automatically pins that exact origin into the game page's CSP (`script-src`, `connect-src`, `img-src`) and stamps `data-asset-origin` into the runtime-served game HTML.

### WebSocket and Proxy Settings

Configure external load balancers (CDN, cloud L7 ALB, HAProxy, Traefik, Kubernetes Ingress) with:

- **Idle timeout >= 3600 seconds** on `/ws`, `/ws/*`, and `/hub/ws` (matches `docker/nginx.conf` 3600 s WebSocket proxy timeouts so long matches and lobby sessions are not dropped).
- **HTTP/1.1 WebSocket upgrade** (`Upgrade` and `Connection` headers preserved).
- **TLS termination at the edge** with `X-Forwarded-For` appended by the LB and stripped from untrusted external hops; set `ANTS_WEB_BIND_PREFIX=""` only when `ants-beta` must listen on a non-loopback host interface behind a firewall/security group.
- **No caching of dynamic APIs or mutable HTML without revalidation:** HTML pages and unhashed `/index.*` send `Cache-Control: no-cache, must-revalidate` with ETags; `/assets/<sha8>/index.{data,wasm,js}` are immutable (`max-age=31536000, immutable`), and `/maps/previews/*`, `/maps/previews_3d/*`, and `/front/*` are safe to cache at a CDN.

## Scaling Stateless Tiers with Docker Compose

Use `docker-compose.scale.yml` layered over `docker-compose.stack.yml` to remove fixed `container_name` and host port collisions on `ants-beta` and `ants-img`:

```bash
docker compose -f docker-compose.stack.yml -f docker-compose.scale.yml \
  up -d --build --scale ants-beta=2 --scale ants-img=2
```

- Point your external load balancer at the `ants-beta` replicas on port `80` (with `/healthz` health checks).
- `ants-hub` reaches scaled `ants-img` replicas over `img-network` via Docker DNS round-robin (`ANTS_HUB_IMAGE_CONVERTER_URL=http://ants-img:4050`).
- Keep `ants-server` and `ants-hub` at `1` replica until Phase 2 / Phase 3 sharding is deployed.

## Shard-Routable WebSocket Paths (`/ws/<shard>`)

To prepare clients and edge proxies for multi-shard game servers without breaking existing deployments:

- `docker/nginx.conf` routes both exact `/ws` and single-segment `/ws/<shard>` matching `^/ws/[a-z0-9_-]{1,32}$` with identical `Origin`, `X-Client-Address`, `limit_conn`, and WebSocket timeout rules. Nested slashes, uppercase letters, and path-traversal attempts (such as `/ws/a/b` or `/ws/../...`) still return `404`.
- The browser client (`web/`), native C++ client, and desktop app (`electron-client/`) all accept `/ws` and `/ws/<shard>` on the pinned game origin while keeping `/hub/ws` strict and preserving origin pinning, CSP, and `__Host-` cookie scoping.

## Elastic Multi-Server Sharding (Phase 2A: Shard Directory & Drain-Aware Routing)

For high-traffic spikes such as a Steam launch, you can run multiple `ants_server` shards (`s1`, `s2`, ..., `sN`) behind a single `ants-hub` using its built-in **Shard Directory & Aggregator** (`hub/shards.py`). When `ANTS_SERVER_SHARDS` is unset, `ants-hub` defaults cleanly to single-shard `ants-server` (`ws_path: "/ws"`) with zero configuration changes.

### Hub Configuration

| Variable | Default | Purpose |
|---|---|---|
| `ANTS_SERVER_SHARDS` | *(unset — single-shard `ants-server`)* | Comma-separated `id=host[:ws_port[:replay_port]]` entries (up to 64 shards; `id` matches `^[a-z0-9_-]{1,32}$`; default ports `4002` and `4020`), e.g. `s1=ants-server-1,s2=ants-server-2,s3=ants-server-3`. Set on `ants-hub` for aggregation/placement and optionally on `ants` (Nginx) so `docker/web-log.sh` routes `/ws/<shard>` directly to each shard's host/port. |
| `ANTS_SERVER_SHARDS_POLL_SECONDS` | `2.0` | Poll interval in seconds (`0.5`–`60.0`) for `/readyz`, `/busy`, `/stats`, `/lobbies`, and `/live` across configured shards. |

### Shard Directory Endpoints (`ants-hub` & Nginx Edge)

| Endpoint | Method | Response | Purpose |
|---|---|---|---|
| `/hub/shards` | `GET` | `200` JSON snapshot | Per-shard `id`, `ws_path`, `reachable`, `ready`, `draining`, `restoring`, `matches`, `players`, `lobbies`, `live`, and `drain_safe` (`true` when draining with `matches == 0` and `restoring == 0`). Never exposes internal hostnames or ports. |
| `/hub/shards/assign` | `GET` | `200` `{"shard":"s2","ws_path":"/ws/s2",...}` or `503` `{"error":"no_ready_shard"}` | Picks the least-loaded **ready** shard (`matches`, then `players`, then open lobbies, rotating ties across equal-load shards). Skips any shard whose `/readyz` returns `503` (draining or restoring) or is unreachable/stale. Automatically queried by both Desktop and Web lobby clients when hosting a new room. |
| `/hub/shards/lobbies` | `GET` | `200` `{"format":1,"lobbies":[...],"count":N}` | Merges public lobbies (first) and private lobbies (after) across all reachable shards—including draining shards so existing waiting lobbies stay joinable—tagging each row with `shard` and `ws_path`. |
| `/hub/shards/live` | `GET` | `200` `{"count":N,"live":[...],"sim_rules":R}` | Merges active live matches across all reachable shards (including draining shards so spectators stay connected), tagging each row with `shard`, `ws_path`, `raw_id`, shard-prefixed `id` (`<shard>/<raw_id>`), and `live_path` (`/hub/shards/live/<shard>/<raw_id>`). |
| `/hub/shards/live/<shard>/<id>` | `GET` | `200` `application/octet-stream` (+ `X-Ants-Live`) or `404` | Proxies the live `.antsrep` snapshot directly from `<shard>`'s replay port (`:4020`) with strict shard/ID validation so spectators can watch matches running on any shard. |
| `/hub/shards/busy` | `GET` | `200` `{"matches":M,"players":P,"ready_shards":R,"draining_shards":D,...}` | Aggregated active match/player totals and shard readiness counts. |
| `/hub/shards/stats` | `GET` | `200` JSON totals | Aggregated numeric `/stats` counters across all fresh reachable shards alongside readiness totals. |
| `/hub/admin/api/shards` | `GET` (Admin) | `200` JSON snapshot | Authenticated admin view of the live shard directory (same-origin + admin gate). |
| `/hub/admin/api/shardadd` | `POST` (Admin) | `200` `{"ok":true,"shard":"s2","ws_path":"/ws/s2","created":true}` | Dynamically adds or updates a shard (`{"spec":"s2=10.10.0.12:4002:4020"}`) without restarting `ants-hub` or disconnecting chat users; recorded in the admin modlog. |
| `/hub/admin/api/shardremove` | `POST` (Admin) | `200` `{"ok":true,"shard":"s2"}` or `409` `{"error":"shard_busy"}` | Dynamically removes a drained shard (`{"id":"s2"}`); refuses removal with `409 shard_busy` while active matches or restoring rooms remain unless `"force": true` is explicitly passed. |

### Steam-Launch Scale-Up Runbook

1. **Provision extra `ants_server` shards (`s2`, `s3`, ...):** Give each shard its own isolated `/results/restart` volume so instances never contend on `/results/restart/.lock`.
2. **Route `/ws/s<k>` at the edge load balancer / reverse proxy:** Map `/ws/s1` -> `ants-server-1:4002`, `/ws/s2` -> `ants-server-2:4002`, etc. (preserving the same `Origin`, `X-Client-Address`, and 3600 s WebSocket timeout rules as `/ws`).
3. **Enable multi-shard aggregation on `ants-hub`:** Set `ANTS_SERVER_SHARDS=s1=ants-server-1,s2=ants-server-2,s3=ants-server-3` (and optional `ANTS_SERVER_SHARDS_POLL_SECONDS=2.0`).
4. **Verify readiness:** Query `GET /hub/shards` on `ants-hub` and confirm all shards show `"ready": true` and `"ready_count"` matches your shard count.

### Zero-Drop Scale-Down Runbook

When launch traffic subsides and you want to turn off extra shards without interrupting a single active game:

1. **Drain the extra shard:** Send `POST /drain` on the shard's authenticated control port (`:4010`) with `Authorization: Bearer <secret>` (or send `SIGUSR2` to `ants_server`).
   ```bash
   curl -fsS -X POST -H "Authorization: Bearer $ANTS_CONTROL_SECRET" http://ants-server-3:4010/drain
   ```
2. **Automatic placement exclusion:** Within one poll interval (`2s` default), `ants-server-3` returns `503` on `/readyz` (`"draining": true`). `GET /hub/shards/assign` immediately stops placing new rooms on `s3`, while existing lobbies and ongoing matches on `s3` continue undisturbed and remain visible in `/hub/shards/lobbies` and `/hub/shards/live`.
3. **Wait for `matches == 0`:** Watch `GET /hub/shards` until `s3` reports `"drain_safe": true` (`"draining": true, "matches": 0, "restoring": 0`), or let `ants_server` exit cleanly with status `0` on its own.
4. **Remove and power off:** Stop the extra container/VM and remove `s3` from `ANTS_SERVER_SHARDS` (or unset `ANTS_SERVER_SHARDS` entirely when scaling all the way back down to a single `ants-server`).

## Roadmap: Multi-Node Game Servers and Hub

### Phase 2 — Horizontal `ants_server` Sharding and Shared Storage

Keep one vertical `ants-hub` backed by external MariaDB and scale CPU-bound `ants_server` across shards `ants-server-1..N`:

1. **Isolated Restart Volumes:** Each shard mounts its own `/results/restart` PVC/volume so instances never contend on the exclusive `/results/restart/.lock` file lock.
2. **Dynamic Shard Directory, Edge & Client Routing (Implemented — Phase 2A/2B):** `hub/shards.py` polls `/readyz`, `/busy`, `/stats`, `/lobbies`, and `/live` across configured or dynamically registered shards, merges lobbies/live/stats views, proxies `/hub/shards/live/<shard>/<id>` snapshots, exposes `/hub/shards*` through `docker/nginx.conf` (with optional `ANTS_SERVER_SHARDS` `/ws/<shard>` map rendering in `docker/web-log.sh`), supports zero-restart admin registration/removal (`/hub/admin/api/shardadd`, `shardremove`), and routes Desktop + Web clients via `/hub/shards/assign` and per-room `ws_path`.
3. **Shared Replay / Map Archive Sync (`tools/sync_replays_s3.py` — Phase 2B):** Pure-stdlib AWS SigV4 CLI (`push`, `pull`, `--dry-run`, `--drain-wait`) archives `.antsrep` replays and `.lvl` maps across shards and before powering down drained workers to any S3-compatible object store (S3, R2, MinIO).
4. **Shared MariaDB for Game Data (Follow-up):** Wire a C++ MariaDB store in `ants_server` reusing the existing `server` schema v12 InnoDB DDL in `hub/store/mariadb_ddl.py` for match history, replay play/like counts, map submissions, admin audit logs, atomic site stats, and leader-leased bot schedules (or pin scheduled bot matches to a single shard).

### Phase 3 — Multi-Instance `ants-hub` via Redis

Only required once a single `ants-hub` process approaches vertical WebSocket or CPU limits:

1. **Shared Identity Salt:** Store and periodically rotate `Chat.salt` in MariaDB `secrets` rather than per-process random bytes so opaque account keys (`k`) and handles (`h`) stay identical across replicas.
2. **Shared Transient Auth/Like State:** Move Discord OAuth states, desktop sign-in codes/confirmations/polls, and pending replay-like tokens from process memory into Redis or MariaDB with TTLs so HTTP endpoints require no sticky sessions.
3. **Redis Pub/Sub, Presence, Rate Limits, and Leader Leases:**
   - Fan out real-time hub events (`chat:line`, `chat:del`, `chat:room_colors`, DMs, alerts, `you` frames, login revocations, and Map Maker AI relay RPC) over Redis pub/sub.
   - Store cross-replica presence heartbeats and atomic Lua token-bucket / per-address rate limiters in Redis.
   - Coordinate periodic background jobs (Discord role/avatar polling, DB pruning, image sweeps, and analytics rollovers) via single-leader Redis leases.

## Multi-Server Scale-Up & Scale-Down Playbook

If you host Ants on a VPS/cloud provider with an existing **MariaDB** database (managed or self-hosted MariaDB) and want to burst from **1 server** to **2–3+ servers** for a high-load launch—then drain and power off the extra servers cleanly once traffic subsides—use `docker-compose.stack.yml` on **Server 1** and `docker-compose.worker.yml` on **Server 2 / Server 3**.

### Architecture at a Glance

| Node | Compose File | Services Running | State & Database |
|---|---|---|---|
| **Server 1 (Primary)** | `docker-compose.stack.yml` | `ants` (web), `ants-server` (shard `s1`), `ants-hub` (single hub), `ants-img` | External MariaDB (`ANTS_DB_HOST`: `hub` v4 + `analytics` v1 schemas from `hub/store/mariadb_ddl.py`), local `ants-server-results`, `ants-hub-images`. |
| **Server 2, Server 3 (Compute Workers)** | `docker-compose.worker.yml` | `ants-server` (shard `s2`, `s3`), optional `ants` (`--profile web`), optional `ants-img` (`--profile img`), **NO `ants-hub`** | Isolated local `ants-worker-results` per host (never shared); optional `ANTS_DB_*` matching Server 1; `ants` points `/hub/*` and `/hub/ws` at Server 1 via `ANTS_HUB_HOST`. |

> **Network prerequisite:** Attach Server 1, Server 2, and Server 3 to a **Private LAN / VPC** (e.g. `10.10.0.0/24`, with Server 1 at `10.10.0.11`, Server 2 at `10.10.0.12`, Server 3 at `10.10.0.13`) and restrict ports `4002`, `4010`, `4020`, `4040`, and `4050` strictly to the Private LAN in your cloud firewall. Never expose `ants-server` or `ants-img` ports on a public IP.

### 1. Edge Application Load Balancer (ALB) Setup

Create a **Layer-7 Application Load Balancer** (HTTP/HTTPS) in front of your Private LAN nodes:

1. **TLS & WebSocket Timeouts:**
   - Terminate TLS (`:443`) at the cloud ALB and forward HTTP/1.1 to your servers over the Private LAN.
   - Set the ALB **client/target idle timeout to `3600` seconds** (or the highest value supported by your plan) so `/ws`, `/ws/<shard>`, and `/hub/ws` connections do not disconnect during long matches.
   - Ensure `Upgrade` and `Connection` headers are preserved for WebSocket handshakes and `X-Forwarded-For` is appended by the ALB.
2. **Forwarding Rules (Path-Based Routing):**
   - `/ws/s1` -> Server 1 (`10.10.0.11:4002` or Server 1's `ants` web port)
   - `/ws/s2` -> Server 2 (`10.10.0.12:4002` or Server 2's `ants` web port)
   - `/ws/s3` -> Server 3 (`10.10.0.13:4002` or Server 3's `ants` web port)
   - `/hub/*` and `/hub/ws` -> Server 1 (`ants` web port, which proxies to local `ants-hub:4040`; or any worker running `--profile web` with `ANTS_HUB_HOST=10.10.0.11`)
   - `/hub/img/*` -> Server 1 (`ants` web port, unless you mount `ants-hub-images` read-only on workers)
   - Default (`/` and static assets) -> Target group containing all healthy `ants` web nodes (`10.10.0.11:19980`, `10.10.0.12:19980`, `10.10.0.13:19980`).
3. **Health Checks — TCP vs. HTTP `/healthz` vs. `/readyz`:**
   - **Prefer HTTP `GET /healthz` (`200 {"ok":true}`) for web/edge target groups (`ants` on `:19980`):** Unlike a bare TCP check—which only confirms the kernel accepted a socket and misses a hung process—`/healthz` is unlogged, non-blocking, and proves Nginx is actively serving HTTP responses.
   - **Use HTTP `GET /readyz` (`200` ready / `503` draining or restoring) for game shard target groups (`ants-server` on `:4002`):** When you trigger `POST /drain`, `/readyz` immediately flips to `503` while `/healthz` remains `200`, so the ALB stops sending new connections to the draining shard without killing active matches.
   - **When to use TCP checks:** Only if you use an L4 Network Load Balancer (NLB) where HTTP probes are unavailable; otherwise always use HTTP `/healthz` (edge) and `/readyz` (shards).
4. **Real Client IP (`ANTS_TRUSTED_PROXIES_FILE`):**
   - On every host running `ants`, copy `docker/trusted-proxies-alb.conf` to an **absolute host path** (for example `/etc/ants/trusted-proxies-alb.conf`) and narrow `set_real_ip_from` to your exact ALB / Private LAN CIDR (e.g. `10.10.0.0/24`) plus Docker's bridge range (`172.16.0.0/12`):
     ```nginx
     set_real_ip_from 127.0.0.0/8;
     set_real_ip_from 10.10.0.0/24;
     set_real_ip_from 172.16.0.0/12;
     real_ip_header X-Forwarded-For;
     real_ip_recursive on;
     ```
   - Set `ANTS_TRUSTED_PROXIES_FILE=/etc/ants/trusted-proxies-alb.conf` in `.env`. The path **must be an existing file** on the host (Docker creates a directory if the file is missing, causing Nginx to fail on startup) and **replaces** the image's default list.
   - Set `ANTS_TRUSTED_PROXIES=10.10.0.0/24,172.16.0.0/12` on `ants-server` (and `ANTS_HUB_TRUSTED_PROXIES` on Server 1's `ants-hub`) so `X-Client-Address` is trusted only from your Private LAN and local Docker network.

### 2. Scale-Up: 1-Command Spin-Up for Server 2 / Server 3

On a fresh worker VPS (Docker Engine + Compose v2 installed, attached to the Private LAN at `10.10.0.12`):

1. **Create `.env` beside `docker-compose.worker.yml`:**
   ```dotenv
   # Shard identity & Private LAN binding (never bind to a public IP)
   ANTS_SHARD_NAME=ants-server-s2
   ANTS_WORKER_BIND_PREFIX=10.10.0.12:
   ANTS_SERVER_SECRET=<same-or-per-shard-random-secret>
   ANTS_ADMIN_GATE_SECRET=<same-32+-char-secret-as-server-1>
   ANTS_TRUSTED_PROXIES=10.10.0.0/24,172.16.0.0/12
   ANTS_BOT_MATCH_EVERY_MIN=0

   # Required only when using `--profile web` (ants Nginx edge on this worker)
   ANTS_HUB_HOST=10.10.0.11
   ANTS_WEB_BIND_PREFIX=10.10.0.12:
   ANTS_PORT=19980
   ANTS_TRUSTED_PROXIES_FILE=/etc/ants/trusted-proxies-alb.conf

   # Optional: shared external MariaDB coordinates (matching Server 1)
   ANTS_DB_HOST=<your-mariadb-host>
   ANTS_DB_PORT=3306
   ANTS_DB_USER=<ants-db-user>
   ANTS_DB_PASSWORD=<ants-db-password>
   ANTS_DB_SERVER=<ants-server-schema>
   ```
2. **Start the worker in one command:**
   - **Compute-only game shard** (Server 1 or ALB routes `/ws/s2` directly to `10.10.0.12:4002`):
     ```bash
     docker compose -f docker-compose.worker.yml up -d --build
     ```
   - **Game shard + web edge** (recommended behind an edge ALB so static/WASM downloads also scale):
     ```bash
     docker compose -f docker-compose.worker.yml --profile web up -d --build
     ```
   - **Game shard + web edge + offloaded image converter:**
     ```bash
     docker compose -f docker-compose.worker.yml --profile web --profile img up -d --build
     ```
3. **Register the new shard on Server 1 & Edge ALB:**
   - On Server 1 (`docker-compose.stack.yml`), update `ANTS_SERVER_SHARDS` (Phase 2A) to include the new worker, e.g. `ANTS_SERVER_SHARDS=s1=ants-server,s2=10.10.0.12`, and add `10.10.0.12` to the ALB target group / `/ws/s2` rule.
   - Verify probes from Server 1 over the Private LAN:
     ```bash
     curl -fsS http://10.10.0.12:4002/readyz
     # -> {"ok":true,"restoring":0,"draining":false}
     curl -fsS http://10.10.0.12:19980/healthz   # if --profile web is enabled
     # -> {"ok":true}
     ```

### 3. Scale-Down: Zero-Drop `POST /drain` & Power-Off

When the launch spike ends and you want to return to 1 server without dropping a single live match:

1. **Drain the worker shard** via its authenticated control door (`:4010`) from Server 1 or the worker host:
   ```bash
   curl -fsS -X POST \
     -H "Authorization: Bearer $ANTS_SERVER_SECRET" \
     http://10.10.0.12:4010/drain
   # -> {"ok":true,"draining":true,"matches":3,"restoring":0}
   ```
   *(Alternatively, send `SIGUSR2` directly on the worker host: `docker kill -s USR2 ants-server-s2`.)*
2. **Verify new traffic stops immediately:** `GET http://10.10.0.12:4002/readyz` immediately returns `503` (`"draining":true`). Both Server 1's shard directory (`/hub/shards/assign`) and any ALB `/readyz` target group stop placing new rooms on Server 2, while ongoing matches and player rejoins finish normally.
3. **Wait for active matches to reach zero:** Re-run `POST /drain` (it is idempotent) or check `GET /hub/shards` until `"matches": 0` and `"restoring": 0` (at which point `ants_server` flushes state and exits cleanly with status `0`).
4. **Archive replays (if using local replay storage) and tear down:**
   - Sync `/results/replays/*.antsrep` from Server 2 to S3-compatible Object Storage or Server 1 (see below).
   - Remove `10.10.0.12` from the edge ALB and `s2` from Server 1's `ANTS_SERVER_SHARDS`.
   - Stop the worker stack and power off the worker VPS:
     ```bash
     docker compose -f docker-compose.worker.yml --profile web --profile img down
     ```

### 4. Shared Storage Options (Replays, Maps, Chat Images & DB)

| Data Type | Mount / Location | Multi-Server Strategy |
|---|---|---|
| **Restart Records** | `/results/restart/` (`ants-worker-results`) | **NEVER share across hosts.** `ants_server` holds an exclusive `flock` on `/results/restart/.lock`. Keep a dedicated local volume on each server. |
| **Database (Hub, Analytics & Server DDL)** | External MariaDB (`ANTS_DB_HOST`) | Use a shared external **MariaDB** instance. `ants-hub` uses `hub` (v4) and `analytics` (v1) schemas today; `hub/store/mariadb_ddl.py` already defines the 17-table `server` (v12) InnoDB schema so future shared match history, replay counts, and map submissions reuse the exact same MariaDB server. |
| **Maps (`.lvl`)** | `/maps:ro` (`ANTS_MAPS_DIR`) | The 6 official maps and community maps are baked into `Dockerfile.server`. For extra operator maps, sync read-only from Server 1 (`rsync` / Git / S3-compatible storage) or mount a shared **Network File Storage (NFS)** export read-only (`:ro`). |
| **Match Replays (`.antsrep`)** | `/results/replays/` | Each shard writes replays locally while running. For multi-server retention: (1) sync completed `.antsrep` files to **S3-compatible Object Storage** (such as R2, S3, or MinIO) via a lightweight systemd timer/cron and before powering down a drained worker, (2) archive into the dedicated History Service ([The history service](HISTORY_SERVICE.md)), or (3) `rsync` `.antsrep` files back to Server 1 after drain completes. |
| **Chat Images (`/hub/img/*`)** | `/srv/hub-img:ro` (`ANTS_HUB_IMAGES_DIR`) | Written only by Server 1's `ants-hub`. Simplest setup: route `/hub/img/*` directly to Server 1 on the edge ALB (zero shared filesystem required). Alternatively, export Server 1's `ants-hub-images` volume over **NFS** read-only to worker `ants` containers. |
