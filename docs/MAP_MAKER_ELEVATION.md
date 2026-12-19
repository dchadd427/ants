# Map Maker: Elevation, Ramps, Canyons and Moving Platforms

**TL;DR:** The Map Maker has an **Elevation** button in the Tools panel. Turn it on and pick one of three tools: **Height** (five preset tiers, painted like a brush), **Ramp** (click the start, click the end, and the ground between climbs in walkable steps) or **Platform** (click Dock A, click Dock B across a gap, and a moving deck is placed). Everything undoes and redoes, and is saved in a small JSON "sidecar" next to the map. The classic `.LVL` file is never read or written by this layer, so a 1998 map keeps its exact bytes.

## Files

| File | What it is |
| --- | --- |
| `web/front/mapmaker_elevation.js` | The arithmetic, no page in it: tiers, cliff edges, ramp planning, platform checks and clock, history, sidecar, and the controller that turns clicks into edits. Loads in a page and in node. |
| `web/front/mapmaker_elevation_ui.js` | The panel, the overlay canvas, the pointer and key handling, Save / Open. |
| `web/front/mapmaker_elevation.css` | The panel's style. |
| `electron-client/tests/mapmaker_elevation.test.js` | `node --test` suite for both scripts. |

The page loads the two scripts before `mapmaker_app.js`; the app builds the panel once the canvas exists and hands it each map that is opened.

## Heights

Heights are in millitiles, as the game's grid keeps them (1000 = one tile). The walking rule is the game's: a step of **220 or more** between two neighbouring cells is a sheer cliff that ants cannot walk.

| Tier | Height | Key |
| --- | --- | --- |
| Canyon Floor | 0 | 1 |
| Valley | 120 | 2 |
| Low Hill | 240 | 3 |
| Plateau | 480 | 4 |
| Sheer Cliff | 720 | 5 |

- **Height tool:** choose a tier, set the brush (1 to 9 cells) and drag. One stroke is one undo step.
- **Height colors** tint every cell by its height (blends between tiers for a ramp). **Sheer-cliff lines** draw a red line on every cell edge whose neighbours differ by 220 or more. Both can be switched off.

## Ramp tool (Click-to-Connect)

1. Click the start tile, then move: a live preview shows the ramp, green-white when it can be walked and red with the reason when it cannot.
2. Click the end tile. The cells on the straight line between them get heights interpolated from the start's height to the end's height; the two ends keep their own heights.
3. **Width** 1, 3 or 5 widens the ramp across the direction of travel. **Paint slate ramp surface** also marks the ramp cells as slate.

A ramp whose steps would be 220 or more is refused with the number of cells it needs ("Click an end that is at least N cells away"). Escape drops a half-made ramp.

## Moving platforms (A to B)

Click **Dock A**, then **Dock B** across the gap; the preview shows the deck at both docks, the animated deck and a dotted path. Click a dock of an existing platform to select it, then change its deck, pauses or food, or press **Delete platform**.

- **Deck presets:** 2 x 2, 3 x 2 (the Grand Canyon's), 4 x 3 and 5 x 3 cells; the first number runs along the way the deck travels, and each length has its own depth (2, 2, 3, 3).
- **Pause at dock** 0 to 20000 ms (default 1600), **Travel time** 400 to 30000 ms (default 2240). Food on top: none, Lunchbox (50) or Lunchbox (100).
- The docks must be in the same row or the same column, leave a gap, be on level ground (under 220 of difference) at about the same height, and the path must not cross another platform's path. At most 16 platforms per map.

## Undo, redo and the sidecar

- **Undo / Redo** (buttons, or Ctrl/Cmd+Z and Ctrl/Cmd+Y while Elevation is on) cover every height stroke, ramp, platform add, edit and delete, and Open. History keeps the last 200 steps and stores only the cells that changed.
- **Save elevation** downloads `<map name>.elevation.json`; **Open elevation** reads one back as a single undoable step.
- Sidecar shape: `{ format: "ants-elevation", version: 1, rows, columns, heights: [[row, column, run, height]], slate: [[row, column, run]], platforms: [{ id, a, b, length, depth, dwellMs, travelMs, food }] }`. Heights of 0 are left out. It names the map's size, so it is refused on a map of another size. A file that is wrong in any part is refused whole; nothing is half-applied.
- The elevation is not stored inside the `.LVL`. Downloading the map gives the same bytes as without this layer.

## Engine loading contract (C++ sidecar loader, #416)

The game engine reads the sidecar when it loads a custom map, so a map drawn with Elevation plays with its heights, ramps, cliffs and moving platforms.

- **Where it looks:** next to the `.LVL` that is loaded (`LevelData::load_from_file`), for `<stem>.elev.json`, then `<stem>.elevation.json`, then the same two with the stem written as the Map Maker's download name writes it (every run of characters outside `A-Z a-z 0-9 . _ space -` becomes one `_`). A path that does not end in `.lvl` (any case) and a level read from memory never have one.
- **No sidecar = flat.** A map without a sidecar (every classic map: `ISLANDS.LVL`, `SMALL.LVL`, ...) stays 100 % flat (`!Grid::has_elevation()`, no platforms), and `Grid::init_from_level` clears elevation, decks and the Grand Canyon layout on every load, so going from a sidecar map back to a classic map leaves nothing behind. `GRANDCANYON.LVL` and `RAMPDEMO.LVL` keep their built-in layouts; a sidecar next to a map replaces them.
- **Strict, all or nothing.** The reader (`src/ants_assets/elevation_sidecar.cpp`) applies the same checks as the Map Maker's own import: `format`, `version` 1, the map's size, whole-number runs inside the map, heights 0 to 2000, deck sizes 2 x 2 / 3 x 2 / 4 x 3 / 5 x 3, docks in one row or column, level ground under a dock, no crossing paths, at most 16 platforms, ids and food (`lunchbox50`, `lunchbox100` or none). A file wrong in any part, over 1 MiB, nested deeper than 8 levels or in the wrong size is refused whole: one line goes to stderr and the map plays flat. Loading never throws and never reads out of bounds.
- **What the engine does with it:** heights become the cell elevations (the usual slope-speed and sheer-cliff rules apply: a step of 220 or more is a cliff that blocks walking and knocks a victim off); slate runs take the slate surface; each platform becomes a deck (`LinkDeck`) that waits `dwellMs` and travels `travelMs` (rounded to 50 ms ticks) between its docks, carries every ant and food on it, and carries its lunchbox on the middle cell. Decks are part of the state hash, so lockstep and replays see them.
- **Tests:** `test_elevation_sidecar` (fixture `tests/data/elevation_sidecar/mm_fixture.elev.json`, made by `node tests/scripts/gen_elevation_sidecar_fixture.js` with the Map Maker's own controller; `--check` verifies it is current) covers loading, tiers, ramps, cliffs, the four decks with riders and food, malformed / oversized / wrong-size files, and the flat classic maps.

## Panning while Elevation is on

Hold **Shift**, or use the middle or right button, to pan as usual. The wheel and the zoom buttons work as always. Turn Elevation off to get the other tools back.

## Tests

`node --test electron-client/tests/mapmaker_elevation.test.js` covers the tiers, painting and undo, cliff-edge detection at the 220 threshold, ramp interpolation (cardinal, downhill, widths 1/3/5, too-steep refusal), platform placement, validation, the four deck presets, the platform clock, selection, edit and delete, sidecar round trip and refusals, and that a classic `.LVL` keeps its hash. `tests/scripts/test_web_mapmaker.py` checks the page loads the scripts in order.
