# Volcano map and telegraphed lava hazards (#418)

TL;DR: `VOLCANO.LVL` puts the three flying 4x3 decks over a molten caldera between two basalt terraces. Four vent cones splash lava onto the terraces after a 3.25 s warning. An ant standing in the lava burns every few ticks and dies in under three seconds. Stepping off stops the damage on the next tick. Classic maps get no hazards.

## How it plays

- Pick `VOLCANO.LVL` in Play Offline or launch with `--volcano-demo`. Green and Blue start on the west terrace, Red and Black on the east. Each terrace has two food rows, a flower and four power-ups (combat, thief, bomber, mason).
- The three decks work as on the Grand Canyon (#379, #400): board at a dock, ride across, grab the 4-bite pizza. A fall into the caldera is fatal.
- There is a vent cone in each corner. The two west vents erupt as a volley three seconds apart, and the east pair follows 14 s later. Each vent then erupts every 28 s, onto the next of its four target patches.
- Each eruption runs through these phases:
  1. **Warning (3.25 s).** The crater boils white-hot and a flare rises. The 3x3 target patch shows a pulsing ember border, glowing cracks and a countdown ring that closes in. Nothing burns yet.
  2. **Erupting (0.7 s).** Glowing lava globules arc from the crater onto the patch. Still nothing burns.
  3. **Active lava (5.5 s).** A splash burst, then a bubbling pool whose crust creeps in from the rim. It burns.
  4. **Cooling (1.5 s).** The crust closes, the steam fades and the patch is safe.
- Damage is 1 hp on the first tick in molten lava and 1 hp every 6 ticks after that. A full-health ant that stays dies in about 2.7 s, before the pool cools. The ant catches fire with smoke and embers. Ants in flight (hit, punched, blasted) and dying ants are not burned.
- Target patches lie wholly on a terrace. They avoid every base (with a one-tile margin), food pile, power-up and cone. The cones are solid rock.

## Simulation

- `include/ants_sim/map_hazard.hpp` and `src/ants_sim/map_hazard.cpp` hold the `MapHazardSystem`. A vent's state is a pure function of the tick (`MapHazardSystem::vent_state`), so peers, replays and predicted copies agree without extra state.
- `Grid::init_from_level` treats a 44 x 36 map described as `Volcano` as part of the canyon family. It gets the rim, caldera and decks, plus `volcano()`, the solid cones and an active hazard system. Every level load and `init_empty` resets the flag and the hazards first (#405).
- `SimulationEngineImpl::advance_hazards` runs after the decks on volcano maps only. The only per-ant state it adds is `AntUnit::lava_heat`, the number of ticks in a row spent on lava. The state hash mixes `lava_heat` and the vent phases in on volcano maps only, so every other map keeps its hash.
- Bots: `is_hazard_tile` counts telegraphed and molten tiles on a volcano map, so idle bot ants step away (`HazardSafetyTask`). Lava stays walkable, so path finding never changes.
- Audio: the vent rumbles at the warning, a blast plays on impact, and a sizzle plays on every burn tick.

## Map

`tools/make_volcano_map.py` builds `assets/maps/VOLCANO.LVL` from the Grand Canyon layout. It renames the description, names the power-up tiles and places a mirrored set of power-ups. It also checks that the four cone corners are empty. `--check` verifies that the committed file matches the generator. `lvl_tool check assets/maps/VOLCANO.LVL --new-map` reports that the map plays with all four teams and has no findings.

## Rendering (OpenGL 3D)

- `render3d/volcano_3d.inc` re-skins the canyon mesh:
  - The caldera floor is magma convecting under drifting crust plates, with white-hot gaps.
  - The cliffs are columnar basalt with magma seeping from the cracks and a glow at the foot of each wall.
  - The decks get iron treads and frames, lit orange from below.
  - Each vent has a jagged basalt cone with lava rivulets and a boiling crater. Both brighten while the vent warns.
- A dynamic decal pass draws the telegraph ring (modes 0 and 1) and the lava pool (modes 2 and 3). The pool has a splash front, rising and popping bubbles and a crust that creeps in from the rim, then fades while cooling.
- The terrain shader treats `u_hasSimElev == 3` as the volcano. The terraces get charred vesicular basalt, ash drifts, rust cinders and thin glowing fissures, and the last tile before the caldera glows. Hyperrealism debris turns to dark basalt and scoria, with no grass or straw.
- `render3d/vfx_3d_volcano.cpp` (`collect_volcano_vfx`) feeds the existing VFX engine:
  - crater fire, ash columns and embers
  - warning flares and target sparks
  - globule arcs, splash bursts and droplets
  - burning ants, and steam over cooling crust
  - a thermal updraft under every deck and sparks rising out of the caldera
  - warm terrain glows from vents and pools
- All GLSL literals stay within 4095 bytes.
- The native SDL_GPU backend (#339) and the web build still draw the volcano with the canyon look. The hazards play the same in both.

## Verification

- `test_volcano_hazards` covers:
  - the map layout: 4 teams, 3 decks, 4 vents, 8 power-ups, and every target patch on open terrace
  - the phase cycle and the engine following it tick by tick
  - no damage during the warning or eruption, then continuous burning on the lava until death
  - immediate stop on stepping off, and a safe cooling patch
  - the lock-step hash
  - a hazard-free reset when switching to `ISLANDS.LVL`, `SMALL.LVL`, `RAMPDEMO.LVL` and `GRANDCANYON.LVL`
  - four bots playing 2,400 ticks
- Also run `test_moving_platform`, `test_slope_speed` (SS9), `test_gl3d_smoke`, `test_vfx_3d`, `test_scene_list`, `test_pointer_model`, `test_islands_render_406` and `test_app_integration`.
- Capture the proofs with `hyperrealism_preview --mode volcano418 --models-dir <pack> --out <dir>`. This writes `proof_418_volcano_overview.png` (tick 300: molten north-west pool and south-west telegraph) and `proof_418_volcano_lava_hazard.png` (tick 331: south-west arcs over its telegraph next to the bubbling pool).
