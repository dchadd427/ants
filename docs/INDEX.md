# Documentation Index

Complete index of player, operator, contributor, and reverse-engineering documentation for **Ants & Uncles** (3D cross-platform remake; classic 2D lives in the separate `ants-legacy` repository).

## Playing & Controls

- [Play in the browser](PLAY_IN_BROWSER.md): game page behavior, sound, hidden tabs, wake lock, and input prediction
- [The front page and the site's addresses](PLAY_IN_BROWSER_HOME.md): lobby, rooms, rejoining, page addresses, and the Legal page
- [Setting up a match in the browser](PLAY_MATCH_SETUP.md): player maps, map picker, game modes, and Fog of War
- [The browser's picture and sound](PLAY_PICTURE.md): data bundle, 16:9 viewport, pointer lock, audio, and the asset catalog
- [Home and the Room](HOME_SCREEN.md): front-page screens, navigation bar, room panel, and match hand-off
- [Home's chat](HOME_CHAT.md): chat dock, roles, moderation sheet, emoji, voice input, and Discord login
- [Home's games](HOME_GAMES.md): Games list, Quick join, Quick host, and public rooms
- [How the game plays](GAMEPLAY.md): 20 Hz simulation, six ant classes, movement, food, power-ups, combat, anthills, and Fog of War
- [3-State Tactical Fog of War](TACTICAL_FOG.md): Unexplored / Shroud / Active Vision grid, sight modifiers, 3D shaders, replay compatibility, and lobby/CLI controls
- [Lobby seat actions](LOBBY_SEAT_ACTIONS.md) covers the host menu and kick notice.
- [Lobby Fog of War badges](LOBBY_FOW.md): `FOW ON` / `FOW OFF` indicator pills on waiting and live lobby cards across all 15 themes
- [View and HUD](VIEW_AND_HUD.md): 16:9 viewport, zoom, edge scrolling, minimap, HUD, chat log, results screen, and audio
- [Controls](CONTROLS.md): start menu, setup screen, options, mouse controls, tactical pings, and keyboard bindings
- [Interactive tutorial](INTERACTIVE_TUTORIAL.md): offline Basic (9 lessons, including Bomber/Fire/Swimmer multi-tile painting) and Advanced Tech (8 pro drills) curriculum, Sandbox, and headless tests
- [Cursor visibility sync](cursor-visibility-471.md): desktop 3D hardware/software cursor synchronization across menus, focus changes, and multi-match transitions
- [The settings menu](GAME_MENU.md): in-match Esc menu, settings table, and browser panel parity
- [Touch](TOUCH.md): playing on phones and tablets
- [Network play and bots](MULTIPLAYER.md): LAN and server games, lag/drop-outs, cross-play lobbies, and computer players
- [Match countdown](MATCH_COUNTDOWN.md): 30 s pre-match countdown with open chat and fullscreen toggle
- [Ready up](READY_UP.md): lobby ready-state rules and countdown flow
- [Replays](REPLAYS.md): desktop match recording, file format, playback, and `replay_tool`
- [Replays on the game server](REPLAYS_SERVER.md): server replay storage, match history, and match pages
- [Replay plays and likes](REPLAY_COUNTS.md): replay play counts and like counters
- [Heatmaps](HEATMAPS.md): death maps and activity curves on replay pages
- [Command-line options](COMMAND_LINE.md): game CLI flags and environment variables
- [Electron launch splash](ELECTRON_LAUNCH_SPLASH.md): Electron desktop launch splash window and readiness handoff

## Multiplayer, Server & Hub

- [The dedicated server](SERVER.md): `ants_server` flags, control interface, reconnecting, database, and Docker stack
- [Mid-match bot takeover](BOT_TAKEOVER.md): opt-in server bot takeover for permanently dropped seats, reconnect rules, status JSON, and replay determinism
- [Address limits](ADDRESS_LIMITS.md): per-IP rate and room limits on the game server
- [Kept matches on the server](SERVER_REPLAYS.md): replay retention limits and scheduled/admin bot matches
- [History service](HISTORY_SERVICE.md): match history storage and query routes
- [Public rooms and the list of games](PUBLIC_ROOMS.md): leader election, idle rules, and `GET /lobbies`
- [The site statistics](SITE_STATS.md): `GET /stats`, `POST /stats/local`, counters, and nginx wiring
- [Site navigation](SITE_NAV.md): top navigation bar and page layout
- [Compact desktop room layout and regression checks](lobby-compact-layout.md)
- [The chat hub](HUB.md): `ants-hub` WebSocket protocol, limits, presence, settings, and nginx wiring
- [Roles, the moderators' log and the admin page's door](HUB_ROLES.md): Discord roles, moderation audit log, and admin gate
- [The hub's data and the login](HUB_LOGIN.md): hub database schema, Discord OAuth, and native desktop sign-in
- [Nicknames, tags and guest names](HUB_NICKNAMES.md): display names, clan tags, guest identities, and signed play passes
- [Alerts, invitations, mentions and follows](HUB_PEOPLE.md): notifications, `/invite`, `@mentions`, and `/follow`
- [Private messages](HUB_MESSAGES.md): direct messages, 7-day retention, blocking, and moderation reports
- [The chat commands](HUB_COMMANDS.md): slash commands, autocomplete helper, and `/bots`
- [Profile pictures](HUB_PICTURES.md): Discord avatar caching and same-origin serving
- [Images in the chat](HUB_IMAGES.md): image converter (`imgconv/`), size/format limits, and moderation
- [Counting the site's visits](ANALYTICS.md): cookieless privacy-first visit counter and admin Analytics tab
- [Owner-only Discord MCP & REST bridge](DISCORD_BRIDGE.md): self-hosted Owner-only Discord bridge for multi-AI access
- [Security audit and hardening notes](SECURITY_AUDIT.md): red-team audit verdict, verified controls, fixes, and alert triage

## Building, Self-Hosting & Testing

- [Build and run](BUILD_AND_RUN.md): prerequisites, CMake options, launch scripts, sanitizers, and local web builds
- [Self-hosting with Docker](BUILD_AND_RUN_DOCKER.md): container images, nginx routes, SEO/share cards, and image checks
- [Load balancing and scaling](LOAD_BALANCING.md): health/readiness probes, graceful draining, reverse-proxy presets, stateless scaling, and sharding roadmap
- [Downloads](DOWNLOAD_AND_CLIENT.md): standalone release packages (`tools/package_game.py`) and verification
- [Testing and CI](TESTING.md): test tiers, running suites, mutation rules, E2E runner, and GitHub Actions CI
- [What the test suites cover](TESTING_SUITES.md): C++ core and application test suites by number
- [The game server's suites](TESTING_SUITES_SERVER.md): server, database, control API, and room-manager test suites
- [The python tests](TESTING_PYTHON.md): `tests/scripts/` coverage for tools, workflows, and browser pages
- [The python tests of the site and the server](TESTING_PYTHON_SITE.md): site, hub, nginx, and server script checks
- [Third-party notices](../THIRD_PARTY_NOTICES.md): licenses and attributions for bundled and linked dependencies

## Architecture, Maps, Bots & Reverse Engineering

- [Architecture](ARCHITECTURE.md): source tree layout and C++17 library dependency layers
- [Next-generation engine upgrade](NEXTGEN_ENGINE_UPGRADE.md): Epic #339 roadmap and Stage 1 SDL3 + SDL3_ttf migration notes
- [Brand Identity & Style Guide](BRAND_GUIDE.md): official visual identity, app icon system, color tokens, typography, 3D hyperrealism direction, unit voices, and Steam IP guardrails
- [The original program](ORIGINAL_PROGRAM.md): reverse-engineering method, local binary rules, and intentional remake additions
- [Game reverse engineering](GAME_REVERSE_ENGINEERING.md): system-by-system specification of the 1998 original
- [Network port](NETWORK_PORT.md): network design and lock-step protocol history by version
- [Network port (server)](NETWORK_PORT_SERVER.md): dedicated server architecture and restart records
- [Procedural 3D models & game packs](ANT_3D_MODELS.md): rigged 3D ant models (`.glb`), 221 map items, 88 clips, and `ANTS3DPK` packs
- [Shadow filtering and flower drops](SHADOW_AND_DROPPER_504.md): 3D shadow PCF, texel-scaled normal offset, band-limited ground noise, and the flower drop anchor
- [Map format](MAP_FORMAT.md): `.lvl` map format, limits, round-trip rules, `lvl_tool`, and `lvl_core.wasm`
- [Map Maker](MAP_EDITOR.md): Map Maker architecture, Classic/Extended maps, and library-map protection
- [Map Maker history](MAP_EDITOR_HISTORY.md): undo/redo and map editor history behavior
- [Map Maker tests](MAP_EDITOR_TESTS.md): Map Maker node checks, wiring tests, and opt-in browser checks
- [Map pages](MAP_PAGES.md): static map library pages (`/map/NAME`, `/map-library`) and slug ledger
- [Map Maker AI relay](MAP_AI.md): external AI assistant relay, scoped API keys, MCP/HTTP tools, and `/ai/skills/`
- [Map submissions](MAP_SUBMISSIONS.md): player map submissions, validation rules, `/admin` review, and bot-match controls
- [Bots overview](BOTS.md): virtual-client bot architecture, fairness rules, and difficulty levels (plus [bomb gates](reverse_engineering/bomb_gates.md))
- [Bot tactics](BOT_TACTICS.md): task ranks, strategy, power-ups, defence, raids, and aggression
- [Bot play styles](BOT_PLAY.md): play styles, stall detection, bomb avoidance, alliances, and walled maps
- [Bot food & harvesting](BOT_FOOD.md): food pile prioritization and carrying rules
- [Bot islands](BOT_ISLANDS.md): water-map tactics, expeditions, ferries, and bridges
- [Bot idle & endgame](BOT_IDLE.md): endgame idle batch, thieves, fire hats, and bridge duels
- [Bot food-gone endgame](BOT_GONE.md): endgame rules once map food is exhausted
- [Bot power-up contests](BOT_CONTEST.md): power-up contests and flower-strip fights
- [Bot unstuck & recovery](BOT_UNSTUCK.md): stall and path-recovery behavior
- [Bot limits](BOT_LIMITS.md): known bot limits
- [Bot gates](BOT_GATES.md): walled maps, bomb gates, and field breaching
- [Bot fighting](BOT_FIGHT.md): Hard bot quick-kills, hunting, and `bot_watch`
- [Bot 187 mode](BOT_187.md): 187 mode brawl tactics and measurements
- [Bot people & social](BOT_PEOPLE.md): bot interaction with human players and teams
- [Bot names](BOT_NAMES.md): bot display names and reserved naming rules
