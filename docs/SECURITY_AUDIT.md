# Security Audit & Hardening Notes

## TL;DR

A full defensive red-team audit of the public attack surface (`docker/nginx.conf`, `hub/`, `src/ants_server/`, `src/ants_net/`, `src/ants_sim/`, `electron-client/`, and `tools/serve_web.py`) confirmed strong fail-closed controls across admin doors, game-server control APIs, WebSocket gameplay command authorization, the Map Maker AI relay, and packaged desktop builds, and closed four concrete hardening gaps plus three High CodeQL path-injection findings.

## Scope & Verified Controls

### 1. Admin & Moderation Doors (`docker/nginx.conf`, `hub/admindoor.py`, `hub/roles.py`, `hub/login.py`)

- **Fail-closed secrets:** `ANTS_ADMIN_GATE_SECRET` is rejected when unset, shorter than 32 chars, lower than 8 distinct chars, containing whitespace/non-printable bytes, or equal to the published sample key (`canary-gate-key-5d8f0c1e7a9b4263-q`) in both the hub (`hub/config.py`) and game server (`src/ants_server/admin_pass.cpp`, `like_pass.cpp`, `name_pass.cpp`). Unset `ANTS_HUB_OWNER` + unset `ANTS_HUB_DISCORD_BOT_TOKEN` denies all admin access (`403`).
- **Internal gates & session separation:** `/hub/admin/gate` and `/hub/likes/gate` are `internal;` in nginx, accept only `web` cookie sessions (`__Host-ants_hub`, `Secure; HttpOnly; SameSite=Strict`), never accept desktop Bearer tokens, and forward stripped headers (`proxy_pass_request_headers off`).
- **CSRF & origin enforcement:** Separate HMAC-SHA256 subkeys (`ants-admin-pass-v1`, `ants-admin-csrf-v1`, `ants-admin-csrf-server-v1`) verified with `hmac.compare_digest` / `ctl::constant_time_equal`, paired with `Sec-Fetch-Site: same-origin`, strict `Origin` matching, single-use pass nonces with replay cache, and fresh Discord role confirmation.
- **Trusted proxy handling:** `hub/server.py` honors `X-Client-Address` only from peers in `ANTS_TRUSTED_PROXIES` (explicitly excluding the image converter).

### 2. Game Server Control Door & WebSocket Command Security (`src/ants_server/`, `src/ants_net/`, `src/ants_sim/`, `src/ants_ctl/`)

- **Control door (`:4010`):** Bound to loopback (`127.0.0.1:4010` in `docker-compose.stack.yml`) by default, fails closed if `ANTS_SERVER_SECRET` / secret file is empty or invalid, and verifies `Authorization: Bearer <secret>` in constant time on all endpoints except `GET /healthz`.
- **WebSocket gameplay & lobby isolation:** `HostSession::handle_message` and `Sequencer::submit_checked` unconditionally overwrite `command.issuer` with the transport-bound seat, reject non-client system commands (`Drop`), strip foreign ant IDs via `vet_ants`, and `SimulationEngine::apply_command` re-checks `u->player_id == c.issuer`, roster membership, dropped seats, and bounds. Lobby leader mutations verify `seat == room_.leader` and `seating_hash`. Rejoin keys use 128-bit CSPRNG with constant-time comparison. `WsFrameParser` enforces RFC 6455 masking, payload caps before allocation, and strict UTF-8 close reasons.
- **Signed play passes:** `NameGate` verifies `ants-name-pass-v1` HMACs in constant time with bounded expiry.

### 3. Map Maker AI Relay & Desktop Client (`hub/aidoor.py`, `hub/airelay.py`, `electron-client/`)

- **AI Relay:** Scoped Bearer keys (`read` / `edit`), SHA-256 at rest, constant-time verification (`hmac.compare_digest`), no cookies on `/hub/ai/v1/call` or `/hub/ai/mcp`, no CORS headers, and armed tabs require `web` cookie + `Origin` + `Sec-Fetch-Site: same-origin`.
- **Desktop app (`electron-client/`):** `contextIsolation: true`, `nodeIntegration: false`, `sandbox: true`, authorized IPC sender checks on every `ipcMain.handle`, packaged builds strictly pinned to `https://play.playants.org` with loopback requests canceled and custom server URLs/binaries forbidden.

## Findings Fixed (Issue #62)

1. **`hub/login.py` (`same_origin`):** Guarded against empty `cfg.origin` so an empty `Origin:` header can never pass same-origin checks on misconfigured instances.
2. **`hub/aidoor.py` (`key_door`, `page`, `token`):**
   - Guarded `key_door` against accepting an empty `Origin:` header when `cfg.origin` is empty.
   - Awaited `hub.ensure_secret_async()` before deriving CSRF keys so MariaDB deployments never perform a synchronous secret lookup on the event loop.
3. **Submission & Test-Map Doors (`src/ants_server/upload_common.cpp`, `submissions_http.cpp`, `test_maps_http.cpp`, `main.cpp`):**
   - Wired `ANTS_TRUSTED_PROXIES` (`TrustedProxies`) into `client_identity(...)` for `SubmissionApi` (`:4011`) and `TestMapApi` (`:4012`), matching `WsListener` (`door_address`) so untrusted peers cannot spoof `X-Client-Address` to bypass per-address upload rate limits.
4. **Local Web Build Server (`tools/serve_web.py`, CodeQL #6, #7, #8):**
   - Excluded `:` from `MAP_FILE` (blocking Windows drive-relative paths such as `C:file.lvl`) and enforced canonical `os.path.realpath` + `os.path.commonpath` confinement for map and clean HTML lookups.

## CodeQL & Dependabot Triage

- **Fixed:** CodeQL `#6, #7, #8` (High `py/path-injection` in `tools/serve_web.py`).
- **False Positive / Dev-Only:**
  - CodeQL `#18` (`tools/check_doc_move.py`): markdown doc-split check regex, not an HTML sanitizer.
  - CodeQL `#30-#34` (`electron-client/scripts/dev_stack.js`): local-only development harness (not shipped in packaged releases); CORS origins are validated by `isAllowedDevOrigin`.
  - CodeQL `#2-#4, #9-#17, #22-#29, #37-#53`: test-only scripts and C++ test suites.
  - Dependabot `#3` (`glob@7.2.3` in `electron-client/package-lock.json`): dev-only transitive dependency of `electron-builder -> @electron/asar`, excluded from packaged app files (`build.files` allowlist); updating requires a breaking major change to `electron-builder`.
