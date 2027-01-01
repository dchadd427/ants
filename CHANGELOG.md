# What’s new

Releases are listed newest first. See [CONTRIBUTING.md](CONTRIBUTING.md) for release guidelines.

<!--
Use 5 to 15 lines per entry. The update window shows only For players (1 to 6 bullets) and Fixes. Omit empty sections. Use either the titled heading below or a bracketed version followed by the date.

## vX.Y.Z - YYYY-MM-DD - title

**For players:**
- one bullet: what a player sees or can do now

**Rules / network:** only when the rules or the protocol changed: what, and "network protocol N: a vA.B.C game cannot join"

**Fixes:**
- one line each (optional)

**For operators:** only for what a person who runs a server or the site sees (the administration page, a setting, an environment variable, the database); a release with only such lines has no "For players" paragraph
- one bullet each

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/ed3f1214...b2150865)

Work that is not released yet is written in the same template under a heading that says only "## Next" (no version, no date), above the newest release;
`tools/release.py X.Y.Z "title"` turns that heading into "## vX.Y.Z - date - title" and refuses when there is no "## Next" or it is empty.
-->

## v0.31.0 - 2026-12-31 - CommanderBot Across All Levels, Native Accounts, Play of the Game & SDL3

**For players:**
- **CommanderBot Across All Difficulties & Rated Bot Challenge:** All Easy, Medium, and Hard bots now run CommanderBot (including Commander R5 combat, doorway, and bomb-defusal upgrades and fair 187 micro pacing). Compete in Public or Private **Rated Bot Challenge** matches (`1v1`, `1v2`, `1v3`, and `2v2` with a Hard Bot teammate), browse the redesigned **Top Bot Slayers** leaderboard with Discord avatars, combined team scores, and filters by outcome, mode, format, and map.
- **Native Email Accounts & Discord Linking:** Sign in with email or Discord, verify and recover accounts with branded emails, link or merge email and Discord profiles without losing stats or avatars, and sign out cleanly from Web or Desktop (now using browser-based sign-in on Desktop).
- **Play of the Game Overhaul & Live Tab Scorecard:** Play of the Game now features a smooth loading veil, zoomed camera tracking with stabilized panning, animation-timed slow-motion highlights, and clear event banners. Press `Tab` in matches (or tap the score pill on touch) to view live kills, deaths, ants, hatches, bombs, and fires.
- **SDL3 Engine, Input Controls & Tutorial Upgrades:** Upgraded to SDL3 for smoother desktop and web play, defaulted to **Keyboard & Mouse Only** with a selectable Input Device option (preventing stray rudder pedals/controllers from scrolling lobbies), added Excel-style paint modifiers and multi-tile painting lessons for Bomber, Fire Ant, and Swimmer in the Interactive Tutorial, plus customizable visual styles, individual video controls, and one-tap mobile touch tools and chat.
- **Browser App Install & Lobby Reliability:** Install Ants & Uncles as a web app with crisp adaptive icons, enjoy silent background bundle prefetching in the web lobby, keep true solo matches and post-match scorecards visible in your lobby room, and view persistent global chat replies.

**Fixes:**
- Fixed web fullscreen exits on match start, SDL3 pointer-lock and edge-scroll runaway panning, post-idle cursor spike freezes, and ground shadow refresh when food, bombs, or items change.
- Fixed TREASURE map food placement alignment, homebound workers stalling at busy anthill doorways, Bomber self-traps in clipped bomb fields, lobby card flashes on match start, solo leave pause cleanup, Fog-of-War replay Vision controls when FOW is off, Emoji Picker header wrapping, and Map Maker tool icon contrast.

**For operators:**
- Hardened MariaDB TLS (`verify_identity` / `required` with `ANTS_DB_CA_FILE`), hub admission, nginx headers, and Electron window isolation; consolidated web Docker build layers and added live smoke verification (`tools/check_live_smoke.py`).

## [0.30.7] - 2026-12-22

**For players:**
- **Multi-Tile Paint Overhaul (Swimmer, Fire & Bomber):** Drag-paint multi-tile **Swimmer mud bridges**, sweep large **Fire/Bomb** grids up to 512 tiles in zig-zag rows with anti-trap backing-out, use **Ctrl + Left-Click** to promote the next tile or **Ctrl + Right-Click** to erase a single tile, and override ants mid-food-grab immediately.
- **Native Replays, Ready Nudge & Cleaner 3D HUD:** Desktop replays and live spectating now launch in the native 3D game by default, Ready Nudges trigger a pulsing amber-gold banner and `@mention` chat highlights in native 3D lobbies, Fog of War simplifies to **Off / On (Explored Start)**, and mixed multi-select cards show clean unit summaries.
- **Play of the Game & Tutorial Upgrades:** Play of the Game features a compact top banner, smooth multi-event speed ramps, and a tighter outro; Lesson 1 now walks through setting Anthill **Rally Points** and **Base Queues**.
- **Mobile Virtual Gamepad & Landscape Polish:** Toggleable virtual gamepad in Settings with right-stick panning, context cursors, and Start-button menu support, alongside improved mobile landscape lobby layouts and reduced WebGL2 ant shadow shimmer.
- **Map Maker & Match History Improvements:** Redesigned Map Maker workspace with collapsible palettes and 4-way mirrored brush symmetry, plus fixed **All**-player Match History search and pagination past 50 matches.

**Fixes:**
- Anthill doorway traffic keeps the third entrance lane clear for entering/exiting ants and yields cleanly on head-on transit; moving Base Queue or Rally Point immediately reroutes queued ants.
- Fixed web post-match room drops, dual-client same-account Guest fallbacks, solo-host bot lobby In Match visibility, and Native 3D Back returning to Online Lobbies.
- Bots now dynamically relocate unsafe Base Queues and rally toward active harvests.

## [0.30.6] - 2026-12-21

**For players:**
- **Custom Anthill Rally Points & Base Queue:** Select your anthill to place a custom **Rally Point** (hatch destination) or **Base Queue** (entrance line-up spot up to 4 tiles away) using the new base panel buttons or right-click / Shift+right-click, with automatic snap-to-nearest-walkable-tile and doorway unstuck nudges.
- **Fog of War Memory & Explored Start:** Fog of War now remembers last-seen food and power-ups under the shroud, marks power-up spawns on the Tactical Map, and adds an **Explored Start** option so you can see terrain layout from tick zero while keeping live Fog of War active.
- **Bot Takeover Clarity & Difficulty:** Choose **Easy**, **Medium**, or **Hard** when replacing a disconnected player with a bot, with clear **Continue Without Bot** / **Continue With Bot** buttons, `(Bot)` badges, and map panning while paused.
- **Crisper 3D Visuals & Play of the Game:** Fixed match sun angle eliminates 5-second shadow ticks with tighter dynamic shadows on Desktop and Web, tilted `+62°` 3D Combat Ant belt pickup with crossed back straps and all 12 upright pouches, and `2.8x` close-up `0.35x` slow-motion Play of the Game highlights.
- **Upgraded Lobby, Audio & Skinning:** Redesigned clean room layout (`COLONY SEATS` on top, single map panel), compact half-screen (`960x1080`) split-pane header with draggable Global Chat resizer, 5 selectable lobby sound packs at balanced volume, per-player match launch progress bars, native 3D Ready Up / Unready button, and selected UI skins applied to Match History and inline replays.

**Fixes:**
- Background music continues smoothly across volume slider adjustments and window focus changes.
- Rally Point and Base Queue markers now display cleanly only while your own anthill is selected.

## [0.30.5] - 2026-12-21

**For players:**
- **Play of the Game overhaul:** Expanded highlight clips with close-up camera framing, banner-safe centering, and instant `Space / Esc` skip.
- **Desktop screenshots (`PrintScreen` / `F12`):** Save live PNG screenshots straight to `Pictures/Ants & Uncles` (with a custom folder picker, cursor toggle under **Settings -> Game**, and a remappable hotkey under **Controls**).
- **Clearer mid-match disconnect recovery:** Centered 10-minute reconnect countdown with clickable **Keep waiting**, **Continue**, **Replace with Bot**, and **Leave Match** controls, plus a centered **Match Resuming** countdown.
- **Upgraded 3D visuals & replays:** Redesigned curved 3D Combat Ant belt pickup with rich leather and brass detail, cleaner shadows across flags, ants, and grass, raised overhead plant canopies so ant antennae stay clear, and a mobile replay **Hide Controls** (`H`) fullscreen toggle.
- **Cleaner lobbies & Settings:** Compact `BOT · H / M / E` room badges, reorganized **Game / Controls / Interface** settings menus with stale `NEW` badges removed, expanded **Online Players** tab height, live desktop ping reporting, and zero-unread initial chat history.

**Fixes:**
- Interactive Tutorial resets custom team colors back to Training defaults.
- Removed the stray light streak on Fire Ant special ability casts.
- Minimized or background browser tabs stay connected in Online Players without flapping.
- Updated Match Setup prompt to `"Press START MATCH when all players are Ready."`

## [0.30.4] - 2026-12-20

**For players:**
- Hard bots avoid getting trapped, sending lone attackers into danger and crowding entrances. They also make better decisions about when to hatch ants.
- In 3D, swimming ants are easier to target with abilities. Power-up hats, obstacle sizes, shadows and close-up health bars are clearer. Attack alerts account for what your camera already shows.
- Compact lobbies show who is playing, remind guests to ready up and flag games without teams. You can change seats for a rematch. Notifications appear at the bottom right.
- Use custom emojis in chat and reactions, control their animation in Interface settings and use your microphone in desktop chat.
- Watch live matches and replays inside the Hub. Spectator names appear once, and Follow and Vision controls sit together.
- Hosts can manage seats from the three-dot menu. Moderators can act on guest accounts, and removed players get a clear notice.

**Fixes:**
- Desktop windows stay on screen, the launch splash draws cleanly and the cursor stays visible in menus. Web players get a warning about duplicate tabs and a prompt when a newer version is available.

**Details:** [commits](https://github.com/dchadd427/ants/compare/v0.30.3...v0.30.4)

## v0.30.3 - 2026-12-19 - Hard Bot Fire Ant and Comeback Fixes

**For players:**
- **Smarter Hard Bot Endgames:** Hard Bot Fire Ants now return home to defend instead of freezing idle when a sabotage run aborts, and trailing Hard Bots commit to late-game comeback rushes (`#219`, `#382`).

**Fixes:**
- Hard Bot Fire Ants now return home to defend instead of standing idle in the open when a sabotage run aborts, and trailing Hard Bots now commit to late-game comeback rushes (`#219`, `#382`).

**Details:** [commits](https://github.com/dchadd427/ants/compare/v0.30.2...54c68cc8c)

## v0.30.2 - 2026-12-17 - Golden-Glass Chat Emojis and Brand Icon Refresh

**For players:**
- **Animated Golden-Glass Chat Emojis:** Added the 24-icon custom Ants Pack across shared chat, reactions, and `:shortcode:` autocomplete with subtle hover/click motion and local animation controls (`#344`).

**For operators:**
- Switched repository license to All Rights Reserved (Source-Available) (`#310`).
- Cache-busted the 3D brand app icon (`#304`).

**Details:** [commits](https://github.com/dchadd427/ants/compare/v0.30.1...dde3dae64)

## v0.30.1 - 2026-12-17 - Combat Alerts, Spectator Solo Vision, 3D Power-Ups, and Smarter Bots

**For players:**
- **Minimap Alerts, Radar & 3D Power-Ups:** Added minimap attack pulses, alert audio, `Space` jump, a Painted Cartography radar, new 3D power-ups with HUD badges, and new app icons.
- **Spectator Solo Vision, Director & POTG:** Added per-player Fog-of-War Solo Vision, Auto-Follow **Lock Camera**, and restored **Watch POTG** with an auto-play toggle.
- **3D Anthill, Fire Ant & Smarter Bots:** Added headfirst anthill Enter dives and backwards Hatch, updated Fire Ant sunbeam and red extinguisher VFX, improved Hard Bot mud-humping and Mode 187 aggression, and expanded bots to 420 names.
- **Lobby, Ping & Settings:** Upgraded Live Now cards, added **FOW ON/OFF** badges, mobile/menu ping (`ms`), instant guest name sync, protocol prompts, shared tie ranks, and cleaner Controller/Client settings.

**Rules / network:** network protocol 37: a v0.30.0 game cannot join (replay rules 25-27: Fog-of-War Thief raids ignore unseen fire walls and ants attack enemies along own-anthill SW/S borders).

**Fixes:**
- Fixed multi-tile Fog-of-War prop slicing, shrouded enemy fire walls, 3D reticle jitter, solid prop footprints, anthill shadows, Win11 Print Screen, Match History filter reset, and multi-tab false **Signed Out** states.

**For operators:**
- Added release-gated `live` branch promotion (`#206`), removed legacy Compose files (`#202`), and added `docs/BRAND_GUIDE.md` (`#286`).

**Details:** [commits](https://github.com/dchadd427/ants/compare/95598c2d0...8a49e8b6a)

## v0.30.0 - 2026-12-16 - Smarter Hard Bots, Gamepad & Touch Polish, Hub Social, and Guided Windows Setup

**For players:**
- **Smarter Hard Bots & Fair Teams:** Upgraded Hard Bots with Round 5 survival, fire-ant stun-cancel, active siege defense, fair Fog-of-War scouting, virtual camera attention, balanced auto-bot teams, and opt-in mid-match bot takeover for dropped players.
- **Gamepad, Mobile Touch & Group Controls:** Added full Gamepad/Controller support, single-finger spectator/replay panning, visible disabled countdown touch keys, and group special commands for Thieves, Fire Ants, and Bombers.
- **Hub Social, Rejoin & Live Info:** Added chat reactions, guest whispers/invites, `/pin`, live **Paused** badges, 60s solo pause cleanup, cross-device Rejoin Match prompts, spectator anthill egg counts, online host countdown setting (default 10s), and reskinned `/changelog`.
- **3D Engine & Windows Setup Wizard:** Made 3D the unconditional default with tear-free desktop VSync and switched the Windows installer to an assisted wizard with folder picker, individual shortcut toggles, and finish launch choice.

**Rules / network:** network protocol 36: a v0.29.0 game cannot join (replay rules 22-24: cleared absent-team anthill footprints and holding ants route home after CantGo).

**Fixes:**
- Fixed desktop music on direct launches, `settings.ini` persistence, melee click-box Attack priority, web countdown pointer lock, instant lobby dropdown commits, uniform lobby tile heights, Mode 187 labels, spinning power-up shadows, ping parity, and background-tab ping spikes.

**For operators:**
- Added Phase 2 dynamic shard aggregator and S3 replay sync (`#34`), Admin Active Rooms force-close (`#87`), persistent Discord bridge AI audit log (`#92`), 60s hub join/leave startup grace (`#179`), content-hashed web CDN assets (`#123`/`#198`), `--bot-trace` telemetry (`#166`), and CI cache-poisoning hardening (`#171`).

**Details:** [commits](https://github.com/dchadd427/ants/compare/c4397316e...4cfea69e3)

## v0.29.0 - 2026-12-15 - Tactical Fog of War, Live Match Stats, Locked Launch Sync, and Polish

**For players:**
- **3-State Tactical Fog of War:** Upgraded Fog of War to Unexplored, Explored Shroud (dimmed terrain and last-seen landmarks), and Active Vision across the 3D view, radar, lobby setup, and replays.
- **Locked Launch-Sync & Live Match Stats:** Added a read-only **Waiting for players to connect** handoff screen with live seat status, live match stat popovers, live `187` scores, and clickable spectator player focus.
- **Players List & Conveniences:** Listed each online guest individually in the Players sidebar, added **Start with Windows** in desktop Settings, and added **Copy Link** on Match History entries.

**Fixes:**
- Fixed invisible blocked tiles from orphaned Block-4 waypoints across all terrain on `TREASURE.LVL` and 100+ community maps (replay rules 20/21), plus Combat Ant hitbox, selection bracket, and 3D shadow/movement sync.
- Fixed macOS HiDPI floating text scaling and steal score-down SFX timing; switching browser tabs or minimizing the window no longer stops or restarts match music.
- Fixed Firefox pointer-lock mouse/wheel coordinate drift and browser lobby update prompt behavior.

**For operators:**
- Added multi-threaded room simulation (`--sim-threads`), Phase 2B worker Compose (`docker-compose.worker.yml`), admin lobby chat deletion, Discord bridge forum replies and channel disallow list (`#64`/`#78`), security and Dependabot hardening (`#66`/`#114`), and faster CI (`#67`).

**Details:** [commits](https://github.com/dchadd427/ants/compare/da0b79118...9e754b226)

## v0.28.0 - 2026-12-15 - Desktop Polish, On My Way Ping, Lobby Audio, and Discord Join

**For players:**
- Added an **On My Way** 5th tactical ping to the radial ping wheel, a branded Electron launch splash screen, clickable footer version updates, and default-browser Legal links.
- Added configurable lobby notification sounds, a UI volume slider, a unified Discord profile card, chat lobby tiles, an Advertise Lobby button, and Discord Rich Presence **Join Lobby** / **Watch Live** buttons.

**Fixes:**
- Fixed Electron Map Maker white screen (scoped CSP `frame-ancestors`), Check for Updates hanging on "Checking for updates...", and Print Screen / Snipping Tool zoom and stale countdown frame glitches.
- Fixed stuck `PLAYING` presence, Firefox/Safari cursor lock, Selected Map clipping, launch flicker, and bot seat-swap issues.

**For operators:**
- Added Phase 2A multi-shard directory and drain-aware placement (`ANTS_SERVER_SHARDS`), renamed the stack web service to `ants`, and resolved production CodeQL and Dependabot alerts.

**Details:** [commits](https://github.com/dchadd427/ants/compare/cfb6aea47...44f9369c8)

## v0.27.4 - 2026-12-12 - All Active Lobbies, Presence Cleanup, and Direct Desktop Updates

**For players:**
- Every active public and private lobby (including full, starting, and rematch-reserved rooms) now appears in the lobby list, while private room codes and non-host names stay hidden.
- Desktop app updates and download links now point directly to `dchadd427/ants` Releases so future updates arrive directly from the main repository.

**Fixes:**
- Cleared stale `WAITING` and `PLAYING` player presence statuses when leaving a lobby, finishing a solo match, or failing to join a room.
- Disabled Join and skipped Quick Join on full, private, starting, or rematch-reserved lobby cards.

**For operators:**
- Added Phase 1 load-balancing support: `ants_server` `/healthz`, `/readyz`, and graceful drain (`POST /drain` + `SIGUSR2`), deep `/hub/healthz?deep=1` with trusted-proxy reserve slots, threaded `imgconv` `/health` + `SIGTERM`, configurable nginx upstreams/DNS/proxy presets, `/ws/<shard>` routing, `docker-compose.scale.yml`, `docker-compose.staging.yml`, and `docs/LOAD_BALANCING.md`.
- Enabled GitHub-hosted CodeQL analysis, contributor templates, and direct desktop installer publishing to `dchadd427/ants`.

**Details:** [commits](https://github.com/dchadd427/ants/compare/3ab90c9c2...cfb6aea47)

## v0.27.3 - 2026-12-11 - Full-Quality Web Ground, Base Shadow Tracking, Mac Settings Sizing, and FPS Limit Sync

**For players:**
- Web `High` and `Ultra` now render the live PC-quality procedural ground with 3D bump normals, while `Medium` adds sharp micro-grain and bump lighting over fast pre-baked chunks.
- Swapped the lobby chat attachment button icon to a `+` symbol ready for future attachment types.

**Fixes:**
- Fixed ants entering or exiting the anthill leaving their shadow stuck partway through the animation.
- Fixed the in-game Settings menu sizing on macOS Retina displays so it keeps comfortable breathing room instead of filling the entire window.
- Fixed the Frame Rate Limit setting resetting on the next match or spectate in the desktop app.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/4e85fcf5a...776bf820e)

## v0.27.2 - 2026-12-10 - Fresh 3D Ant Models, Shadow Panning Fixes, and Mobile UI Polish

**For players:**
- Desktop installers now bundle freshly regenerated 3D ant model packs with team-tinted mandibles, antennae, and legs (no longer flat black).

**Fixes:**
- Fixed WebGL2 shadow pop-in while panning on mobile and eliminated temporary ghost shadows left behind by ants carrying food.
- Fixed the replay activity sparkline overflowing the top of the dock bar in horizontal landscape mode.
- Made lobby chat placeholder text adapt cleanly to narrow mobile portrait screens without clipping.
- Preserved continuous 3D zoom level across display aspect/resize transitions.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/dce4bc4e3...6f2049504)

## v0.27.1 - 2026-12-10 - Match History Filters, Inline Update Restart, and Profile Name Fix

**For players:**
- **Match History custom filters:** Filter matches by **All**, **Real Players**, or **Bots Only**, search by player name or map, and filter/sort by Mode, Format, and Sort order (`Newest`, `Oldest`, `Highest Score`, `Most KOs`, `Longest`, `Most Watched`).
- **Inline Restart & Update in Settings:** Checking for updates inside **Settings → Client Updates** now shows an inline **Restart & Update** (or **Download Update**) button right in the card once ready.

**Fixes:**
- **Settings → Profile & Updates** now shows your signed-in profile name instead of a `Guest NNNNNN` placeholder when signed in with Discord.

**Details:** [commits](https://github.com/dchadd427/ants/compare/b053199ec...main)

## v0.27.0 - 2026-12-10 - Shared Ambience & Replay Team Colors, WebGL2 Dynamic Resolution + FSR 1, Electron 45, and Security Hardening

**For players:**
- **Host-shared ambience & custom team colors in replays:** The lobby host now picks the match ambience for all players, and both custom colony colors and match ambience are saved inside `.antsrep` replays and live spectate.
- **WebGL2 performance upgrade:** Added dynamic resolution scaling (0.60x–1.00x targeting 12–14 ms GPU) with single-pass AMD FSR 1 upscaling, VRAM-budgeted MSAA, smoother panning (2-chunk/frame bake cap, 1-chunk prebake ring, per-layer mipmaps, static shadow pan caching), and CPU + per-pass GPU timing readout.
- **Mobile & desktop chat improvements:** Mobile virtual keyboards no longer hide the chat composer, chat inputs auto-grow for multi-line messages, `/bots` replies display cleanly, and the mobile **Games** tab shows an active games badge.
- **Desktop client & security upgrades:** Upgraded Electron to v45 (clearing all runtime CVEs), added external-link host confirmation dialogs in the desktop app, strengthened desktop OAuth sign-in warnings, and restored **Legal · Privacy · Terms** links across the lobby, welcome card, and settings.

**Rules / network:** network protocol 35 (adds host-shared ambience and packed custom colony colors to rooms, starts, rematches, and replays): a v0.26.0 or older game cannot join.

**For operators:**
- Isolated `ants-server` and `ants-hub` onto a dedicated `ants-internal` Docker network, stopped logging newly generated control secrets, dropped `'unsafe-inline'` from the game page CSP, enabled Linux Release binary hardening flags, and added `/hub` to Dependabot.

**Details:** [commits](https://github.com/dchadd427/ants/compare/ce5d282c7...main)

## v0.25.0 - 2026-12-10 - Neutral Map Bombs, 3v1 Teams, WebGL2 Sharpness, and Lobby Polish

**For players:**
- **Pre-placed map bombs are now neutral:** Pre-placed bombs in community maps (such as `BoMbZ AwAy PoPcOrN.lvl`, `Bombz Away.lvl`, and `POPcOrN.lvl`) load as neutral hazards so ants walk straight through them without "Can't go" refusals, while player-planted bombs are still avoided by teammates.
- **3v1 team support:** Lobbies and matches now support up to 3 players per team for asymmetric 3v1 matchups.
- **Hold `Tab` scoreboard:** Hold `Tab` during a match or replay to quickly view player names and scores.
- **WebGL2 visual sharpness & performance:** Upgraded browser 3D rendering to 1:1 native canvas resolution with MSAA, full desktop 3D models, optimized shadows, and Early-Z depth pre-pass.
- **Chat, lobby & desktop polish:** Added mobile long-press message actions, a full 879-emoji picker with voice-to-text, a vertical ping column, online guests count, hover-twitch fixes, and console-free native launch on Windows.

**Rules / network:** pre-placed map-file bombs load with neutral owner (`255`) under replay rules 18 (original game) and 19 (187), with older replays (rules 5 to 17) still playable bit-identically; network protocol 33: a v0.24.5 game cannot join.

**For operators:**
- Cleaned up the admin player list for easier moderation.

**Details:** [commits](https://github.com/dchadd427/ants/commits/main)

## v0.24.5 - 2026-12-09 - Stability, Performance, and UI Polish

**For players:**
- Unified the site top navigation bar across Play, Matches, Replays, and Admin pages with deep links into Settings and Profile, plus a compact 54px mobile portrait top bar with a slide-down hamburger menu drawer.
- Simplified the Video resolution picker to clean aspect-matched height tiers (`Auto (Native)` plus `720p`, `900p`, `1080p`, `1440p`, and `4K`) and persisted web game settings reliably across sessions.
- Replaced themed lobby names with a clean numerical 25-room pool (`Lobby #1` through `Lobby #25`) with live sidebar ping telemetry and synchronized lobby team colors across desktop and web clients.
- Accelerated 3D terrain rendering in WebGL2 and native OpenGL using a GPU color lookup table, pre-baked per-chunk land albedo textures, and WebGL2 fill-rate optimizations, and anchored rain and lightning weather effects cleanly to world space.
- Added Lesson 9 (Teammate Pings) to the Basic Tutorial track to teach quick ping and radial tactical callouts alongside an AI ally, and added direct `Ants` Desktop and Start Menu shortcuts in the Windows installer.

**Fixes:**
- Fixed web replay and mapmaker map path resolution, popup audio handoff, and Leave Game confirmation handling in browser matches.
- Fixed intro music bleeding into active matches, replay scrub and embedded iframe audio overlap, and Web Settings Controls clipping with a clean single-column keybind layout and `Reset zoom` label.
- Fixed Electron desktop Discord avatars (eliminating sidebar flicker and stale failed-image retries) and bundled 3D model packs cleanly without compressed duplicates.
- Fixed unsigned macOS auto-updater fallback (offering a direct Download Update action) and resolved Name-Sheet and Guest-Welcome modal clipping.

**Details:** [commits](https://github.com/dchadd427/ants/commits/main)

## v0.24.4 - 2026-12-08 - Web player quality, scaling, FPS, and modular top bar

**For players:**
- Browser games now use the shared lobby top bar with a non-blocking Leave Game confirmation window so you do not accidentally drop out of a match or waiting room.
- Added a Render resolution picker (`Auto (Native)` plus 18 standard and ultrawide presets) and desktop-parity Graphics quality (`Ultra` / `High` / `Medium` / `Low`) with GPU auto-detection and a notice when running in software rendering.
- Improved browser 3D frame rate and responsiveness with faster terrain rendering, cleaner audio mixing, and crisp HiDPI graphics.

**Fixes:**
- Fixed HiDPI canvas scaling, hover targeting, and `Escape` fullscreen exit so the game view stays aligned across window resizes and fullscreen toggles.
- Fixed the top-bar options button in replay mode and restored consistent top-bar styling across desktop screen sizes.

**Details:** [commits](https://github.com/dchadd427/ants/commits/main)

## v0.24.3 - 2026-12-03 - 3D model downloads and matte ant finish

**For players:**
- The 3D showcase pages now offer single-model `.glb` downloads and `.zip` bundles of the ant and map item models.
- The 3D ant models now use an organic matte-satin finish for chitin and gear materials.

**For operators:**
- Sped up the self-hosted `ants-ci` test workflow with 12-core utilization, finer mutant sharding, and updated suite weights.

**Details:** [commits](https://github.com/dchadd427/ants/compare/b4dfd0be...22a82fd2)

## v0.24.2 - 2026-12-03 - Smarter Hard bots in Highest Score

**For players:**
- Hard computer players in Highest Score mode now pick smarter fights, stop feeding ants one by one, protect workers when low on ants, guard their hill against thieves when fire walls are down, prioritize clearing fire around their own hill gate, and help teammates when allies are attacked.

**Fixes:**
- Hard computer players no longer strand swimmers on water-ringed fire power-ups.

**For operators:**
- Updated pinned Docker base images.
- Added desktop release packaging and the public release workflow for downloadable builds.
- Added a helper (`tools/post_whats_new_discord.py`) to post player-visible release notes to Discord `#whats-new`.

**Details:** [commits](https://github.com/dchadd427/ants/compare/5f86cdde...d3d0dad1)

## v0.24.1 - 2026-12-02 - Computer players stand around less

**For players:**
- A computer player that brings food or stolen loot near its hill, where it stops while nobody is going in, now sends it in within a few seconds (longer for easier computer players) instead of up to 45.

**Fixes:**
- A computer player no longer thinks it is stuck, and gives up its raids for minutes, after clicking quickly or again and again on an ant that cannot move.
- The front page no longer has its hidden box of screen numbers, and the installed app no longer lists "Screen numbers".

**For operators:**
- The 3D showcase pages at `/test_3d/` (the ant models, the 216 map items, the PBR map demo and the audio comparison) are served again from the web image.

**Details:** [commits](https://github.com/dchadd427/ants/compare/6942f705...101f1a72)

## v0.24.0 - 2026-11-29 - Every ping shown, no more side channels

**For players:**
- The countdown card and the list of connections of a match now say "server" and that person's round trip to it for every person in the match, not only for you; a computer player has its level and no number.
- The Room has no "Direct connection" switch any more, and the page of the legal notes no longer has a panel for the players' channels: the game never opens a channel to another player, only to the server.
- The GitHub and Feedback links of the site and the license links of the Legal page now lead to the game's public repository, and the What's new page no longer links to lists of commits.

**Rules / network:** network protocol 31: a v0.23 game cannot join (the version is refused with the usual message). The hints (orders sent to the other players ahead of their turns) and the channels between browsers are gone, the server measures each person's round trip and tells the room (new message `Pings`); the turns, the hashes, the rules and the records are as they were.

**For operators:**
- The comparison switches of the game are gone: `--prediction off` and `?prediction=off`, `--others predicted` and `?others=predicted`, and `--glide on` and `?glide=on`. The game always predicts your own orders in a match of the network, draws the other players' ants from the confirmed game and draws every ant where the game has it; an old command line or page address that still names one of them works, and the switch changes nothing.
- The relay for the players' channels is gone: the `ants-turn` service and its profile, its image, `ANTS_TURN_*`, `--turn-host`, `--turn-port` and `--address-relay-per-hour` of the server; the stack and the server no longer read them (a server command line that still names one of the options is refused as an unknown option), and the relay's ports can be closed.
- The game's `--direct`, `--no-p2p` and the page's `?p2p=off` are gone with the channels: an old command line or page address that still names one of them works, and the switch changes nothing.

**Details:** [commits](https://github.com/dchadd427/ants/compare/c2ff0594...ddedc640)

## v0.23.2 - 2026-11-28 - No more sliding ants

**For players:**
- Ants no longer slide around after quick re-orders: every ant, yours and the others', is drawn exactly where the game has it (the sliding is off; the page's `?glide=on` brings it back for a comparison).

**Details:** [commits](https://github.com/dchadd427/ants/compare/d62e680f...c6b4b20a)

## v0.23.1 - 2026-11-28 - Times in your own time zone

**For players:**
- **Every date and time is in your own time zone, on a 12-hour clock.** The times and day dividers of the chat, the match history and the replay pages, the Map Maker's lists, the build's time in the Menu, and the date of your nickname follow your browser's time zone and always show AM or PM, whatever language or clock setting your device has.

**For operators:**
- The admin page shows every moment (its lists and logs, the Status card, the matches that run, the next and last start of a schedule) in the viewer's own time zone on a 12-hour clock, not in Pacific time. The Analytics tab does too for its moments (when the counter began, the last event, "Updated"); its days stay Pacific days, because the hub keeps one sum for each Pacific day and no hour of an event, and the chart, the table, the range and the list of errors now say "Pacific time". A schedule's times of the day are still the Pacific clock (the server follows the change between standard and daylight time) and are written and typed in 12 hours ("6:30 PM").

**Details:** [commits](https://github.com/dchadd427/ants/compare/f1972e96...d17156a8)

## v0.23.0 - 2026-11-28 - Your own ants stay where you sent them

**For players:**
- An ant that walks and is given a new order no longer hops by up to half a tile in the picture: the game puts it on the middle of its tile at once, as the original does, and the picture now carries it there in a moment instead of jumping, for your own ants and everybody else's, in a game on one computer and online. Your own ants no longer slide back after you give an order. The game tells the server which tick it applied the order at and the server runs it there: at round trips of 0 to 210 ms with jitter, orders that were corrected fell from 20 - 67 % to under 3 %. An ant that walks on after a new order waits where it was drawn until the game's ant has caught up, instead of stepping back.
- In a match the chat, the score labels and the countdown card show your name without the clan tag, so a long name fits (the tag stays on the results and on the pages); a name that still does not fit its score label is set smaller (14, then 12, then 10 pixels) before any of it is cut.
- **A settings menu in the game itself.** In the desktop game, Esc (when there is nothing to cancel), Ctrl+O and the Options button open a menu drawn in the game's own clay and steel, with the same sections and rows as the browser's: Sound, Video, Controls, Game and the new Quick Chat. The original's options window is gone, and every setting it had is a row of the menu with the same name and numbers. **Quick Chat.** The four texts that F9 to F12 say are edited in the menu's new Quick Chat tab (in the browser too, where a phone's own keyboard opens for them). **Show FPS.** The frame rate and its graph in the corner are now a setting in Video, off by default (the version stays; `--show-fps on` for one run). With it off, the ping takes the frame rate's place beside the version.

**Rules / network:** network protocol 30, a v0.22 game cannot join: an order carries the tick it was applied at, which the server seals it into when still open (at most 0.8 s ahead) and answers.

**Fixes:**
- A recording or a live match that you watch has no chat to write in any more (the input box is covered and the Send to buttons are gone; the players' lines stay readable): what a watcher typed showed in its own log under the name of the first player, and went nowhere else. The ants' heads in the ranked rows of the results screen are no longer cut off at the top of their feelers on large screens.
- The activity curve above the timeline now shows in the replay on a match page too, as on the replay's own page.

**For operators:**
- Analytics: the image's build got no country list (db-ip.com answers 403 to Python's own client name); it now names itself, tries this month and the one before, and logs which list it has ([how](docs/ANALYTICS.md#the-country-list)). Analytics: the browser's `ResizeObserver loop` notes are no longer counted as page errors ([list](docs/ANALYTICS.md#what-is-not-counted-as-an-error)). Analytics: a proxy that passes no `X-Forwarded-For` makes every visitor the proxy's own address; the hub now logs it and lets that address make more than a household's 50 new visitors a day ([how](docs/ANALYTICS.md#the-door)).

**Details:** [commits](https://github.com/dchadd427/ants/compare/2104634d...26a6dddb)

## v0.22.3 - 2026-11-27 - Tags any time, nicknames once a day, web logs kept 14 days

**For players:**
- **Names: tags change any time, nicknames once a day.** A tag can now be changed as often as you like (it waited a day before, and a change of capitals counted). A nickname changes once every 24 hours after the first (it was once in 30 days), and the old one stays yours for 7 days (it was 30), so that nobody takes it to pass for you. Someone who changed their nickname within the last 30 days may change it again 24 hours after that change.
- The 3D ant test page /test_3d is gone.

**Fixes:**
- In Home's "Your name" sheet, a box that you are typing in is never locked, so erasing the text of a box no longer closes the phone's keyboard: when the nickname changed lately, the line still says when it can change again and Save stays off, but you can keep typing or type your old nickname back.

**For operators:**
- The web server's logs (access and error, which name the visitor's address) are deleted after 14 days, as the Legal page says: nginx writes them in `/var/log/ants/` and the image cuts them (`docker logs ants-beta` shows no request; [how](docs/BUILD_AND_RUN_DOCKER.md#what-the-images-nginx-sends-checks-and-logs)).
- The hub holds a name that was given up for 7 days, no longer 30: the first time it opens a database that the earlier hub made it cuts the holds it finds to 7 days from the day each name was given up (a note in `meta` says that it is done), and a `you` frame no longer has `tagfree`; the table `nicknames` keeps its column `tag_at`, which nothing writes or reads any more ([`docs/HUB_NICKNAMES.md`](docs/HUB_NICKNAMES.md#the-rules)).

**Details:** [commits](https://github.com/dchadd427/ants/compare/f3ed14f2...1177b255)

## v0.22.2 - 2026-11-27 - Other players' ants drawn smoothly, site analytics

**For players:**
- Other players' ants no longer rubber-band in network matches: those of other people and of computer players are drawn from the confirmed game, a moment behind your own and never corrected. Your own ants still answer a click at once. `?others=predicted` on the game page's address brings the old picture back, to compare, until v0.22.3 at the latest.
- The Legal page has a new part, "Counting visits": no cookie and no address kept, and a browser that asks not to be tracked is counted as one visit and its country.

**For operators:**
- The admin page has a new tab, **Analytics**; the hub has a door for it, `POST /hub/a`, and a file, `analytics.db`; `ANTS_HUB_ANALYTICS=off` switches it off. The hub's image fetches a DB-IP country list when built: pass `ANTS_GEO_MONTH` once a month. The counter keeps no time finer than the hour and names a referrer only by its registered name (and in the permanent totals only when 3 visitors came from it); a day keeps at most 30,000 events, one address range makes at most 50 new visitors a day, and `analytics.db` is limited to 64 MiB as `hub.db` is ([`docs/ANALYTICS.md`](docs/ANALYTICS.md)).

**Details:** [commits](https://github.com/dchadd427/ants/compare/b599b261...0e6b3b26)

## v0.22.1 - 2026-11-27 - Smoother ants online, fewer freezes, Show ping

**For players:**
- **Show ping.** A new setting in the Video tab of the settings menu, off by default: switched on, the corner of a network game shows "ping NN ms" above the frame rate, and a click on it opens the list of connections as before. Off, the corner is the frame rate and the version only. The corner no longer shows "delay". On the desktop it is `show_ping=on` in the settings file or `--show-ping on` for one run.
- **Tags keep your capitals.** A tag is now shown the way you type it ("[Ant] Zoe", "[aNt] Zoe"), no longer turned into capitals. The checks still read it in capitals (reserved, staff and rude words), tags that are already set stay as they are, and changing only the capitals counts as a tag change, so it waits a day like any other.
- Smoother ants in network matches: a corrected ant moves at a walk's pace at most.

**Fixes:**
- Fewer short freezes in online matches: the server no longer lists its whole folder of replays in one go after every match it keeps, and starts the matches of computer players in a quiet moment while people play.

**For operators:**
- The log tells a slow pass of the server's main loop (over 25 ms) in one line with where its time went, `slow pass: 36.0 ms (rooms 5.1, store 21.0)`, at most one line in ten seconds ([`docs/SERVER.md`](docs/SERVER.md#the-slow-pass-log)). The replay store's look at its folder runs in 2 ms slices, and its own saves and deletes no longer call for one ([`docs/SERVER_REPLAYS.md`](docs/SERVER_REPLAYS.md)).
- For search engines the game page now names `/play` as its address (it still says `noindex`, so no `/play?...` address is listed), and a `.txt` file of the site, such as the licence text of the front page's font, sends `X-Robots-Tag: noindex` ([`docs/BUILD_AND_RUN.md`](docs/BUILD_AND_RUN_DOCKER.md#search-engines-and-share-cards)).

**Details:** [commits](https://github.com/dchadd427/ants/compare/bb9239fc...f3e8fea2)

## v0.22.0 - 2026-11-26 - Nicknames, tags and guest names, a welcome for guests, a better Play of the game and Fill a box

**For players:**
- **A better Play of the game.** It is now one player's best 10 seconds: 10 points a kill, more for knocking a player out, saving your hill from a Thief, stopping a Thief with loot and wiping out a whole group. The card says it ("Gory: triple kill in 8 seconds", "saved the hill").
- **Fill a box in the Map Maker.** A switch under the Objects, Food and Ants tools: drag a box and it fills with every cell, every other cell, every Nth row or column or a random pattern, as one Undo step. Water, rock and things in the way are skipped and counted; one fill puts at most 250 ants. An AI that you connect has it too (`fill_area`).
- **Nicknames, tags and guest names.** Log in and choose a nickname (3 to 16 letters and digits, yours alone) and, if you like, a tag ("[ANTS] Zoe") on one sheet, Your name, from the name in the chat menu. The chat, the Players list, the rooms, the results and the match history show it; finished matches keep the names they were played with. A guest can type a name too: it shows as "Wren (Guest)" and stays in this browser. Latin (with Vietnamese) and Cyrillic letters work. **A welcome for guests.** The first time you open Ants & Uncles without logging in, a card offers Sign in with Discord to chat, Set a display name if you do not want to chat, or Not now. It does not come back once you answer it, set a name or log in. **Long names fit.** The results show an alliance on two lines when its names are long, and a long name ends in dots in a room and on the countdown card.
- **The Games list fills itself with Open lobby cards.** As many as the window has room for with nothing to scroll (more on a tall window, none when real games fill the list), and the dashed plus on a card hosts a game, the same as Host here.

**Rules / network:** network protocol 29 (a name is UTF-8, and a name that is not a guest's carries a signature of the chat service): an older page or game cannot join a room of this version, so reload the page. The rules and the recordings are unchanged.

**Fixes:**
- The live match cards of the Games list and their scoreboard name a computer player "Kit (bot)", never with its level. A connected AI's `put_ants` puts the ant type that it names, and `get_region` names the types right (they were mixed up: asking for a combat ant gave a bomber, and a swimmer gave a combat ant).

**For operators:**
- Moderators have `/rename NAME`, which takes a nickname and a tag away. The key `ANTS_ADMIN_GATE_SECRET` also signs the pass of a name: with it the game server keeps a nickname only when the hub signed it (without it names are checked as before). The hub adds its tables `nicknames`, `nick_hold` and `login_claim` and the column `lines.tag` by itself.

**Details:** [commits](https://github.com/dchadd427/ants/compare/7e54f31a...8f1fafc9)

## v0.21.6 - 2026-11-26 - Live scores, open lobbies, Top Thief and bots that fight for the flower

**For players:**
- **Top Thief** replaces Biggest raid on the results screen: the player with the most raids whose loot got home. 187 keeps Last stand.
- **Games list.** Dashed Open lobby cards fill the empty places (Host here), and a live match shows its scores in a strip that opens a scoreboard.
- **Copy link on a phone.** A live view and a replay have the button in the top bar on a phone now (a share symbol, 44 px; on a computer it says Copy link as before). It opens the phone's share sheet where there is one, otherwise copies the match's address and says Copied!. The bar shows Matches and Full instead of All matches and Fullscreen on a narrow phone, so that all five buttons fit in one row.
- **Kills first on the Podium.** The results show Killed before Lost (then Hatched), for the winner and for each of the other players.
- **Computer players fight for the flower and get stuck less on ISLANDS.** Hard bots strike at the ants of other teams that wait with them at a flower's strip when they have the edge, and win more of the flower's power-ups (ISLANDS: 3.3 a bot and match against 2.9). An ant with food or loot that meets another team's ant at the one tile of a bridge's landing steps back and lets it pass, and an ant that holds a load far from home gets its bridge from one Swimmer. Standing on a power-up when hurt and fighting only with an edge were built and measured too; they did not win, so they are off. Bots only.

**Fixes:**
- On a phone, a live view's "Jump to live" no longer covers the clock beside the play button: the clock keeps its room, the button goes under it when the row is short, and Picture sits beside the camera button. The speed buttons and Picture are 44 px high.
- The menu's "players online" counts the same people as the Players list, not only those in a room or a match.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/717a2ef9...af4a8282)

## v0.21.5 - 2026-11-24 - The Podium results, messages on phones and smarter bots

**For players:**
- **Computer players stand idle less.** On ISLANDS Hard bots take the Thief and Fire hats and dig to a rival's hill to steal; at every level ants that meet on a bridge sort it out. Bots only.
- **A new results screen.** With the New HUD the end of a match is a page that fits any window or phone: Victory! or Defeat, the winner and the others ranked, the damage, three honors and a Play of the game, with Watch on the desktop. "All stats" opens every player's numbers and "Back to results" returns (the arrow keys work too).
- **You choose after a room's match.** The results of a match that began in a lobby room have two buttons, "Back to the room" and "Back to Ants & Uncles", and wait until you press one.
- **Messages are under the bell.** The bell's list has two tabs, **Alerts** and **Messages** (your conversations, with a count on the tab), and the bell's number counts both, so your messages are one press away from every view and every size. A conversation opens from there: its arrow comes back to the Messages tab and its X closes everything. The Messages button of the chat is gone. The messages and their report card have the site's own look (the dark panels, green frames and steel buttons) instead of indigo.

**Fixes:**
- Private messages on a phone: the conversation is a sheet that follows what you can see, so with the keyboard open the field sits just above it, the head with the name and the X stays on the screen and the messages fill the room over the field. The X, the arrow, Escape, a pull down on the head and the phone's Back button each close the sheet and leave you on the page where you were, not on the bell's list.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/df4b4255...36deb771)

## v0.21.4 - 2026-11-24 - Special ants on the match page, What's new fits a phone

**For players:**
- **Special ants on a match's page.** A new section under the Scoreboard shows what each type of ant did: a card for each type that somebody had (Swimmer: bridges built and taken down; Fire Ant: fires lit and put out; Bomber: bombs set, defused and gone off; Thief: raids that brought loot home, "5 of 8", and the loot), and a card for food and fighting. A type that nobody used is left out with one line. Bombs set, Defused and Fires lit moved there from the Scoreboard. A match played before this release shows what was counted then (no bridges, fires put out or loot).

**Fixes:**
- On a phone, the "What's new" window fits the screen, so its Close button is no longer below the bottom of the page.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/3430f45a...e6b312bf)

## v0.21.3 - 2026-11-24 - Follows, private messages, replay likes and the activity curve

**For players:**
- **Where the action is, on a replay.** A soft curve over the replay's timeline shows the fights: deaths most of all, then bombs, thefts, fires and hits. On a computer it shows while the pointer is over the timeline, with the time and what happened ("2:41 · 3 deaths, 1 bomb"); on a phone it is always there, faint, and solid under your finger. The timeline has a row of its own on a computer now, as wide as the picture. Matches played before this version show a curve of their deaths alone.
- **Plays and likes of replays.** A replay counts as played after 10 seconds of playing (pauses do not count), once a day in a browser. The list of matches and a match's page show how often it was played and how many people like it; a logged-in person taps the heart to like and taps again to take it back, and nobody sees who liked. New sorts, **Most watched** and **Most liked**; the Sort box is wider so no name is cut. Not logged in, a tap on a heart says "Log in to like a replay."
- **Follow** a player from the same menu (or **/follow NAME**): a **Following** tab in the players list, a star by their name, and an alert with Join when they open a public room. Nobody is told that you follow them, and nobody sees who follows whom.
- Write to a player **privately**: **Message** in the menu, a **Messages** button in the chat (a panel, or a sheet on a phone), a count and a bell row for each new message. Messages are kept for 7 days and only the two of you can read them; **Ignore** blocks a person, and **Report** sends a message and the 5 before it to the admins.

**Fixes:**
- Watching a replay on a match page has the Settings button too, and a match you played shows on the Matches page right after it ends, not only when the server is idle.

**For operators:**
- The game server's database moves to schema version 12 (the table `history_action`, the counts that the activity curve is drawn from, and the plays and likes of replays; the history service's own file to its version 6): an older program refuses the newer file, and the update does not copy it, so stop the server and copy `ants.db` before the update; that copy is the way back ([`docs/HEATMAPS.md`](docs/HEATMAPS.md#the-activity-curve), [`docs/REPLAY_COUNTS.md`](docs/REPLAY_COUNTS.md)).
- Plays and likes of replays: a new door of the game server (`--counts-port`, 4032 in the stack files; [`docs/REPLAY_COUNTS.md`](docs/REPLAY_COUNTS.md)) and a like gate of the hub that signs a short pass for the person's login (the admin page's key, `ANTS_ADMIN_GATE_SECRET`; without a good one likes are off and plays still count). Only numbers are kept for plays, and for a like the hub's opaque reference of the account. **Forget me** asks the door to take the person's likes back (`ANTS_HUB_COUNTS_URL`, `http://ants-server:4032` in the stack; empty it when `ANTS_COUNTS_PORT` is 0) and never depends on it: a door that does not answer is asked again by the hub for a day.
- New `follows`, `dms` (private messages, 7 days) and `reports` tables, made by the first use and deleted by Forget me; reports are read with `python -m hub.admin reports` and closed with `report-close ID`, and each report, look and close is a row of the moderators' log ([private messages](docs/HUB_MESSAGES.md)). The Legal page has a section for them.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/5e23309d...266e2c4c)

## v0.21.2 - 2026-11-23 - Invites, mentions, the bell, map pages and Random map

**For players:**
- The bell shows your recent alerts, newest first, with the number of unread ones: invitations, mentions, people who joined your room and your own finished match (with a View link). The settings are behind a gear in that list; a visitor keeps a short list in the browser.
- Right-click a player in the list, or a name in the chat (long-press on a phone), to **Invite to my room**. They see it as a line in their chat (a toast when the chat is not on screen) and in their bell, with Join; it turns grey when the room closes.
- **/invite NAME**, with a helper that narrows the names as you type.
- Type **@** in the chat to pick a player: a mention is a pill for everyone, gold for the person named, and an alert in their bell. No @here, no @everyone.
- **Random map.** The map list of a room has a **Random map** row under the sorts: **Pick one** puts a random map from the maps shown into the room at once, **Pick another** picks again. The Maps page has a **Random map** button that opens the page of a random map of the whole library.
- **A page for every map.** The six maps of the 1998 game and the players' maps each have a page at /map/NAME (picture, size, game length, food and power-ups, the map's own line, the maker when its line names one, and how often it was played here) with **Play it**, which opens a room on that map, and **Open in Map maker**; /map-library lists them with a search and filters. The Map Maker opens a library map from /mapmaker?mapfile=NAME.lvl.

**For operators:**
- The hub keeps an account's last 30 alerts of 7 days and its `/ignore` list (new `alerts` and `ignores` tables, made by the first one; Forget me deletes them), and limits invitations and mentions ([the hub's document](docs/HUB_PEOPLE.md)).
- The map pages are made when the image is built (`tools/map_pages.py`, [`docs/MAP_PAGES.md`](docs/MAP_PAGES.md)) and listed in `sitemap-library.xml`; the maps that players send and you approve have no page yet.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/dc2bfafd...e0d5b1bf)

## v0.21.1 - 2026-11-23 - Connect an AI in the Map Maker

**For players:**
- **Connect an AI in the Map Maker.** A new Connect an AI sheet makes a key (look only, or look and edit; it ends after 7, 30 or 90 days) for your own AI assistant (Claude Code, Cursor, any program that speaks MCP or plain web calls). Turn on "Let an AI work in this tab" and it can look at the map you have open and, with an edit key, change it while you watch: a strip with Stop and Undo AI changes stays on top, and each change is one step of your own history.
- **Six skills for your AI**, to download from /ai/skills/ (one zip with all of them): the map file's words, the terrain, the layout of a fair map, the Map Maker's tools, and how to check and fix a map.

**For operators:**
- The keys are off until the hub is started with `ANTS_HUB_AI_KEYS=on`; with it off every key door answers 503 and no tab can be armed ([`docs/MAP_AI.md`](docs/MAP_AI.md)).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/2bdfe98e...d65954fa)

## v0.21.0 - 2026-11-23 - A new room, Fog of War switch, the can't-go gap

**For players:**
- **A new, simpler room.** The colors are slim rows with the map card and one big START! or READY button beside them; Share, Rules and Leave sit in the room's header, and a press on an open color opens a short menu (Open, Easy, Medium or Hard bot, Closed). Match history is in the top bar.
- **Phones.** Held upright, the room shows the colors as big tiles, two by two, with a sheet for each color; START stays in reach at the bottom.
- **Fog of War switch.** The room's leader can turn Fog of War on in the Rules sheet; everyone sees it, and the Games list marks rooms with fog. Computer players and fog don't mix yet.
- **The can't-go gap, as in the original.** A Thief shut out of its hill can be clicked free in the short gap between its "Can't go there" clips, the way the 1998 game allows.
- **Computer players get unstuck.** They take a power-up that blocks the way, stop repeating refused clicks, free a walled-in Thief with a Fire Ant, and click a looping Thief away like a person would (Hard).

**Rules / network:** rules number 14 (game mode 187: 15): the path manager answers an event's request after the turn's commands, as in the original. Network protocol 28 (the Fog of War byte in the leader's plan): a v0.20 game cannot join a v0.21 room. Older recordings still play.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/5ed83928...d0e1305a)

## v0.20.6 - 2026-11-22 - 3D ant models test page

**For players:**
- A test page at /test_3d/ shows stylized 3D models of the six ant types, with their animations, next to the original 1998 sprites.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/857ce588...3519146b)

## v0.20.5 - 2026-11-22 - Real error pages, clean addresses, share cards

**For players:**
- The desktop game has the original Ants icon too.
- Chat images in the installed app: Share, Copy link and Save, instead of a link that trapped you in the app; Copy link in the browser as well.
- An address that does not exist shows a "Page not found" page instead of starting a solo game; old .html addresses go to their clean ones.
- "What's new" replaces "Changelog" in the menus.
- Links to the site show a preview card, and search engines get a proper title and description for each page.

**Fixes:**
- The moderator menu on a chat image says "An image" instead of an empty box.

**For operators:**
- The web image builds with Emscripten 3.1.74 and the server image runs on Debian 13; /robots.txt and /sitemap.xml are real files.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/a56438f6...236540e7)

## v0.20.4 - 2026-11-21 - Encrypted desktop joins, fairer limits, the original icon

**For players:**
- The site's icons are the original game's own icon, on a dark tile on a phone's home screen.
- Computer players on HELLRAISER and maps like it no longer stall: allies stop defusing each other's bombs and Bombers stop blocking each other.
- The desktop game joins online games over an encrypted connection (wss), with the site's certificate checked.
- A big match is no longer lost from Matches: a recording can be up to 16 MB.
- A picture in the chat has a frame as wide as the picture on a phone.

**For operators:**
- Orders are limited per seat (a large allowance for armies, a small one for other commands); a failed recording names the seat that sent the most.
- Limits per network address: 16 open rooms, 10 new rooms a minute, slower room-code guessing; `ANTS_TRUSTED_PROXIES` names the proxies whose address header is believed.
- The stack files no longer publish the unencrypted TCP game port 4001.
- Images are pinned by digest, Pillow 13.0.0 by hash, and Dependabot watches home-next.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/e615bc78...33515c3d)

## v0.20.3 - 2026-11-21 - Images in the chat can be posted

**Fixes:**
- Images in the chat can be posted: the chat service could not write its new images folder, so posting stayed off after v0.20.2.

**For operators:**
- The hub's image makes its /images folder its own, so a new or still-empty images volume is writable by the hub (no manual step on the host).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/bdc4b393...0f09b20b)

## v0.20.2 - 2026-11-21 - Images in the chat

**For players:**
- **Images in the chat.** People with the Active Anters role, moderators and administrators can paste, drop or pick an image (or an animated GIF) in the global chat, with an optional caption; readers see a thumbnail that opens full size. GIFs play while on screen, and a switch (or your device's reduced-motion setting) stops them.
- **Home on a phone held sideways.** Short windows now get the phone layout too, so the room fits without a cramped scrolling panel.

**Fixes:**
- Every image is checked and saved again by the site before anyone sees it, which removes hidden data such as a photo's location.

**For operators:**
- A new container, ants-img, converts images on a private network; the hub reaches it through ANTS_HUB_IMAGE_CONVERTER_URL (on by default; set it empty to turn images off). Who may post: ANTS_HUB_ROLE_IMAGES plus administrators and moderators; administrators take the right away with /noimages and give it back with /images (docs/HUB_IMAGES.md).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/88d22002...ea0bfcf6)

## v0.20.1 - 2026-11-21 - Look around during the countdown

**For players:**
- **Look around during the countdown.** Before a match begins you can move the view (drag the map, the minimap, the edge, the wheel or a finger); the card turns see-through while the view moves. Nothing can be selected or ordered yet, and Fog of War shows nothing new.
- **A new countdown card** with each player's connection: one number per player in its color of quality; click the ping in the corner for the list of connections.

**Fixes:**
- In a server's room the desktop game no longer shares its network address with the other players or opens a port for them.

**For operators:**
- The desktop game's listener for host migration in a LAN game takes at most 8 waiting connections, each for 5 s.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/ee60e4bf...1a591c31)

## v0.20.0 - 2026-11-20 - The room inside Home, Ready up

**For players:**
- **The room lives inside Home.** A room you host or join takes the place of the Games list, and the chat has two tabs, Ants & Uncles and Room, with a dot on the one that has something new. Home fits the window without scrolling from 1280x800 up.
- **Ready up.** In a room, everyone except the host presses Ready; the host's START waits until all are ready and shows who is not.

**Rules / network:** network protocol 27 (Ready up): a v0.19 game cannot join a v0.20 room.

**Fixes:**
- The "Leave the game?" box and the box that copies a recording's link no longer make the game's sound repeat loudly while they are open.
- A match whose player lost their connection during the countdown no longer stays stuck before the first turn: after 60 s the missing seat is dropped and the match goes on.

**For operators:**
- The relay hands a credential only once a match with two or more people has begun, at most two per player, lasting as long as the match can plus 10 minutes; it listens and relays on ANTS_TURN_EXTERNAL_IP only (an address the machine must hold) and writes its pid file to a small memory folder.
- New server option --countdown-hold-seconds (default 60; control key countdown_hold_seconds).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/5cd7452b...faa0179c)

## v0.19.3 - 2026-11-20 - Commands in the chat

**For players:**
- **Commands in the chat.** Type "/" to see the commands you can use, with a helper that fills them in. Everyone has /help, /ignore and /unignore. A mistyped command is answered only to you, and "//" at the start posts a line that begins with a slash.

**For operators:**
- Administrators can start computer-player matches from the chat with /bots (up to 10,000 in a queue, run 80 at a time with a load guard), see them with /bots status and end them with /bots stop. The hub reaches the game server through ANTS_HUB_GAME_ADMIN_URL (docs/HUB_COMMANDS.md).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/0f2ebe70...9454806f)

## v0.19.2 - 2026-11-20 - Invite only rooms, fewer stuck computer players

**For players:**
- **"Invite only" instead of "Private".** A room you keep to yourself shows in Open games, locked, and people join only with your link; the switch and every message now say so.
- **Computer players on POPcOrN get stuck less.** Fewer seats end a match without a point, and they take more power-ups.

**For operators:**
- A schedule on the admin page can space its matches out ("Start one every X minutes"), like Start now.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/a89fd745...cd31da55)

## v0.19.1 - 2026-11-20 - Numbers over the ants without a border

**For players:**
- **Health, damage and heal numbers have no black border.** The heal number now shows white digits with a green plus, so it reads on pale ground and over a green ant.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/ceabe493...cf1bbe63)

## v0.19.0 - 2026-11-20 - Smoother ants online, a direct-connection switch

**For players:**
- **Other players' ants move more smoothly online.** During a match your game hears the other players' orders a little earlier, through a relay, so their ants jump back into place less often. The server still decides everything, exactly as before.
- **A "Direct connection" switch in the room**, off by default. With it on for both of you, the link skips the relay and can be faster for players near each other, but you can see each other's IP address. The countdown card shows "relay" or "direct" next to each player.
- **Computer players' orders arrive early too,** so their ants are corrected less on your screen.

**Rules / network:** network protocol 26: a v0.18 page or game cannot join a v0.19 match, so reload the page. The rules and the recordings are unchanged.

**For operators:**
- The relay (coturn) runs in the stack with `COMPOSE_PROFILES=relay` and the `ANTS_TURN_*` settings, including `ANTS_TURN_PORT` when another TURN server holds 3478 (docs/SERVER.md).
- The admin page's Bot matches can use any map by name, an editable rotation, and "Start one every X minutes" (database migration 10).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/06f28456...fb4e3ef0)

## v0.18.2 - 2026-11-19 - Private rooms show in Open games, locked

**For players:**
- **Private rooms show in Open games, locked.** You see the map, the host and the seats with a padlock and a PRIVATE tag; you can join only with the room's link. Quick join skips them. Matches in private rooms stay watchable as before.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/cd4ac593...0b39b23a)

## v0.18.1 - 2026-11-19 - A note when a new version is out; computer players use the endgame

**For players:**
- **A note when a new version is out.** A strip at the top of Ants & Uncles, a room and the other pages offers Reload or Later, and "What's new" lists what changed since your last visit. Nothing shows during a match; it waits for the results.
- **Computer players waste less time once the food is gone.** An idle Bomber or Swimmer fetches a Fire power-up, a Swimmer becomes the Thief for the last steals, hurt ants walk home to heal, and late fights need a clear advantage.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/1b9ed00f...bdc50e13)

## v0.18.0 - 2026-11-19 - Dropped food can be taken only once

**For players:**
- **Food dropped by a dying ant can be taken only once.** When a thief carrying food died on a spot where a food pile had already been emptied, its lunch box could be eaten again and again for full points. Now the first ant to take it empties it, and it is gone. The 1998 game has the same flaw; this fix is a deliberate change from it.

**Rules / network:** the original game's rules number moves from 9 to 13 (game mode 187 keeps 12); recordings of earlier numbers still play as they were recorded. Network protocol 25: a v0.17 page or game cannot join a v0.18 match, so reload the page.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/837d81c1...9e729c46)

## v0.17.13 - 2026-11-19 - Phone fixes: keyboard in Options, watch bar, countdown, full-screen exit

**For players:**
- **Phones: the quick chat keys (F9 - F12) in Options open the keyboard** when tapped, and keep what you type.
- **Phones: the watch page's controls fit on one row** at every phone width; the settings gear sits above the end of the timeline.
- **Phones: no Fullscreen button covers the players on a small countdown card;** the Full button at the top is the way.
- **iPhone held sideways in full screen:** the round exit button sits in the black margin beside the picture, no longer over the minimap.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.12 page or game still joins.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/b842a06e...11d4a225)

## v0.17.12 - 2026-11-19 - New windows, a Fullscreen button, live matches at once, alerts

**For players:**
- **A new look for the game's windows.** Options, Quick Help, the quit question and the other windows over the match get brushed-metal buttons, sliders and switches with the New art; Classic keeps the original's. The game behind an open window is darkened evenly.
- **A Fullscreen button in the game's top bar,** right of Quit. On an iPhone, where Safari has no full screen for pages, it uses the page's own full screen.
- **Matches show as in progress the moment they start,** with Watch. A match between people is shown to watchers 30 seconds late; matches of computer players are shown almost live.
- **Alerts on Ants & Uncles:** a note when someone joins your room, and the tab blinks when your match starts while you are in another tab. Both can be turned off under the bell, next to the menu button.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.11 page or game still joins. Under the hood: the game, the game server and the web pages are rebuilt.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/30ddce44...9548c0a5)

## v0.17.11 - 2026-11-18 - Your orders act at once online, one window for watching

**For players:**
- **Your own orders act at once in online matches.** Your ants now answer a click right away on your screen, as in a game on your own computer, whatever your connection. Attack clicks on a moving ant land far more often, and a well-timed re-order on mud works again with a slow connection. The server still decides every result, so nothing changes for the other players.
- **Watching no longer leaves you with two front pages.** Watch and Matches open in the same tab; while you sit in a room they open a new tab, and Home in that tab closes it and brings you back to your room.
- **The Games count includes matches in progress.**

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.10 page or game still joins. Under the hood: the game and the web pages are rebuilt. To switch the new behavior off for one game, add `?prediction=off` to the game page's address.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/cb9b01b0...c59ad097)

## v0.17.10 - 2026-11-18 - Bot matches on the administration page, longer replay storage

**For players:**
- **Replays are kept longer.** The server now keeps up to 1 GB of matches for up to 90 days, and matches of computer players have their own smaller share, so they do not push out matches played by people.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.9 page or game still joins. Under the hood: the game server and the web pages are rebuilt.

**For operators:**
- **Computer-player matches can be started and scheduled from the site's administration page.** Start one or several at once, stop them, and set repeating schedules in Pacific time. Setting `ANTS_BOT_MATCH_EVERY_MIN=0` switches schedules off on the server.
- **The database moves to schema 9 on the first start.** An older server cannot open it afterward.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/109000f6...4a6b395e)

## v0.17.9 - 2026-11-18 - New pointers, Map Maker clumps and real map pictures

**For players:**
- **New pointers with the New HUD art.** Every cursor is redrawn to match the new look, sharp at larger window sizes, and the two places where the frame's pieces met badly are mended. Classic keeps the original's.
- **Map Maker clumps.** Each tap in Clump puts a new clump of up to 250 ants and leaves the earlier ones where they are. Pick up moves one clump, and Erase takes away only the clump you touch.
- **Better pictures for players' maps.** Submitted, approved and test maps now get a picture drawn by the game itself, like the library's maps.
- **More maps in the computer players' own matches.** POPcOrN, HELLRAISER and Bombz Away join Highest score, and Fight Island joins 187.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.8 page or game still joins. Under the hood: the game server and the web pages are rebuilt, and the new front page at playants.org may read the public match numbers.

**Fixes:**
- On a phone, the Map Maker's map could stay stretched after choosing a tool, so a tap landed on the wrong cell.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/7c0381af...0469f31d)

## v0.17.8 - 2026-11-17 - Hard computer players keep hitting

**For players:**
- **Hard computer players keep hitting.** In a fight a Hard bot now gives its next blow far sooner, so an ant it attacks gets away less often. Medium and Easy play as before.
- **Computer players on ISLANDS** no longer send an ant over a bridge that is about to go.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.7 page or game still joins. Under the hood: the game server and the web pages are rebuilt.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/48c230ad...6c9f09fc)

## v0.17.7 - 2026-11-17 - Back to the room after a match, ISLANDS bridges, Map Maker edges

**For players:**
- **Back to the room after a match.** The game's own Leave Game on the results screen now brings you back to your room, like the button under the game, and a public room stays public for the rematch.
- **Hosting and watching a replay.** While you are in a room, Matches opens in a new tab, so your room stays yours; a page that comes back within a minute takes its seat again, and a seat that ended says so.
- **Computer players on ISLANDS dig bridges** (Hard): a Swimmer digs the cheapest flower link first, a bridge home for hurt or stranded ants, to food on another island and to a Fire or Bomber power-up.
- **Map Maker:** edge pieces show while you paint (no black squares), new water gets a ring of mud beside it with Auto edges on, and places where the game has no edge piece are marked.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.6 page or game still joins. Under the hood: the game server and the web pages are rebuilt.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/b7ff8ec0...845c2214)

## v0.17.6 - 2026-11-17 - One admin secret, and a closed admin page says why

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.5 page or game still joins. Under the hood: the chat hub, the game server and the web pages are rebuilt.

**For operators:**
- **For the site's admins:** the admin page needs one secret setting instead of two, and when it is closed it now says which part is off. Players see no change.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/d148d9ea...711aff60)

## v0.17.5 - 2026-11-17 - A new look for the match screen, faster match history, 187 computer-player matches

**For players:**
- **A new look for the match screen.** The frame, the panel, the pedestals and the buttons are redrawn, sharp on phones and big screens, in the original's colors and shapes. The original's art stays one setting away (the settings menu: HUD art, New or Classic).
- **Matches show up in the history within seconds** of their end, also while the server's own computer-player matches run, and a player's own approved map shows its picture in the history and in Open games.
- **The server's computer-player matches play 187 too:** a coin decides each one, and the Live list marks a 187 match.
- **Map Maker:** typing in a box (the maker's name, the numbers of the Ants panel, the description) keeps the cursor in it.
- **Chat:** an administrator's long message no longer draws over the next one on a phone.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.4 page or game still joins. Under the hood: the game server and the web pages are rebuilt; the web download is larger (the new art: about 12 MB on the wire).

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/1ec8e125...dd11f9f7)

## v0.17.4 - 2026-11-17 - The screen stays on, steadier Menu, bots that cross bomb fields, a Discord admin page

**For players:**
- **The screen stays on.** A phone or tablet no longer goes dark while you play a match or watch a replay (where the browser supports it); a paused replay lets it sleep again.
- **The front page's Menu button stays put** while the page loads on a phone, instead of jumping from the left to the right.
- **Computer players handle bomb fields better.** They walk several tiles per order through a bomb field instead of one, take a power-up they are standing on by clicking their own tile, hop over a fire wall and a lake to reach a power-up, never plant a bomb under an ant, and try a fresh plan when they get stuck (POPcOrN, the CrUnChY BiTe maps and the other bomb-field maps).

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.3 page or game still joins. Under the hood: the game server's database moves to version 8 (the old admin accounts are removed; an older server cannot open the new file), and the chat hub and the web pages are rebuilt.

**For operators:**
- **A new admin page.** Site admins sign in with Discord on the admin page to review the maps players send, handle chat bans and mutes, read the moderators' log and see how the site is doing; the old admin passwords are gone. Players see no change.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/433de635...4fb44bf6)

## v0.17.3 - 2026-11-16 - A Shift button for touch screens, moderation from the Players list, cleaner scores

**For players:**
- **A Shift button for touch screens.** The hotkey row on a phone or tablet has a Shift button: tap it and your next tap or drag on the map is a Shift-tap, as with a keyboard's Shift (add an ant to the selection or take one out, so a Bomber can be picked on its own); press and hold it to keep Shift on until you tap it again.
- **Moderators act from the Players list.** A moderator or admin opens the same moderation sheet from a person in the front page's Players list, not only from a chat line. Players see no change.
- **Cleaner scores and clock.** The scores and the match clock in the game's top bar use the game's numbers without the black outline.
- **ISLANDS computer players (Hard) waste fewer ants.** Spare ants go and take the Swimmer the flower drops, and corner rows that nobody works are reached on foot.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.2 page or game still joins. Under the hood: the game server, the chat hub and the web pages are rebuilt.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/6fb219d9...81ef4f92)

## v0.17.2 - 2026-11-16 - Fairer computer players in 187, chat moderation from a phone

**For players:**
- **Fairer computer players in 187.** Each computer player now opens on a different side instead of all of them rushing the same one (on TINY that was always the first seat), and a side down to four ants or fewer sends one ant at each enemy instead of two that get in each other's way.
- **Chat moderators can act from a phone.** A moderator or admin right-clicks a line in the front page chat, or presses and holds it on a phone (or picks it with the arrow keys and Enter), to delete it, mute, kick or ban its writer, or see that person's recent messages in the chat. Players see no change.

**Rules / network:** none: network protocol 24 and the rules numbers are unchanged, so a v0.17.1 page or game still joins. Under the hood: the game server and the web pages are rebuilt.

**Details:** [commits](https://github.com/dchadd427/ants-cross-platform/compare/da6092fb...443b5fbb)

## Older versions (v0.17.1 and before)

Every release before v0.17.2, and the long notes of v0.17.0, v0.16.11, v0.16.10, v0.16.9, v0.16.8, v0.16.7, v0.16.6, v0.16.5, v0.16.4, v0.16.3, v0.16.2, v0.16.1, v0.16.0, v0.15.1, v0.15.0, v0.14.1, v0.14.0, v0.13.2, v0.13.1, v0.13.0, v0.12.152 - v0.12.69, v0.12.59 - v0.12.55, v0.12.53 - v0.12.48, v0.12.46 - v0.12.35, v0.12.33 - v0.12.26, v0.12.24 - v0.12.18, v0.12.16 - v0.12.0, v0.11.0, v0.10.0, v0.9.1, v0.9.0, v0.8.3, v0.8.2, v0.8.1, v0.8.0, v0.7.0, v0.6.0, v0.5.1, v0.5.0, v0.4.0, v0.3.0, v0.2.0, v0.1.3, v0.1.2, v0.1.1, v0.1.0 and v0.0.99 - v0.0.90, are only in the git history.
