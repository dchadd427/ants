# Brand Identity & Style Guide

Official visual, verbal, 3D art, audio, and intellectual-property north-star reference for the project across desktop, web, social share cards, and storefront releases.

---

## 1. Brand Positioning & Naming Strategy

### Core Identity
A fast-paced, competitive miniature backyard 3D real-time strategy (RTS) game built on a deterministic custom engine. Matches take place in a tactile, ant-scale world where everyday picnic and garden objects tower over rival colonies battling for food, power-ups, and map control.

### Domains & Web Presence
- **Front Page & Info:** `playants.org`
- **Live Multiplayer Hub:** `play.playants.org`

### Storefront Naming Strategy
Bare generic terms such as `"Ants"` or `"The Ants"` lack searchability and trademark distinctiveness on PC and mobile storefronts. Storefront title selection is kept cleanly separated from the working repository name:

| Status | Candidate | Positioning Notes |
|---|---|---|
| **Leading Finalist** | **`Ants: Backyard Brawl`** | Top storefront finalist — immediately communicates playful, kinetic miniature backyard RTS combat with strong recall and searchability |
| Backup Candidate | `PlayAnts` | Direct match to `playants.org` domain and community shorthand |
| Backup Candidate | `Ants: Turf War` | Emphasizes territorial colony conflict and lane control |
| Backup Candidate | `Ants: Picnic Wars` | Highlights oversized picnic props and tabletop food raids |
| Backup Candidate | `Anthill Wars` | Classic base-centric RTS framing |

> **Clearance Gate:** Final storefront title lock requires completed USPTO Class 9 (downloadable game software) and Class 41 (online game services) screening, SteamDB / mobile storefront conflict checks, and trademark attorney review prior to Steamworks registration.

---

## 2. Logo & App Icon System

### Official Emblem
- **Subject:** Hyperrealistic macro Worker Ant head — pebbled satin emerald chitin, glossy amber-brown eyes with crisp specular catchlights, smooth forward-pointing antennae, and a confident right-facing 3/4 gaze.
- **Framing:** Metallic-beveled crimson starburst crest with crisp alpha transparency and **zero background halo**, engineered to read cleanly over both dark and light system surfaces.

### Required Exports & Minimum Sizes

| Asset | Dimensions | Path / Purpose |
|---|---|---|
| Master 3D App Icon | `512x512` RGBA PNG | `assets/ui_3d/app_icon_3d.png` (Electron macOS/Linux icon, SDL window icon, nav emblem) |
| Desktop Multi-Size Icon | `16`, `32`, `48`, `64`, `256` ICO | `assets/ui_3d/ants_3d.ico` and `web/favicon.ico` |
| Search & High-DPI Favicons | `96x96`, `48x48`, `32x32` PNG | `web/favicon-96.png`, `web/favicon-48.png`, `web/favicon.png` (strictly includes `>=48px` multiples required by search-engine crawlers) |
| Apple Touch Icon | `180x180` PNG | `web/apple-touch-icon.png` (centered on a solid `#0E0A08` dark backdrop for iOS home-screen masking) |
| OpenGraph / Social Banner | `1200x630` PNG | `web/front/og_banner.png` (`summary_large_image` 3D gameplay card for social embeds and `<meta name="robots" content="max-image-preview:large">`) |

### Usage Rules

**Do:**
- Keep the emblem at its native 1:1 aspect ratio with generous breathing room around the starburst points.
- Use exact content-hashed `?v=<8hex>` cache-busters on web icon `<link>` tags whenever the icon updates.
- Keep `og_banner.png` (`1200x630`) on general site pages and per-map `300x300` map previews on individual `/map/<slug>` pages.

**Don't:**
- Never stretch, crop starburst tips, skew, or recolor the official emblem.
- Never place a white square box or hard opaque glow behind the transparent emblem on dark UI surfaces.
- Never substitute legacy 2D pixel sprites or any third-party marks in place of the official 3D emblem.

---

## 3. Official Color System

### UI Core Palette (`electron-client/renderer/styles.css`)

| Token | Role | Hex | Notes |
|---|---|---|---|
| Deep Obsidian | `--bg-deep` primary canvas | `#070B10` | Deep dark tabletop backdrop |
| Sovereign Gold | `--gold` primary accent & headers | `#F0BC56` | Dim variant `#C6943A`, border `rgba(240, 188, 86, 0.38)` |
| Colony Emerald | `--emerald` primary CTA & live status | `#168A4A` | Highlight `#1FA35A`, bright border `#3EC97A` |
| Warm Clay | `--clay` earth accent | `#C85224` | Earth/soil heritage accent |
| Primary Ink | `--text` / `--text-dim` / `--text-muted` | `#EEF3F7` / `#9AB0C2` / `#677B8E` | High-contrast readable UI copy |

### 4 Classic Colony Colors (`include/ants_app/team_colors.hpp`)

| Seat / Colony | Primary Hex | Deep Shade | Highlight / Rim |
|---|---|---|---|
| Seat 0 — Green | `#38D878` | `#1C8648` | `#8CF6B6` |
| Seat 1 — Red | `#F24C54` | `#A4222C` | `#FF9EA4` |
| Seat 2 — Blue | `#4C98FF` | `#225CBA` | `#A0CCFF` |
| Seat 3 — Black | `#1E222A` (core) | `#1E222A` | `#B0B8C6` (Obsidian-Silver rim), `#E2E8F2` (highlight) |

### Custom Colony Swatches
Custom colony color pickers additionally feature vibrant preset accents including **Purple** (`#9B59B6`) and **Gold** (`#F5B82E`), while preserving readable metallic rim contrast in 3D PBR rendering and HUD indicators.

---

## 4. Typography & Player Copy Voice

### Font Stack
- **Primary UI & Display:** `"Libre Franklin", "Segoe UI", system-ui, -apple-system, sans-serif` (bundled `web/front/LibreFranklin-Medium.ttf` for cross-platform consistency).
- **Codes, Timestamps & Telemetry:** `Consolas, monospace`.
- **Section Headers:** Uppercase, tracked (`letter-spacing: 0.09em–0.1em`), `font-weight: 800`, styled in Sovereign Gold (`#F0BC56`).

### Copy Voice & Release Notes
- **Tone:** Energetic, crisp, competitive-yet-playful, and immediately scannable. Prefer concrete player verbs ("Raid", "Carry", "Ignite", "Hold the bridge") over dry technical phrasing.
- **Public Release Notes (`#whats-new`, Steam News, Changelog Player Highlights):** Strictly list **player-facing changes only** — gameplay improvements, visual/3D upgrades, new maps, UI polish, and player-visible bug fixes. Never include backend, server infrastructure, admin tooling, CI, or internal refactoring details in player-facing announcements.

---

## 5. 3D Visual & Tabletop Hyperrealism Direction

### Macro Ant-Scale Realism Pillar
- **Sculpted 6-Class Chitin:** Studio R9.11 v7 rigged 3D ant silhouettes featuring micro-pebbled satin chitin PBR surfaces, glossy wet amber eyes with twin specular catchlights, and grounded ambient contact occlusion.
- **Golden-Hour Garden Lighting:** Warm sunlit key lighting, cool sky fill, subtle subsurface translucency on thin chitin edges, and crisp grounded shadows so every unit reads as a tactile miniature on a sun-dappled tabletop.
- **High-Craft Everyday Props:** Oversized backyard and picnic items rendered with believable surface contrast — blistered golden-crust pepperoni pizza, ribbed metallic potted-meat tins with crisp lithographed labels, veined flowers, morning-dew clovers, layered tall grass, and rooted/pebbled anthill mounds.

### Iconic Character & Silhouette Rules
Every unit class must remain instantly identifiable at standard RTS camera distance:
- **Worker:** Clean glossy chitin shell and expressive forward-pointing antennae; unmistakable silhouette when carrying food.
- **Combat:** Broad muscular armored torso, warrior harness/bandolier, and aggressive forward stance.
- **Bomber:** Translucent brass aviator goggles, leather strap, and high-contrast pink explosives.
- **Fire:** Iconic firefighter helmet and classic glossy red pressurized fire extinguisher with gauge, dual squeeze valve, and curved nozzle hose (plus converging golden sunbeam ignition lens).
- **Swimmer:** Glossy dive mask, upright collared snorkel, flippers, and bridge-building shovel.
- **Thief:** Sly cap, stitched domino mask/bandana, and compact loot satchel.
- **Flower Dropper Character:** Preserve the beloved, comedic mustachioed and goggled Flower Dropper personality and unmistakable bobbling silhouette across visual upgrades — elevated with rich PBR craft while using strictly original naming (never third-party toy or character brand names).

### World Atmosphere
- **Scenic Borders & Biomes:** Frame playable grids with lush out-of-bounds scenic borders and thematic environments — sun-warmed backyard gardens, weathered roadside asphalt, and half-surface / half-cavern underground arenas — enhanced by real-time dynamic point lights from fire walls, explosions, and glowing pickups.

---

## 6. Audio & Character Voice Direction

### Locked Per-Class Vocal Archetypes
Each of the six ant classes owns one distinct, comedic-animated vocal persona so unit callouts immediately reinforce class identity:

| Ant Class | Vocal Persona |
|---|---|
| **Worker** | Eager, upbeat team player — always ready to haul and hustle |
| **Combat** | Boisterous, swaggering brawler — pumped for the next scrap |
| **Thief** | Fast-talking, sly rascal — quick-witted and mischievous |
| **Bomber** | Gleeful demolitions nut — wildly enthusiastic about big booms |
| **Fire** | Intense, crackling pyromaniac — thrives in the heat |
| **Swimmer** | Breezy, laid-back surfer/diver — cool under pressure |

### Voice & UI Audio Standards
- **Locked Voice Recipes:** Every generated character voice line must log its exact synthesis model, voice ID, acting direction prompt, and post-processing DSP chain in [`assets/audio_v1/manifest.json`](../assets/audio_v1/manifest.json) and the [Steam v1 48 kHz SFX & 6-Class Voice Pipeline](steam-v1-audio-sfx-voices-432.md) guide so future lines match the established cast seamlessly.
- **UI & Lobby Soundscape:** Use rich multi-note harmonic chime packs with clean decay tails for lobby joins, ready-ups, countdowns, and tactical pings — avoiding harsh single-oscillator beeps.

---

## 7. Steam & Intellectual Property Guardrails

### 100% Original IP Requirement
Commercial storefront builds (Steam and desktop installers) must ship **exclusively 100% original assets and code**:
- Original procedural/sculpted 3D models and PBR textures
- Original maps and terrain packs
- Original music, sound effects, and voice lines (see [Steam v1 Original Dynamic Biome Soundtrack & Ambience](steam-v1-music-soundtrack-431.md))
- Original engine, simulation, UI, and networking codebase

### Clean Storefront Copy Rules
- Present the game as an **original fast-paced miniature backyard RTS** inspired by classic late-1990s online strategy games.
- **Strictly forbidden in storefront copy, marketing, trailers, and public branding:** any reference to legacy publishers, legacy online game portals, third-party toy or consumer trademarks, or legacy proprietary level archives/binaries.

### Pre-Launch Clearance Checklist
Before locking storefront pages or publishing commercial builds:
- [ ] **USPTO Trademark Search:** Screen chosen title (leading candidate: `Ants: Backyard Brawl`) across International Class 9 (downloadable game software) and Class 41 (online entertainment/multiplayer services).
- [ ] **Storefront Collision Check:** Verify zero confusingly similar titles on SteamDB, Apple App Store, and Google Play.
- [ ] **Asset Provenance Audit:** Confirm 100% original models, textures, fonts (OFL/permissive), maps, SFX, music, and voice lines with clean attribution in [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md).
- [ ] **Legal Review:** Complete trademark/IP attorney sign-off prior to Steamworks app name lock.
