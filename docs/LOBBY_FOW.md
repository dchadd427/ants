# Lobby Fog of War Badges (#232)

Waiting lobby cards (`buildOpenRoomCard`) always render a dedicated `FOW ON` or `FOW OFF` pill derived from `room.fog` (treating missing/falsy `fog` as off) and remove the old buried `Fog of War` subtitle string from `.card-meta`. Live match cards (`buildLiveMatchCard`) render the matching `FOW ON` / `FOW OFF` pill only when `typeof match.fog === 'boolean'`, omitting the badge when `match.fog` is absent so current `/live` payloads never display a false `FOW OFF`. Both `buildOpenRoomCardSig` and `buildLiveMatchCardSig` include the fog state so incremental DOM reconciliation updates badges accurately.

## Placement & Theme Tokens

- **Placement:** `buildFowBadge` prepends a compact pill (`role="img"`, `title` and `aria-label` set to `Fog of War: On` / `Fog of War: Off`) at the start of `.card-footer` in both Tiles and List views. This keeps `.card-header` titles and status badges (`YOUR ROOM`, `PRIVATE`, `OPEN`, `PAUSED`, `LIVE`) uncluttered and keeps the pill visible in List view even when `.card-foot-note` is hidden.
- **Theme Palettes (all 15 themes):** Defined via semantic `--fow-on-{text,bg,border}` and `--fow-off-{text,bg,border}` custom properties in `electron-client/renderer/styles.css` (dark defaults) and `electron-client/renderer/themes.css` (light overrides across all 6 light themes). `FOW ON` uses a crisp, high-contrast blue pill and `FOW OFF` uses a clean muted slate pill, both meeting WCAG AA contrast (>= 4.5:1) with zero pink hues.

## Verification

- **Unit tests:** `fog_of_war_ui.test.js`, `live_stats_popover.test.js`, `uniform_lobby_tile_heights.test.js`, `live_card_paused.test.js`, `themes.test.js`, `lobby_hover_and_guests.test.js`, and all pure-Node renderer suites pass; `tests/scripts/test_web_image_files.py`, `test_web_game.py`, `test_web_touch.py`, and `test_stamp_web_assets.py` pass (68/68).
- **Headless Chrome layout & visual checks:** Verified real rendered DOM bounding boxes and screenshots across Tiles (`1440px`, `1250px`, `900px`, `334px`, `260px`) and List (`1250px`, `334px`) views in both dark (`colony-obsidian`) and light (`sunlit-sandstone`, `glacier-daylight`, `meadow-morning`) themes across Open Colony, Waiting (public, private, `YOUR ROOM`, full, long titles, `FOW ON`/`FOW OFF`), and Live (`1v1`, `2v2`, `2v1` paused 187, `3v1` 187, FFA with `match.fog` true/false/omitted) cards. All Tiles cards hold exact `168px` height with zero footer/badge overflow or clipping.
