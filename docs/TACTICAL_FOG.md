# 3-State Tactical Fog of War

**TL;DR:** Matches with Fog of War enabled use a deterministic, per-team 3-state visibility grid (`0 = Unexplored`, `1 = Explored Shroud`, `2 = Active Vision`) in `ants_sim`, rendered with an R8 `fogTex` (`0 / 128 / 255`) across Desktop OpenGL 3.3 Core and WebGL2, while preserving 100% bit-identical classic 2-state fog playback for legacy `.antsrep` replays.

## Explored Start

Choose **Explored Start** in the lobby Fog of War menu or **Explored** in 3D setup. In classic setup turn fog on first, then check **Explored Start**. For a direct match use `--explored-start` or the web query parameter `fog=explored`.

The map starts in shroud. Players and bots know the starting terrain, hills, bridges, food, flowers and power-up locations. A pickup marker can be stale until a scout visits. Vision still comes from the normal team sight sources. Hidden enemies, traps, new drops and changes to food piles stay hidden.

The Plan, Room and Start fog byte uses 0 for off, 1 for ordinary fog and 3 for explored fog. The second bit requires the first. Older peers reject 3. Replay header field 23 is present only for explored matches. It defaults to off when absent.

## Visibility States

Each team (`0..MAX_PLAYERS-1`) owns a deterministic per-tile visibility grid (`sim::TileVisibility`):

| Value | Enum | `fogTex` Byte | Meaning |
|---|---|---|---|
| `0` | `TileVisibility::Unexplored` | `0` | Never seen by this team or its ally. Pitch-dark terrain; hides all enemies, bombs, fire walls, food, power-ups, hills, and fog-gated VFX. |
| `1` | `TileVisibility::Shroud` | `128` | Previously seen, now outside live sight. Terrain is dimmed with a cool slate shroud; static landmarks (hills, bridges, remembered food/lunchboxes, own/allied bombs & fire walls) remain visible, while live enemy ants, enemy bombs, enemy fire walls, power-ups, flower droppers, and live VFX are hidden and non-clickable. |
| `2` | `TileVisibility::Visible` | `255` | Currently inside active sight of an own or allied living ant or home hill. Full sunlit terrain and live visibility of all units, items, and VFX. |

## Sight Radii & Tactical Modifiers

Vision is stamped using integer-exact circular distance checks (`dx^2 + dy^2 <= r^2`) on every fog refresh (each tick in `Tactical3State`, plus immediately on unit spawn, initial setup, and alliance changes):

- **Living own/allied ants:** Base radius `kBaseAntSightRadius = 6` tiles.
- **Home hill (own & allied):** Radius `kHillSightRadius = 7` tiles around the 4x4 anthill center (`(hx + 1.5, hy + 1.5)`).
- **SwimAnt naval scouting bonus:** A `Swimmer` currently on a non-bridged water tile gains `+kSwimWaterSightBonus` (`+1` tile -> radius `7`).
- **Stolen food narrowed vision:** An ant carrying stolen enemy food (`ant.is_holding() && ant.is_thief_steal`) suffers `-kStolenFoodSightPenalty` (`-3` tiles -> radius `3`, clamped to `>= kMinAntSightRadius = 2`), creating raid tension and counterplay.
- **Ally sharing:** Allied teams immediately share live Active Vision (`2`) and keep explored tiles as Shroud (`1`) when vision moves away or an alliance breaks.

## Simulation API (Shared by Viewer & Fog-Aware Bots)

Defined in [`include/ants_sim/sim_engine.hpp`](../include/ants_sim/sim_engine.hpp):

- `sim::TileVisibility` (`Unexplored = 0`, `Shroud = 1`, `Visible = 2`)
- `sim::FogMode` (`Classic2State = 0`, `Tactical3State = 1`)
- `SimulationEngine::set_fog_mode(FogMode)` / `fog_mode()` / `set_tactical_fog(bool)` / `is_tactical_fog()`
- `SimulationEngine::tile_visibility(uint8_t team_id, int32_t x, int32_t y)`
- `SimulationEngine::is_tile_revealed_for(uint8_t team_id, int32_t x, int32_t y)` (`>= Shroud`)
- `SimulationEngine::is_tile_visible_for(uint8_t team_id, int32_t x, int32_t y)` (`== Visible`)
- `SimulationEngine::team_visibility_grid(uint8_t team_id)` (returns `const std::vector<uint8_t>&` for direct per-team bot queries)
- `WorldState::fog_tactical`, `WorldState::fog_visibility`, `WorldState::tile_visibility(x, y)`, `WorldState::is_tile_revealed(x, y)` (`>= 1`), and `WorldState::is_tile_visible(x, y)` (`>= 2`).

Lockstep determinism is preserved: `state_hash()` does not hash fog state, and `kSimRules` / `kProtocolVersion` remain unchanged.

## Replay & Legacy Compatibility

- Optional `.antsrep` header field `kFieldFogMode = 22` stores `uint8_t fog_mode` (`0 = Classic2State`, `1 = Tactical3State`) only when `fog && fog_mode != 0`.
- Legacy replays that lack field `22` automatically restore `FogMode::Classic2State` (original 1998 sticky 13x13 exploration box where revealed tiles map to `2 = Active Vision`), preserving bit-identical replay playback and classic pointer behavior.
- Hand-built `WorldState` fixtures with `fog_tactical = false` that only populate `fog_revealed` automatically map `fog_revealed != 0` to `TileVisibility::Visible (2)`.

## 3D Renderer, Shaders, Minimap & HUD Gating

- **Terrain and props** use the R8 fog texture uploaded by `TerrainRenderer3D::sync_map_and_fog`. Desktop OpenGL and WebGL2 use the same three values of 0, 128 and 255. Both read the visibility-filtered scorch channel even when no nearby lights are active.
- **Multi-tile food, static props, bridges, and enemy anthills** appear only after discovery of their anchor or an owned footprint tile (plants use their root tile). Undiscovered objects emit no geometry, shadows, or embedded effects. Discovered models stay whole across fog boundaries, with lighting feathered by nearby fog and the fraction of discovered tiles in Active Vision; own and allied anthills always count as active.
- **Entity, VFX & Auto-Camera Gating:** `scene_list.cpp`, `health_changes.hpp`, `items_3d.cpp`, `vfx_3d_collect.cpp`, `vfx_3d_weather.cpp`, and `auto_camera.cpp` require Active Vision (`is_tile_visible`) for live enemy ants, enemy/neutral bombs, enemy fire walls, power-ups, flower droppers, burn overlays, and fog-gated VFX.
- **HUD Input (`hud_input.cpp`, `hud.cpp`):** Under `fog_tactical`, `pick_ant_at()` ignores hidden/shrouded enemy ants, `special_target()` suppresses enemy bomb/fire `Target` cursor leaks on shrouded tiles, and `HUD::update()` drops inspection if an inspected enemy ant moves into shroud.
- **Minimap (`hud_radar.cpp`):** Draws Unexplored tiles black, Explored Shroud tiles darkened/cool-tinted, and hides enemy ants, power-ups, and enemy fire blips outside Active Vision.

### Fire walls and bomb fuses (#229)

The gameplay and scorecard views set the viewer team before building the scene. Fire walls and bombs carry their owner through the scene list. A map bomb can keep its team color while its owner is neutral. Hidden enemy and neutral items never start a spawn timer or contribute geometry, particles, light or scorch.

In shroud, friendly coal beds and bombs take the terrain tint. Flames and fuse sparks sample fog at the emitter footprint so the top of a billboard cannot cross a vision boundary independently. Shrouded friendly particles retain 64% opacity. Fire glow falls from a radius of 2.25 tiles and intensity of 0.82 to 1.85 tiles and 0.48. Unexplored tiles suppress both effects.

Terrain compares fog bytes and owner signatures even when the match clock is paused. Viewer, alliances and alliance masks affect terrain and radar reuse. The tactical radar hash also includes cell ownership.

`test_scene_list` and `test_vfx_3d` cover ownership, both emitter sources and the three visibility states. The hidden-window `test_vfx_3d --require-gl --dump-screenshots <dir>` case compares the enemy side of a frozen frame against empty ground, checks warm pixels above the friendly coal bed and exercises visibility, alliance and owner changes. It writes `fow_shroud_fire_test.png` to the requested directory.

## CLI & Lobby Integration

- **CLI:** `--fog` enables Fog of War (`Tactical3State`); `--fog-mode <off|tactical|classic>` selects the explicit mode (refused with `--tutorial`).
- **Desktop (Electron) & Web Lobby:** The lobby **Rules** bar includes a **Fog of War** selector (`Off` / `Tactical (3-State)`) synchronized via `PlanMsg.fog`, supported alongside bots across solo, host/LAN, dedicated server, Electron, and web matches (`--fog` / `?fog=tactical`).

## Fair Fog-of-War Bots (`ants_ai`)

- **Strict Per-Seat `FogMemory` & Fog-Filtered `BotView` (`include/ants_ai/fog_memory.hpp`, `src/ants_ai/fog_memory.cpp`, `src/ants_ai/bot_view.cpp`):** Each bot seat maintains a fog-sanitized `sim::Grid` and `MapInfo` synced exclusively through `SimulationEngine::tile_visibility(seat, x, y)`:
  - `0 = Unexplored`: modeled as neutral walkable grass; live `sim.grid()` is never read.
  - `1 = Shroud`: retains remembered terrain, bridges, anthills, and observed food snapshots; clears ephemeral power-ups and enemy/neutral bombs & fire walls (retaining only own/allied ones) and hides all enemy ants.
  - `2 = Active Vision`: syncs live terrain, food, flower droppers, ants, items, and enemy units.
- **`BotController::allowed()` & `BotView::predict_ack()`:** Use the sanitized fog grid and visibility-filtered ant lists when Fog of War is active so command pre-validation cannot leak hidden enemies, hills, or power-ups.
- **Scouting (`ExploreTask`, `src/ants_ai/explore_task.cpp`) & Fog-Aware `Memory` (`src/ants_ai/tactics.cpp`):** Bots dispatch scouts into 8x8 sectors prioritizing Unexplored frontier tiles and stale Shroud, while `Memory` tracks observed piles and hills and expires depleted piles when re-observed empty in Active Vision.
- **Anti-Cheat Guarantee (`tests/test_ai/test_fog_bots.cpp`):** CI verifies bit-identical command streams across bot difficulties when enemies, bombs, fires, power-ups, and food are mutated in Unexplored or Shroud tiles.
