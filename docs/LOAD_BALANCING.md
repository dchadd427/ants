# Load Balancing and Scaling

This guide explains how to place an external load balancer, CDN, or reverse proxy in front of the self-hosted **Ants** Docker stack, which tiers scale horizontally today, how health/readiness probes and graceful draining work, and the phased roadmap for multi-shard game servers and multi-instance chat hubs.

See [Self-hosting with Docker](BUILD_AND_RUN_DOCKER.md), [The dedicated server](SERVER.md), [The chat hub](HUB.md), and [Images in the chat](HUB_IMAGES.md) for single-host deployment details.

## Architecture Tiers: Stateless vs. Stateful

The stack in `docker-compose.stack.yml` splits into four services with distinct scaling properties:

| Service | Container / Port | State | Horizontal Scaling Status |
|---|---|---|---|
| **Web / Edge (`ants-beta`)** | Nginx (`:80`) | Stateless static assets, WASM bundle, map library pages, reverse proxy (local `limit_req`/`proxy_cache` zones; reads chat images from `ants-hub-images`) | **Scale horizontally now** behind an external L7 load balancer or CDN (`docker-compose.scale.yml`). |
| **Image Converter (`ants-img`)** | `imgconv` (`:4050`, `img-network` internal) | 100% stateless, read-only FS, no volumes, no secrets | **Scale horizontally now** via DNS round-robin or internal LB (`docker-compose.scale.yml`). |
| **Dedicated Game Server (`ants-server`)** | `ants_server` (`:4002` WS/HTTP, `:4010` control, `:4020` replays, `:4030`–`:4032` admin/test/counts) | Single-threaded lock-step simulation, in-memory rooms (`RoomManager`), live spectating (`LiveBoard`), exclusive `flock` on `/results/restart/.lock`, local `/results/replays`, local SQLite `ants.db` | **Single replica per shard today**; Phase 1 unlocks `/ws/<shard>` routing and zero-drop rolling drain (`POST /drain`, `SIGUSR2`). |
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

Values are strictly validated in `docker/web-log.sh` against a safe hostname/IP allowlist before starting Nginx (invalid values fail closed with exit status `1`). When non-default overrides are set, `docker/web-log.sh` renders the runtime configuration under `/tmp/ants-nginx`, keeping `read_only: true` containers intact.

### WebSocket and Proxy Settings

Configure external load balancers (Cloudflare, AWS ALB, HAProxy, Traefik, Kubernetes Ingress) with:

- **Idle timeout >= 3600 seconds** on `/ws`, `/ws/*`, and `/hub/ws` (matches `docker/nginx.conf` 3600 s WebSocket proxy timeouts so long matches and lobby sessions are not dropped).
- **HTTP/1.1 WebSocket upgrade** (`Upgrade` and `Connection` headers preserved).
- **TLS termination at the edge** with `X-Forwarded-For` appended by the LB and stripped from untrusted external hops; set `ANTS_WEB_BIND_PREFIX=""` only when `ants-beta` must listen on a non-loopback host interface behind a firewall/security group.
- **No caching of dynamic APIs or mutable HTML/WASM without revalidation:** static JS/CSS/WASM/HTML send `Cache-Control: no-cache, must-revalidate` with ETags; `/maps/previews/*`, `/maps/previews_3d/*`, and `/front/*` are safe to cache at a CDN.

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

## Roadmap: Multi-Node Game Servers and Hub

### Phase 2 — Horizontal `ants_server` Sharding and Shared Storage

Keep one vertical `ants-hub` backed by external MariaDB and scale CPU-bound `ants_server` across shards `ants-server-1..N`:

1. **Isolated Restart Volumes:** Each shard mounts its own `/results/restart` PVC/volume so instances never contend on the exclusive `/results/restart/.lock` file lock.
2. **Stateless Shard Directory / Aggregator:** A thin aggregator (inside `hub` or a dedicated edge service) polls `/lobbies`, `/live`, `/busy`, and `/stats` across all shards, merges public lobbies and live matches with shard metadata (`ws_path: "/ws/s<k>"` and shard-prefixed live IDs), and assigns newly hosted rooms to the least-loaded ready shard (`s<k>-room-<N>`). Clients connect to `/ws/s<k>` and `/live/s<k>/<id>` under the same origin.
3. **Shared MariaDB for Game Data:** Wire a C++ MariaDB store in `ants_server` reusing the existing `server` schema v12 InnoDB DDL in `hub/store/mariadb_ddl.py` for match history, replay play/like counts, map submissions, admin audit logs, atomic site stats, and leader-leased bot schedules (or pin scheduled bot matches to a single shard).
4. **Object Storage / Dedicated History Tier:** Move `.antsrep` replays, approved/test `.lvl` maps, map preview images, and `/hub/img/` chat images to S3-compatible object storage (S3, R2, or MinIO) or the dedicated history service ([The history service](HISTORY_SERVICE.md)), eliminating shared local volumes across `ants-beta` and `ants-server` replicas and unlocking CDN caching.

### Phase 3 — Multi-Instance `ants-hub` via Redis

Only required once a single `ants-hub` process approaches vertical WebSocket or CPU limits:

1. **Shared Identity Salt:** Store and periodically rotate `Chat.salt` in MariaDB `secrets` rather than per-process random bytes so opaque account keys (`k`) and handles (`h`) stay identical across replicas.
2. **Shared Transient Auth/Like State:** Move Discord OAuth states, desktop sign-in codes/confirmations/polls, and pending replay-like tokens from process memory into Redis or MariaDB with TTLs so HTTP endpoints require no sticky sessions.
3. **Redis Pub/Sub, Presence, Rate Limits, and Leader Leases:**
   - Fan out real-time hub events (`chat:line`, `chat:del`, `chat:room_colors`, DMs, alerts, `you` frames, login revocations, and Map Maker AI relay RPC) over Redis pub/sub.
   - Store cross-replica presence heartbeats and atomic Lua token-bucket / per-address rate limiters in Redis.
   - Coordinate periodic background jobs (Discord role/avatar polling, DB pruning, image sweeps, and analytics rollovers) via single-leader Redis leases.
