# Ants (1998) — Modern Cross-Platform 3D Engine Remake

[![CI](https://github.com/dchadd427/ants/actions/workflows/ci.yml/badge.svg)](https://github.com/dchadd427/ants/actions/workflows/ci.yml)

A faithful, deterministic C++17 remake and modern 3D port of the 1998 real-time strategy game **Ants**, playable on desktop (Windows, macOS, Linux) and in the browser (WebAssembly / WebGL2).

The engine loads the original game's data archive (`ants.chd`) and maps (`Maps/*.LVL`) directly without pre-conversion, with simulation mechanics re-derived from the original program ([The original program](docs/ORIGINAL_PROGRAM.md)).

**Current version: v0.28.0** (shown in-game alongside FPS and ping when enabled; see [Network play and bots](docs/MULTIPLAYER.md)). The releases since v0.17.1 are in the short **[What’s new](CHANGELOG.md)** (also published at **[beta.playants.org/changelog](https://beta.playants.org/changelog)**); the releases before v0.17.1 are only in git history.

## Highlights

- **Deterministic 20 Hz Simulation:** Bit-identical lock-step multiplayer and replay playback across Windows, macOS, Linux, and WebAssembly, supporting both classic Highest Score and 187 game modes plus optional Fog of War.
- **Live 3D PBR Renderer & Classic 2D Fallback:** OpenGL 3.3 Core / WebGL2 3D renderer with procedural rigged 3D ants and map items (`assets/models_3d/`), hardware PCF sun shadows, diurnal sky, Rain Storm and Snow Storm weather with matching outfits and audio, 32-channel spatial sound with original MP3 music, plus a hardware/software SDL2 2D renderer.
- **Interactive Tutorial Mode:** Offline two-track tutorial (`--tutorial`, Start Menu, or `Esc → Game`) with 8 Basic lessons and 8 Advanced Tech pro drills, sandbox practice, and customizable keyboard & mouse-button hotkeys across a 5-tab Settings menu (`Sound | Video | Interface | Controls | Game`).
- **Cross-Play Lobbies & Unified Hub:** Seamless native desktop ↔ browser multiplayer via the **Ants & Uncles** hub (`electron-client/` desktop app and `/` web lobby), featuring public/private rooms, custom room titles, `FFA | Teams` setup, custom colony colors, Global + Room chat with Discord login, Match History, replays, heatmaps, and live 3D spectating.
- **Map Maker & Community Library:** Browser-based Classic and Extended (up to 512×512) Map Maker backed by the native C++ map core compiled to WebAssembly (`lvl_core.wasm`), community map submissions, and optional external AI assistant guides (`ai_skills/`).
- **Virtual-Client Bots:** Multi-level computer players (`ants_ai`) that use only the public player command interface without altering core simulation determinism.

## Quick Start

### Play in the Browser

Open **[beta.playants.org](https://beta.playants.org)** — nothing to install. It serves the unified **Ants & Uncles** lobby at `/`, the WebGL2/WASM game client at `/play`, match history at `/matches`, and the Map Maker at `/mapmaker`. See [Play in the browser](docs/PLAY_IN_BROWSER.md) and [Touch](docs/TOUCH.md).

### Desktop App (`electron-client/`)

Prebuilt desktop installers (Windows NSIS, macOS DMG/ZIP, Linux AppImage) are published to [`dchadd427/ants` Releases](https://github.com/dchadd427/ants/releases/latest) via `.github/workflows/release-installers.yml`.

To run the desktop hub client from source against `beta.playants.org`:

```bash
cd electron-client
npm install
npm start
```

Or launch the single-port local development stack (`ants_server`, Dev Hub, `/admin`, and extracted WASM `/play` on `http://127.0.0.1:8080`):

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
| macOS | `brew install cmake sdl2 sdl2_ttf` (for tests against true SDL2, see [Build and run](docs/BUILD_AND_RUN.md#macos)) | `./start_game.sh` |
| Linux (Debian / Ubuntu) | `sudo apt-get update && sudo apt-get install -y cmake g++ libsdl2-dev libsdl2-ttf-dev` | `./start_game.sh` |
| Windows | Visual Studio 2022 Build Tools ("Desktop development with C++") and CMake 3.21+ (CMake downloads SDL2 automatically) | `start_game.bat` |

During development, the native binary auto-connects to a local `dev_stack.js` (`http://127.0.0.1:8080`) unless `--server` or `ANTS_NO_LOCAL_DEV=1` is set; release builds (`-DANTS_RELEASE_BUILD=ON`) hard-block loopback server addresses. See [Build and run](docs/BUILD_AND_RUN.md#quick-launch-desktop) for build options, sanitizer builds, and Emscripten web builds.

### Self-Host with Docker

Run the full multiplayer stack (nginx web site + WASM client, `ants_server`, `ants-hub`, and `ants-img`):

```bash
docker compose -f docker-compose.stack.yml up -d --build
```

See [Self-hosting with Docker](docs/BUILD_AND_RUN_DOCKER.md) and [The dedicated server](docs/SERVER.md) for configuration, reverse proxies, and hardening.

## Contributing & Support

- **Contributing:** Read [CONTRIBUTING.md](CONTRIBUTING.md) for build/test commands (`./run_tests.sh --fast`, `-DANTS_WERROR=ON`), coding conventions, and pull request expectations.
- **Security:** Report vulnerabilities privately following [SECURITY.md](SECURITY.md).
- **Support the project:** If you enjoy the game, you can [buy me a coffee](https://buymeacoffee.com/dchadd).

## Documentation

### Playing & Controls

- [Play in the browser](docs/PLAY_IN_BROWSER.md): game page behavior, sound, hidden tabs, wake lock, and input prediction
- [The front page and the site's addresses](docs/PLAY_IN_BROWSER_HOME.md): lobby, rooms, rejoining, page addresses, and the Legal page
- [Setting up a match in the browser](docs/PLAY_MATCH_SETUP.md): player maps, map picker, game modes, and Fog of War
- [The browser's picture and sound](docs/PLAY_PICTURE.md): data bundle, 16:9 viewport, pointer lock, audio, and the asset catalog
- [Home and the Room](docs/HOME_SCREEN.md): front-page screens, navigation bar, room panel, and match hand-off
- [Home's chat](docs/HOME_CHAT.md): chat dock, roles, moderation sheet, emoji, voice input, and Discord login
- [Home's games](docs/HOME_GAMES.md): Games list, Quick join, Quick host, and public rooms
- [How the game plays](docs/GAMEPLAY.md): 20 Hz simulation, six ant classes, movement, food, power-ups, combat, anthills, and Fog of War
- [View and HUD](docs/VIEW_AND_HUD.md): 16:9 viewport, zoom, edge scrolling, minimap, HUD, chat log, results screen, and audio
- [Controls](docs/CONTROLS.md): start menu, setup screen, options, mouse controls, and keyboard bindings
- [The settings menu](docs/GAME_MENU.md): in-match Esc menu, settings table, and browser panel parity
- [Touch](docs/TOUCH.md): playing on phones and tablets
- [Network play and bots](docs/MULTIPLAYER.md): LAN and server games, lag/drop-outs, cross-play lobbies, and computer players
- [Match countdown](docs/MATCH_COUNTDOWN.md): 30 s pre-match countdown with open chat and fullscreen toggle
- [Replays](docs/REPLAYS.md): desktop match recording, file format, playback, and `replay_tool`
- [Replays on the game server](docs/REPLAYS_SERVER.md): server replay storage, match history, and match pages
- [Heatmaps](docs/HEATMAPS.md): death maps and activity curves on replay pages
- [Command-line options](docs/COMMAND_LINE.md): game CLI flags and environment variables

### Multiplayer, Server & Hub

- [The dedicated server](docs/SERVER.md): `ants_server` flags, control interface, reconnecting, database, and Docker stack
- [Kept matches on the server](docs/SERVER_REPLAYS.md): replay retention limits and scheduled/admin bot matches
- [Public rooms and the list of games](docs/PUBLIC_ROOMS.md): leader election, idle rules, and `GET /lobbies`
- [The site statistics](docs/SITE_STATS.md): `GET /stats`, `POST /stats/local`, counters, and nginx wiring
- [The chat hub](docs/HUB.md): `ants-hub` WebSocket protocol, limits, presence, settings, and nginx wiring
- [Roles, the moderators' log and the admin page's door](docs/HUB_ROLES.md): Discord roles, moderation audit log, and admin gate
- [The hub's data and the login](docs/HUB_LOGIN.md): hub database schema, Discord OAuth, and native desktop sign-in
- [Nicknames, tags and guest names](docs/HUB_NICKNAMES.md): display names, clan tags, guest identities, and signed play passes
- [Alerts, invitations, mentions and follows](docs/HUB_PEOPLE.md): notifications, `/invite`, `@mentions`, and `/follow`
- [Private messages](docs/HUB_MESSAGES.md): direct messages, 7-day retention, blocking, and moderation reports
- [The chat commands](docs/HUB_COMMANDS.md): slash commands, autocomplete helper, and `/bots`
- [Images in the chat](docs/HUB_IMAGES.md): image converter (`imgconv/`), size/format limits, and moderation
- [Counting the site's visits](docs/ANALYTICS.md): cookieless privacy-first visit counter and admin Analytics tab
- [Security audit and hardening notes](docs/SECURITY_AUDIT.md): red-team audit verdict, verified controls, fixes, and alert triage

### Building, Self-Hosting & Testing

- [Build and run](docs/BUILD_AND_RUN.md): prerequisites, CMake options, launch scripts, sanitizers, and local web builds
- [Self-hosting with Docker](docs/BUILD_AND_RUN_DOCKER.md): container images, nginx routes, SEO/share cards, and image checks
- [Load balancing and scaling](docs/LOAD_BALANCING.md): health/readiness probes, graceful draining, reverse-proxy presets, stateless scaling, and sharding roadmap
- [Downloads](docs/DOWNLOAD_AND_CLIENT.md): standalone release packages (`tools/package_game.py`) and verification
- [Testing and CI](docs/TESTING.md): test tiers, running suites, mutation rules, E2E runner, and GitHub Actions CI
- [What the test suites cover](docs/TESTING_SUITES.md): C++ core and application test suites by number
- [The game server's suites](docs/TESTING_SUITES_SERVER.md): server, database, control API, and room-manager test suites
- [The python tests](docs/TESTING_PYTHON.md): `tests/scripts/` coverage for tools, workflows, and browser pages
- [The python tests of the site and the server](docs/TESTING_PYTHON_SITE.md): site, hub, nginx, and server script checks
- [Third-party notices](THIRD_PARTY_NOTICES.md): licenses and attributions for bundled and linked dependencies

### Architecture, Maps, Bots & Reverse Engineering

- [Architecture](docs/ARCHITECTURE.md): source tree layout and C++17 library dependency layers
- [The original program](docs/ORIGINAL_PROGRAM.md): reverse-engineering method, local binary rules, and intentional remake additions
- [`GAME_REVERSE_ENGINEERING.md`](docs/GAME_REVERSE_ENGINEERING.md): system-by-system specification of the 1998 original
- [`NETWORK_PORT.md`](docs/NETWORK_PORT.md): network design and lock-step protocol history by version
- [`NETWORK_PORT_SERVER.md`](docs/NETWORK_PORT_SERVER.md): dedicated server architecture and restart records
- [`ANT_3D_MODELS.md`](docs/ANT_3D_MODELS.md): procedural 3D ant models (`.glb`), 221 map items, 88 clips, and `ANTS3DPK` game packs
- [`MAP_FORMAT.md`](docs/MAP_FORMAT.md): `.lvl` map format, limits, round-trip rules, `lvl_tool`, and `lvl_core.wasm`
- [`MAP_EDITOR.md`](docs/MAP_EDITOR.md): Map Maker architecture, Classic/Extended maps, and library-map protection
- [`MAP_EDITOR_TESTS.md`](docs/MAP_EDITOR_TESTS.md): Map Maker node checks, wiring tests, and opt-in browser checks
- [`MAP_PAGES.md`](docs/MAP_PAGES.md): static map library pages (`/map/NAME`, `/map-library`) and slug ledger
- [`MAP_AI.md`](docs/MAP_AI.md): external AI assistant relay, scoped API keys, MCP/HTTP tools, and `/ai/skills/`
- [`DISCORD_BRIDGE.md`](docs/DISCORD_BRIDGE.md): owner-only self-hosted Discord MCP and REST bridge for multi-AI access
- [`MAP_SUBMISSIONS.md`](docs/MAP_SUBMISSIONS.md): player map submissions, validation rules, `/admin` review, and bot-match controls
- [`BOTS.md`](docs/BOTS.md): virtual-client bot architecture, fairness rules, and difficulty levels (plus [`docs/reverse_engineering/bomb_gates.md`](docs/reverse_engineering/bomb_gates.md))
- [`BOT_TACTICS.md`](docs/BOT_TACTICS.md): task ranks, strategy, power-ups, defence, raids, and aggression
- [`BOT_PLAY.md`](docs/BOT_PLAY.md): play styles, stall detection, bomb avoidance, alliances, and walled maps
- [`BOT_ISLANDS.md`](docs/BOT_ISLANDS.md): water-map tactics, expeditions, ferries, and bridges
- [`BOT_IDLE.md`](docs/BOT_IDLE.md): endgame idle batch, thieves, fire hats, and bridge duels
- [`BOT_CONTEST.md`](docs/BOT_CONTEST.md): power-up contests and flower-strip fights
- [`BOT_LIMITS.md`](docs/BOT_LIMITS.md): known bot limits
- [`BOT_GATES.md`](docs/BOT_GATES.md): walled maps, bomb gates, and field breaching
- [`BOT_FIGHT.md`](docs/BOT_FIGHT.md): Hard bot quick-kills, hunting, and `bot_watch`
- [`BOT_187.md`](docs/BOT_187.md): 187 mode brawl tactics and measurements
- [`BOT_NAMES.md`](docs/BOT_NAMES.md): bot display names and reserved naming rules
- [`ELECTRON_LAUNCH_SPLASH.md`](docs/ELECTRON_LAUNCH_SPLASH.md): Electron desktop launch splash window and readiness handoff

## Reverse Engineering & Historical Preservation

The method, the tools and the use of your own copy of the original program are described in [The original program and reverse engineering](docs/ORIGINAL_PROGRAM.md), and what the project knows about the original is written down in [`docs/GAME_REVERSE_ENGINEERING.md`](docs/GAME_REVERSE_ENGINEERING.md).

## License

This game is free to play and free to use. It is provided "as is", with no warranty of any kind, express or implied. Its authors are not liable for any damage, data loss or other problem from using it, including online play, the bots, the website and the servers. There is no promise that the online servers will be up: they may be slow, down, restarted or shut down at any time, with no notice. It is an unofficial fan remake of the classic game Ants, not affiliated with or endorsed by the authors or owners of the original game. The same notice, in plain words, is the site's **[Legal page](https://beta.playants.org/legal)**; it is not legal advice.

The source code and the documents written for this project are released under the **MIT License** ([`LICENSE`](LICENSE)): anybody may use, copy, change and distribute them, including in other projects and commercial ones, as long as the licence text stays with them.

**The original game is not part of that licence.** From the original 1998 game the repository holds its data: the archive `Original-Ants/ants.chd` (artwork, animations, sounds), the maps `Original-Ants/Maps/*.LVL` and their standalone copies in `assets/maps/*.LVL`, the music (`Original-Ants/*.MID`, `Original-Ants/*.mp3`, and their standalone copies in `assets/audio/music/*.mp3`), the sounds decoded from the archive (`assets/audio/sfx/*.wav`), and the animation metadata tables (`asset_catalog/catalog_data.js`, `docs/chd_table4_animations.json`). Standalone legacy 1998 sprite PNGs, duplicate catalog WAVs, and legacy 2D `Community-Maps/previews/` images have been removed (retaining `Community-Maps/previews.json` metadata); the 3D icons, logo, previews, web art (`web/front/`), 3D Map Maker atlas, and 3D models in `assets/ui_3d/` and `assets/models_3d/` are this project's own original work. The web build packs `assets/` (including `assets/maps/`, `assets/audio/`, `assets/fonts/`, `assets/metadata/`, `assets/ui_3d/`, and the generated `assets/models_3d/` packs) into its data bundle. The original 1998 files belong to their copyright holders; this project does not own them and cannot license them. The original game's program is not in the repository (see [The original program and reverse engineering](docs/ORIGINAL_PROGRAM.md#the-original-program-is-a-local-reference-not-part-of-the-repository)). The data files are in the repository for now so that the remake can run and so that its tests can compare it with the original; replacing the original artwork with open material is planned as a separate, later project, until the remake needs nothing of the original but a copy that the player already has. If you hold rights to something in this repository and want it removed, open an issue and it will be taken out. Third-party components (SDL2, dr_mp3, Mbed TLS, cgltf, SQLite, Libre Franklin, Electron, ...) keep their own licences: see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

**The players' maps are not part of that licence either.** `Community-Maps/` holds maps that players of the original game made and shared; each belongs to its maker (the makers were not recorded). [`Community-Maps/README.md`](Community-Maps/README.md) says where they come from, which were repaired and which were left out. If you made one and want it removed, open an issue and it will be taken out.
