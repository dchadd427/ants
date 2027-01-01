# Ants & Uncles — 3D Cross-Platform Remake of Ants (1998)

[![CI](https://github.com/dchadd427/ants/actions/workflows/ci.yml/badge.svg)](https://github.com/dchadd427/ants/actions/workflows/ci.yml)

A faithful, deterministic **C++17** 3D remake of the 1998 real-time strategy game **Ants**, playable via the cross-platform **Electron desktop client** (Windows, macOS, Linux) and directly in the browser (WebAssembly / WebGL2).

> **3D-only engine:** This repository is strictly the modern 3D edition of Ants (no 2D fallback renderer). The classic 2D edition lives in the separate `ants-legacy` repository.

**Current version: v0.31.0** (shown in-game alongside FPS and ping when enabled; see [Network play and bots](docs/MULTIPLAYER.md)). The releases since v0.17.2 are in the short **[What’s new](CHANGELOG.md)** (also published at **[play.playants.org/changelog](https://play.playants.org/changelog)**); the releases before v0.17.2 are only in git history.

---

## Play Now

- **Browser (no install):** **[play.playants.org](https://play.playants.org)** — unified lobby (`/`), WebGL2/WASM game client (`/play`), Match History (`/matches`), and Map Maker (`/mapmaker`).
- **Desktop App (Windows / macOS / Linux):** Download the latest installer from **[GitHub Releases](https://github.com/dchadd427/ants/releases/latest)** (supports automatic updates and Discord Rich Presence).
- **Community:** Join players and match lobbies on **[Discord](https://discord.gg/WaWrXQnKPj)**.

---

## Key Features

- **Deterministic 20 Hz Simulation:** Bit-identical lock-step multiplayer and replay playback across Windows, macOS, Linux, and WebAssembly, supporting classic **Highest Score** and **187** modes plus optional **Fog of War**.
- **Dedicated 3D PBR Renderer:** OpenGL 3.3 Core (desktop) and WebGL2 (browser) with procedural rigged 3D ants and 221 map items (`assets/models_3d/`), hardware PCF sun shadows, diurnal sky, Rain Storm & Snow Storm weather, and 32-channel spatial audio with original MP3 music.
- **Cross-Play Lobbies & Unified Hub:** Seamless desktop ↔ browser multiplayer via the **Ants & Uncles** hub (`electron-client/` + `ants-hub`), with public/private lobbies, custom room titles, `FFA | Teams`, custom colony colors, chat lobby tiles & Advertise Lobby, configurable lobby audio, Discord OAuth + Rich Presence (`Join Lobby` / `Watch Live`), Match History, replays, heatmaps, and live 3D spectating.
- **Tactical Pings & Interactive Tutorial:** 5-option radial tactical ping wheel (`Danger`, `Missing`, `Assist`, `Attack`, `On My Way`), customizable hotkeys across a 5-tab Settings menu, and an offline two-track tutorial (8 Basic + 8 Advanced Tech drills).
- **Map Maker & 540+ Community Maps:** Browser-based Classic and Extended (up to 512×512) Map Maker backed by the C++ map core compiled to WebAssembly (`lvl_core.wasm`), community map submissions, and an optional external AI assistant relay (`ANTS_HUB_AI_KEYS=on`, [Map Maker AI](docs/MAP_AI.md)).
- **Virtual-Client AI Bots:** Multi-difficulty computer players (`ants_ai`) that play strictly through the public player command interface without altering simulation determinism.

---

## Quick Start

### Desktop App from Source (`electron-client/`)

Launch the desktop hub against `https://play.playants.org`:

```bash
cd electron-client
npm install
npm start
```

Or run the all-in-one local development stack (`ants_server`, Dev Hub, `/admin`, and WASM `/play` on `http://127.0.0.1:8080`):

```bash
cd electron-client
npm install
npm run dev
```

*(Local `npm run dist` packaging requires generating `assets/models_3d/` first via `python3 -m tools.ant_models.build_game_pack --out assets/models_3d`; see [Procedural 3D Models & Game Packs](docs/ANT_3D_MODELS.md#desktop-electron-installers).)*

### Build & Launch the Native C++ Game

Prerequisites: CMake (3.16+ on macOS/Linux, 3.21+ on Windows), a C++17 compiler, and SDL2 + SDL2_ttf.

| System | Install | Build & Start |
|---|---|---|
| macOS | `brew install cmake sdl2 sdl2_ttf` | `./start_game.sh` |
| Linux (Debian / Ubuntu) | `sudo apt-get update && sudo apt-get install -y cmake g++ libsdl2-dev libsdl2-ttf-dev` | `./start_game.sh` |
| Windows | Visual Studio 2022 Build Tools ("Desktop development with C++") + CMake 3.21+ (CMake downloads SDL2 automatically) | `start_game.bat` |

During development, the native binary auto-connects to a local `dev_stack.js` (`http://127.0.0.1:8080`) unless `--server` or `ANTS_NO_LOCAL_DEV=1` is set; release builds (`-DANTS_RELEASE_BUILD=ON`) hard-block loopback server addresses. See [Build and run](docs/BUILD_AND_RUN.md#quick-launch-desktop) for build flags, sanitizers, and Emscripten web builds.

### Self-Host with Docker

Run the full production stack (`ants` nginx + WASM site, `ants-server`, `ants-hub`, and `ants-img`):

```bash
docker compose -f docker-compose.stack.yml up -d --build
```

For horizontal stateless scaling (`ants` + `ants-img` replicas behind a reverse proxy or cloud load balancer):

```bash
docker compose -f docker-compose.stack.yml -f docker-compose.scale.yml up -d
```

Optional operator features include external MariaDB TLS storage (`ANTS_DB_HOST`), Map Maker AI keys (`ANTS_HUB_AI_KEYS=on`), multi-shard aggregation (`ANTS_SERVER_SHARDS`), and the Owner-only Discord MCP/REST bridge (`ANTS_DISCORD_BRIDGE`). See [Self-hosting with Docker](docs/BUILD_AND_RUN_DOCKER.md), [Load balancing and scaling](docs/LOAD_BALANCING.md), [Turnstile](docs/TURNSTILE.md), and [The dedicated server](docs/SERVER.md).

---

## Documentation

Browse the **[Complete Documentation Index](docs/INDEX.md)** for every player, operator, bot, and reverse-engineering guide. Key starting points:

| Topic | Guide |
|---|---|
| Playing & Controls | [Gameplay](docs/GAMEPLAY.md), [Controls](docs/CONTROLS.md), [Play in the browser](docs/PLAY_IN_BROWSER.md), [Multiplayer & Bots](docs/MULTIPLAYER.md), [Install the web app](docs/PWA.md), [Commander bot](docs/COMMANDER_BOT.md) |
| Server, Hub & Scaling | [Dedicated Server](docs/SERVER.md), [The chat hub](docs/HUB.md), [Docker Self-Hosting](docs/BUILD_AND_RUN_DOCKER.md), [Load Balancing](docs/LOAD_BALANCING.md) |
| Map Maker & AI | [Map Maker](docs/MAP_EDITOR.md), [Map Maker AI](docs/MAP_AI.md), [Owner Discord Bridge](docs/DISCORD_BRIDGE.md) |
| Development & Testing | [Architecture](docs/ARCHITECTURE.md), [Build & Run](docs/BUILD_AND_RUN.md), [Testing & CI](docs/TESTING.md), [Contributing](CONTRIBUTING.md) |
| Issue tracking | [Steam v1 issue tracking](docs/steam-v1-issues.md) |
| Preservation & RE | [The original program](docs/ORIGINAL_PROGRAM.md), [Game Reverse Engineering](docs/GAME_REVERSE_ENGINEERING.md) |

## Contributing & Support

- **Contributing:** Read [CONTRIBUTING.md](CONTRIBUTING.md) for build/test commands (`./run_tests.sh --fast`, `-DANTS_WERROR=ON`) and PR guidelines.
- **Security:** Report vulnerabilities privately following [SECURITY.md](SECURITY.md).
- **Support the project:** If you enjoy the game, you can [buy me a coffee](https://buymeacoffee.com/dchadd).

## License

This game is free to play and free to use. It is provided "as is", with no warranty of any kind, express or implied. Its authors are not liable for any damage, data loss or other problem from using it, including online play, the bots, the website and the servers. There is no promise that the online servers will be up: they may be slow, down, restarted or shut down at any time, with no notice. It is an unofficial fan remake of the classic game Ants, not affiliated with or endorsed by the authors or owners of the original game. The same notice, in plain words, is the site's **[Legal page](https://beta.playants.org/legal)**; it is not legal advice.

The source code, 3D models, textures, audio, UI artwork, and documents written for this project are **All Rights Reserved (Source-Available)** ([`LICENSE`](LICENSE)): the repository is publicly viewable for inspection, bug reports, and pull requests, and **may not be copied, redistributed, published to Steam or other storefronts, or used commercially** without prior written permission from the copyright holder. Submitting a pull request grants the project owner full rights to include and publish the contribution.

**The original game is not part of that licence.** From the original 1998 game the repository retains **only audio** (`assets/audio/sfx/*.wav`, `assets/audio/music/*.mp3`, and `assets/audio/midi/*.MID`), the map layouts (`Original-Ants/Maps/*.LVL` and their standalone copies in `assets/maps/*.LVL`), and pixel-free animation metadata tables (`assets/metadata/anim_meta.bin`, `asset_catalog/catalog_data.js`, `docs/chd_table4_animations.json`). The retired legacy `.chd` archive (`Original-Ants/ants.chd`), standalone 1998 sprite PNGs, duplicate catalog WAVs, and legacy 2D `Community-Maps/previews/` images have all been permanently removed (retaining `Community-Maps/previews.json` metadata); the game runs unconditionally in 3D mode, and the 3D icons, logo, previews, web art (`web/front/`), 3D Map Maker atlas, and 3D models in `assets/ui_3d/` and `assets/models_3d/` are this project's own original work. The web build packs `assets/` (including `assets/maps/`, `assets/audio/`, `assets/fonts/`, `assets/metadata/`, `assets/ui_3d/`, and the generated `assets/models_3d/` packs) into its data bundle. The original 1998 files belong to their copyright holders; this project does not own them and cannot license them. The original game's program is not in the repository (see [The original program and reverse engineering](docs/ORIGINAL_PROGRAM.md#the-original-program-is-a-local-reference-not-part-of-the-repository)). If you hold rights to something in this repository and want it removed, open an issue and it will be taken out. Third-party components (SDL2, dr_mp3, Mbed TLS, cgltf, SQLite, Libre Franklin, Electron, ...) keep their own licences: see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

**The players' maps are not part of that licence either.** `Community-Maps/` holds maps that players of the original game made and shared; each belongs to its maker (the makers were not recorded). [`Community-Maps/README.md`](Community-Maps/README.md) says where they come from, which were repaired and which were left out. If you made one and want it removed, open an issue and it will be taken out.
