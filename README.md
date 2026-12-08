# Ants (1998) — Modern Cross-Platform Engine Remake

[![CI](https://github.com/dchadd427/ants/actions/workflows/ci.yml/badge.svg)](https://github.com/dchadd427/ants/actions/workflows/ci.yml)

A faithful, deterministic C++17 engine remake and port of the 1998 real-time strategy game **Ants**, for the desktop (Windows, macOS, Linux) and the browser.

The engine loads the original game's data files (`ants.chd` and `Maps/*.LVL`) directly, without pre-conversion. The game's mechanics are re-derived from the disassembly of the original program, system by system ([the original program](docs/ORIGINAL_PROGRAM.md)); the network play, the computer players, the 16:9 picture, the zoom, the touch controls, the live 3D PBR renderer, the versioned rules 16/17 QoL fix ignoring orphaned Block-4 water-tile barriers (preserving bit-identical playback of rules 5–15 replays), and the browser build are this project's own.

It runs a deterministic 20 Hz simulation, with 32-channel spatial audio (including a stereo-linked master bus peak limiter and per-unit `Ant can't-go volume` repeat-ducking), MP3 music (the original's four pieces), TrueType text, an SDL2 2D renderer (hardware-accelerated, with a software fallback), and an OpenGL 3.3 Core / WebGL2 3D renderer featuring a diurnal timelapse Start Menu sky & 3-tier atmospheric cityscape, soft additive logo particles, crisp high-resolution terrain edges, round bottlecap anthill hatches with slope-matched ambient ants, tight water-span Early-Z passes, a 256x256 seamless terrain noise LUT and WebGL2 PBR fast path, hardware PCF sun shadows (with preset-aware soft penumbras for Moonlight, Twilight, Overcast, Sunset, and pure-atmosphere **Rain Storm** featuring wet PBR ground puddles, water raindrop ripples, slanted 3D falling rain, gentle sheet-lightning, and procedural stereo rain/thunder audio), original procedural body-matched 3D PBR Ant Skeleton land-death transformations with smooth ground absorption, and authentic Swimmer Ant water freestyle animation, shoreline buoyancy, and snorkel-peek VFX.

The 3D client also adds on-top 3D click indicators, preloaded/smooth all-direction camera panning and continuous zoom, 640x640 HD mipmapped map previews with live server catalog & unified `--map-cache`, a high-DPI anti-aliased 3D replay activity bar & dock, zero-latency native/CSS hardware cursors, and a 5-tab Settings menu (`Sound | Video | Interface | Controls | Game`) with desktop `Display mode` (`Windowed | Borderless | Fullscreen`) & `Resolution`, `0..100` volume sliders, `Interface → Match chat` (`All chat | Team only`), consistent `Off | On` switches, and live-switchable **Graphics quality** (`Low` / `Medium` / `High`, defaulting to `Medium` on Web with per-tier pixel budgets — `0.70x / 720p` Low, `up to 900p` Medium, `1.0x / 1080p` High — and `High` on Desktop; `--quality`), **Shadows** (`Off` / `On`; `--no-shadows`), and **Map zoom** (`Off` / `On`, locking to original 1:1 FOV when Off; `--no-zoom`).

**Current version: v0.24.3** (shown on screen in the corner, next to the FPS meter when the setting **Show FPS** is on; in the room and the match of a network game the same corner also shows **ping** when the setting **Show ping** is on, off by default, see [Network play](docs/MULTIPLAYER.md)). The releases since v0.17.1 are in the short **[What’s new](CHANGELOG.md)** (also published at **[beta.playants.org/changelog](https://beta.playants.org/changelog)**); the releases before v0.17.1 are only in git history. How work flows from a commit to a release: [`docs/WORKFLOW.md`](docs/WORKFLOW.md).

## Play

**In a browser, with nothing to install:** **[beta.playants.org](https://beta.playants.org)** serves the unified **Ants & Uncles** web lobby UI (`electron-client/renderer/`, replacing the retired legacy lobby) at `/` via Docker/nginx while launching the WebGL2/WASM game at `/play` (and `/?join=...`); what the site does and the browsers it was tested in are described in [Play in the browser](docs/PLAY_IN_BROWSER.md), and playing on a phone or a tablet in [Touch](docs/TOUCH.md).

**On your computer:** the game needs CMake 3.16 or newer, a C++17 compiler, and SDL2 with SDL2_ttf. From the repository folder, one command builds the game and starts it:

| System | Install | Start |
|---|---|---|
| macOS | `brew install cmake sdl2 sdl2_ttf` (enough for a quick try; for the real SDL2 that the tests want, see [Build and run](docs/BUILD_AND_RUN.md#macos)) | `./start_game.sh` |
| Linux (Debian, Ubuntu) | `sudo apt-get update && sudo apt-get install -y cmake g++ libsdl2-dev libsdl2-ttf-dev` | `./start_game.sh` |
| Windows | Visual Studio 2022 Build Tools (the "Desktop development with C++" workload) and CMake 3.21 or newer (`start_game.bat` also finds the CMake that comes with Visual Studio); CMake downloads SDL2 itself | `start_game.bat` |

The script builds the game each time it starts (quick when nothing changed), automatically connects to a locally running `dev_stack.js` (`http://127.0.0.1:8080`) during development unless `--server` or `ANTS_NO_LOCAL_DEV=1` is set, and opens one game with the start menu. Packaged release builds (`-DANTS_RELEASE_BUILD=ON` and packaged Electron) have zero localhost auto-detection and hard-block all loopback server addresses. Its options, the other ways to build, and the web build are in [Build and run](docs/BUILD_AND_RUN.md#quick-launch-desktop).

**Native Desktop <-> Web Cross-Play & Hub:** the native desktop game includes an in-app **Online Lobbies** browser (open public rooms with custom room titles, `+ Quick Host`, locked private slots, and live matches), streamlined 3D **Host Online** and **Join with a code** modals (auto-using signed-in Discord identity and configuring map/bots/teams/colors inside the lobby), two-way cross-play lobby hosting (Protocol 32: `room-N` public / `pN-xxxxxx` private) with live Match Setup controls (640x640 HD server-cached map catalog, `Play Offline` / online mode, `FFA | Teams` toggle with strict 2-per-team Team 1 / Team 2 swatches supporting `FFA`, `2v1`, `2v1v1`, `2v2`, native 3D Custom Colony Colors synced via Hub `room_colors`, Fog of War `Off | On`, and empty-by-default 5-state seat plan), and a docked **Ants & Uncles Hub** lobby chat panel with OS-protected Discord sign-in, persistent auto-reconnect, and client-side chat rate-limit feedback; see [Network play and bots](docs/MULTIPLAYER.md) and [The hub's data and the login](docs/HUB_LOGIN.md#native-desktop-sign-in).

**Desktop & Web Unified Hub (`electron-client/`):** the cross-platform **Ants & Uncles** lobby UI (packaged as the Electron desktop client and served directly at `/` on `beta.playants.org` / Docker nginx) provides a scrollable lobby browser (Open & Waiting with custom room titles & `YOUR ROOM` highlights, dynamic 10-room Empty pool, and In-Progress matches with List / Compact Tiles views), a persistent Active-Room Banner & live `● IN LOBBY #N` pill when browsing other tabs, an embedded Map Maker tab preserving the unified top bar across all views, and a role-gated Admin button opening the dedicated `/admin` console.

It also includes persistent 2-tab Global + Room chat with Discord login, **"Your Name & Clan Tag"** editing with Protocol 29 `play.pass` sync, crypto-random `Guest <6 digits>` visitor identities with a first-load Welcome Card (skipped when already signed in) and read-only guest Global Chat, Hub Chat Pictures (upload/paste/drag-drop, inline thumbnails, GIF toggle, lightbox, and Admin `/noimages` / `/images` moderation), `FFA | Teams` strict 2-per-team lobby selector with live Custom Colony Colors, unified 640x640 HD map catalog & cache (`--map-cache`), persistent auto-reconnect with wake hooks, Server Match History (defaulting to your own matches on tab click with 1-click Clear to view all, right-click per-player history, and native/web replay playback), live 3D spectating, and full `settings.ini`-synced Settings (`Sound | Video | Interface` controls synced across Desktop, Web `/play`, and in-game menus), plus Electron system tray integration with a configurable Close-to-Tray prompt (`Ask every time | Minimize to tray | Quit app` with `"Don't ask again"`) and automatic minimize-on-launch / restore-after-match. Run `cd electron-client && npm install && npm start` to connect to `beta.playants.org`, or `npm run dev` for the 1-command single-port local dev stack (spawns native `ants_server`, serves the lobby UI, built-in fail-closed Dev Hub, local `/admin`, and extracted WASM `/play` bundle from `build_web/web_dist` on `http://127.0.0.1:8080`, and launches Electron with `DEV · localhost:8080` and loopback `ws://` support). Desktop installers publish via manual `.github/workflows/release-installers.yml` to `dchadd427/ants-dist`.

**Support the project:** if you enjoy the game, you can [buy me a coffee](https://buymeacoffee.com/dchadd).

## Documentation

**Playing**

- [Play in the browser](docs/PLAY_IN_BROWSER.md): the game page: starting at once and the sound, hidden tabs, the screen lock, your own orders at once
- [The front page and the site's addresses](docs/private/PLAY_IN_BROWSER_HOME.md): the front page (Home and the Room), rooms and rejoining, the game page and its addresses, the Legal page
- [Setting up a match in the browser](docs/PLAY_MATCH_SETUP.md): players' maps, choosing a map, Game type and Fog of War in a room
- [The browser's picture and sound](docs/PLAY_PICTURE.md): the data package, the 16:9 picture and mouse lock, sound, the asset catalog (a page of every sprite, sound and animation of `ants.chd`)
- [Home and the Room](docs/HOME_SCREEN.md): the front page's two screens, the top bar, My room, the Menu, the addresses and the START hand-off
- [Home's chat](docs/HOME_CHAT.md): the chat dock, its roles and moderation sheet, emoji and voice, and the login
- [Home's games](docs/HOME_GAMES.md): the Games list, Quick join, Quick host and the public Room
- [How the game plays](docs/GAMEPLAY.md): the data files, the 20 Hz simulation, the six kinds of ant and their abilities, movement, food, power-ups, combat, the anthill, the start and end of a match, fog of war
- [View and HUD](docs/VIEW_AND_HUD.md): the 16:9 view, mouse-wheel zoom, edge scrolling and the minimap, the HUD, messages and the chat log, the results screen, sound and music
- [Controls](docs/CONTROLS.md): the start menu, the setup screen, options and settings, the mouse controls, the keyboard
- [The settings menu](docs/GAME_MENU.md): what Esc opens in a match (sound, video, controls, Leave game), the one table of rows, and the browser's panel
- [Touch](docs/TOUCH.md): playing with a finger on a phone or a tablet
- [Network play and bots](docs/MULTIPLAYER.md): LAN and server games, lag and drop-outs, computer players
- [Replays](docs/REPLAYS.md): recording a match in the desktop game, the file, watching a replay, and the tool that lists every order of a recorded match
- [Replays on the game server](docs/private/REPLAYS_SERVER.md): what the server keeps, the match history and the match pages
- [Heatmaps](docs/HEATMAPS.md): where ants died and where the action was in a match: the map of deaths and the activity curve of the replay page
- [Command-line options](docs/COMMAND_LINE.md): every option of the game and its environment variables

**Building, running and testing**

- [Build and run](docs/BUILD_AND_RUN.md): prerequisites, building, the launch scripts, sanitizers, the web build
- [Downloads](docs/DOWNLOAD_AND_CLIENT.md): the packages of a release (Windows, macOS, Linux): what they hold, where the game finds its data in one, how the release workflow makes and checks them, how to test one, and what is not signed
- [Self-hosting with Docker](docs/private/BUILD_AND_RUN_DOCKER.md): the site's image, its nginx, search engines and share cards, how the images are built
- [The dedicated server](docs/SERVER.md): `ants_server`, its options, the control interface, reconnecting, the Docker stack
- [Kept matches on the server](docs/SERVER_REPLAYS.md): the replay store, its limits and matches of computer players
- [Public rooms and the list of games](docs/PUBLIC_ROOMS.md): the leader's choice, the idle rule and `GET /lobbies` of the game server (network protocol 22)
- [The site statistics](docs/SITE_STATS.md): `GET /stats` and `POST /stats/local`, the counters and the nginx blocks
- [The chat hub](docs/HUB.md): `ants-and-uncles` (service `ants-hub`), the global chat service next to the game server: its protocol and limits, the text rules, names and presence, the settings, the stack and nginx wiring
- [Roles, the moderators' log and the admin page's door](docs/HUB_ROLES.md): who is a moderator or an administrator (the Discord roles), what is written down about their actions, who may use the admin page
- [The hub's data and the login](docs/HUB_LOGIN.md): what the hub keeps in its database, and the login with Discord
- [Nicknames, tags and guest names](docs/HUB_NICKNAMES.md): the one sheet "Your name", the rules and limits, what the hub keeps, the pass that the game server asks for, and where a name shows
- [Alerts, invitations, mentions and follows](docs/HUB_PEOPLE.md): the account's list behind the bell, `/invite`, `@name` and `/follow`: the frames, the limits and who is never told
- [Private messages](docs/HUB_MESSAGES.md): who may write to whom, what is kept (7 days), Block, reports and what the staff can see
- [The chat commands](docs/HUB_COMMANDS.md): the slash commands of the chat, who may use which, the helper, `/bots` and the hub's door to the game server
- [Counting the site's visits](docs/ANALYTICS.md): the counter with no cookie and no address kept, the day's secret, Do Not Track, the country list, what is kept for how long, and the admin page's Analytics tab
- [Images in the chat](docs/HUB_IMAGES.md): who may post images, the converter that re-encodes them, the limits, moderation and `/noimages`, how they are stored and served
- [Testing and CI](docs/TESTING.md): the tiers, how to run a suite, the rules for tests and mutants, the E2E runner, continuous integration
- [What the test suites cover](docs/TESTING_SUITES.md): the table of the C++ suites by number and what each one checks
- [The game server's suites](docs/private/TESTING_SUITES_SERVER.md): the table of the suites of the server, its database, the control interface and the application against a real room manager
- [The python tests](docs/TESTING_PYTHON.md): suite 5.2: what the scripts of `tests/scripts` cover
- [The python tests of the site and the server](docs/private/TESTING_PYTHON_SITE.md): the groups of suite 5.2 for the front page, the site's pages, the hub, nginx and the server's scripts
- [Workflow](docs/WORKFLOW.md): the test tiers, branches, pull requests, releases, the version policy and the changelog; the rules for contributors are in [`AGENTS.md`](AGENTS.md)
- [Deploy and light checks](docs/private/WORKFLOW_DEPLOY.md): the light checks of a pull request, the deploy, base images, the browser checks without Docker and the steps that copy a release to the public repository
- [The export lists](export/README.md): which files go to the public repository and which stay private, the check that every file is on exactly one list and that the public documents link only each other (suite 5.3), which list a new file goes on, the files that read differently in the public repository (README, AGENTS, SECURITY, the ignore and attribute files, the owners, the architecture page) and the run-book of the cutover (the first export, the push, the branch protection)
- [Third-party notices of the server](THIRD_PARTY_NOTICES_SERVER.md): SQLite and the country list of the visit counter; the rest is in `THIRD_PARTY_NOTICES.md`

**How it works**

- [Architecture](docs/ARCHITECTURE.md): the source tree and the libraries
- [The original program](docs/ORIGINAL_PROGRAM.md): reverse engineering, what the remake takes from the original and what it adds, and the differences made on purpose
- [`GAME_REVERSE_ENGINEERING.md`](docs/GAME_REVERSE_ENGINEERING.md): the specification of the original game, system by system
- [`MAP_FORMAT.md`](docs/MAP_FORMAT.md): the map file (`.lvl`): its layout as the remake reads and writes it, the limits, the rules of a map that loads in the original, the round-trip law of the writer, the dictionary and the blank map of a new map, `lvl_tool`, the core in the browser (`lvl_core.wasm`)
- [`MAP_EDITOR.md`](docs/MAP_EDITOR.md): the map maker's page: the two kinds of map (including per-spawn starting ant types on Extended maps and playing Extended maps up to 512 x 512, with limits on long orders), loading any current game map as a starting point, the rules that keep a map from ever being written over, the pull requests of the editor and which are done, how the page is made
- [`MAP_EDITOR_TESTS.md`](docs/MAP_EDITOR_TESTS.md): the map maker's tests: the node checks, the page's wiring and the opt-in browser checks
- [`MAP_PAGES.md`](docs/MAP_PAGES.md): the public page of every library map (`/map/NAME`) and the index (`/map-library`): the addresses and their ledger, what a page holds and where each fact comes from, the maker rule, the index's search, how `tools/map_pages.py` makes them at the image's build, the nginx routes and the tests
- [`MAP_AI.md`](docs/MAP_AI.md): a person's own AI in the open Map Maker tab: the keys (made on the Connect an AI sheet, look or edit, 7, 30 or 90 days), the hub's HTTP and MCP doors and the relay to the one tab that is armed, the tools the AI may call and what they never reach, the six skills served under `/ai/skills/`, the limits, the switch (`ANTS_HUB_AI_KEYS`) and what is never logged
- [`MAP_SUBMISSIONS.md`](docs/MAP_SUBMISSIONS.md): a player sends a map for approval and the maintainer decides: the rules, the API that the editor's Submit button uses (limits, states, error codes), the admin page at `/admin` and its door (no accounts of its own: the chat hub's Discord login decides who may use it, and the server checks the hub's signed pass), the lists the lobby reads (`/maps`, `/maps/all`, including approved Extended maps with an `Extended` badge in the lobby and map maker), how to deploy it and what is off until it is configured
- [`NETWORK_PORT.md`](docs/NETWORK_PORT.md): the network design and the protocol by version
- [`NETWORK_PORT_SERVER.md`](docs/private/NETWORK_PORT_SERVER.md): the dedicated server's design and its restart records
- [`BOTS.md`](docs/BOTS.md): the computer players: the rule, fairness, the architecture and interfaces, the levels, the standard bot, running bots (and [`docs/reverse_engineering/bomb_gates.md`](docs/reverse_engineering/bomb_gates.md) for the bomb-gate analysis and universal gate-goal planner)
- [`BOT_TACTICS.md`](docs/BOT_TACTICS.md): the standard bot's tactics: task ranks, strategy, power-ups and the flowers, defence, raids and thieves, aggression and fights, the war and stand batches
- [`BOT_PLAY.md`](docs/BOT_PLAY.md): how the standard bot plays: styles, the gate, the stall detector, the can't-go loop, bombs on the way, alliances, walled maps and the game type 187
- [`BOT_ISLANDS.md`](docs/BOT_ISLANDS.md): the computer players on water maps (ISLANDS and SMALL): the expedition, the ferry, the swarm and the bridges
- [`BOT_IDLE.md`](docs/BOT_IDLE.md): the idle batch of the computer players: the Thief of the endgame on water maps, the answer to a Thief at the hole, Fire hats, bridges, two ants face to face on a bridge, a blow for the ant beside the enemy, jobs for the ants that nothing holds
- [`BOT_CONTEST.md`](docs/BOT_CONTEST.md): the fight batch of the computer players, part 2: standing on power-ups (the original's can't-go cancel) and a fight with a plan (built, measured, off), the contest at a flower strip (on at Hard)
- [`BOT_LIMITS.md`](docs/BOT_LIMITS.md): the known limits of the computer players
- [`BOT_GATES.md`](docs/BOT_GATES.md): walled maps: the map's own bombs left to the gate goals, the field breach (food beyond a field of bombs, a fire wall and water: POPcOrN and its family), the measurements, and POPcOrN in a match
- [`BOT_FIGHT.md`](docs/BOT_FIGHT.md): the Hard computer player's quick kill (an enemy beside water, a bomb or a fire wall, struck from the tile that throws it in), fights that a walk reaches, hunting when there is nothing to bank, and the measuring tool `bot_watch`
- [`BOT_187.md`](docs/BOT_187.md): the computer players in the game type 187: the brawl (packs on the enemy ants, no ant sent home because the hill is closed, what the engine allows), the measurements, what was tried and left out
- [`MATCH_COUNTDOWN.md`](docs/MATCH_COUNTDOWN.md): the 30 s countdown with the chat open before an online match: the Begin that tells it, the card, the Fullscreen button
- [`BOT_NAMES.md`](docs/BOT_NAMES.md): the names of the computer players ("Pip (bot, Hard)"): the list, the picker, the label, the names a person may not take, network protocol 20
- [`ANT_3D_MODELS.md`](docs/ANT_3D_MODELS.md): procedural 3D ant models (`.glb`), 221 map items, 88 animation clips, deterministic `ANTS3DPK` v1 game packs (`assets/models_3d/`), and the separate Docker build stage

## Reverse Engineering & Historical Preservation

The method, the tools and the use of your own copy of the original program are described in [The original program and reverse engineering](docs/ORIGINAL_PROGRAM.md), and what the project knows about the original is written down in [`docs/GAME_REVERSE_ENGINEERING.md`](docs/GAME_REVERSE_ENGINEERING.md).

## License

This game is free to play and free to use. It is provided "as is", with no warranty of any kind, express or implied. Its authors are not liable for any damage, data loss or other problem from using it, including online play, the bots, the website and the servers. There is no promise that the online servers will be up: they may be slow, down, restarted or shut down at any time, with no notice. It is an unofficial fan remake of the classic game Ants, not affiliated with or endorsed by the authors or owners of the original game. The same notice, in plain words, is the site's **[Legal page](https://beta.playants.org/legal)**; it is not legal advice.

The source code and the documents written for this project are released under the **MIT License** ([`LICENSE`](LICENSE)): anybody may use, copy, change and distribute them, including in other projects and commercial ones, as long as the licence text stays with them.

**The original game is not part of that licence.** From the original 1998 game the repository holds its data: the archive `Original-Ants/ants.chd` (artwork, animations, sounds), the maps `Original-Ants/Maps/*.LVL` and their standalone copies in `assets/maps/*.LVL`, the music (`Original-Ants/*.MID`, `Original-Ants/*.mp3`, and their standalone copies in `assets/audio/music/*.mp3`), the sounds decoded from the archive (`assets/audio/sfx/*.wav`), and the animation metadata tables (`asset_catalog/catalog_data.js`, `docs/chd_table4_animations.json`). Standalone legacy 1998 sprite PNGs and duplicate catalog WAVs have been removed; the 3D icons, logo, previews, web art (`web/front/`), 3D Map Maker atlas, and 3D models in `assets/ui_3d/` and `assets/models_3d/` are this project's own original work. The web build packs `assets/` (including `assets/maps/`, `assets/audio/`, `assets/fonts/`, `assets/metadata/`, `assets/ui_3d/`, and the generated `assets/models_3d/` packs) into its data bundle. The original 1998 files belong to their copyright holders; this project does not own them and cannot license them. The original game's program is not in the repository (see [The original program and reverse engineering](docs/ORIGINAL_PROGRAM.md#the-original-program-is-a-local-reference-not-part-of-the-repository)). The data files are in the repository for now so that the remake can run and so that its tests can compare it with the original; replacing the original artwork with open material is planned as a separate, later project, until the remake needs nothing of the original but a copy that the player already has. If you hold rights to something in this repository and want it removed, open an issue and it will be taken out. Third-party components (SDL2, dr_mp3, Mbed TLS, cgltf, Libre Franklin, Electron, ...) keep their own licences: see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

**The players' maps are not part of that licence either.** `Community-Maps/` holds maps that players of the original game made and shared; each belongs to its maker (the makers were not recorded). [`Community-Maps/README.md`](Community-Maps/README.md) says where they come from, which were repaired and which were left out. If you made one and want it removed, open an issue and it will be taken out.
