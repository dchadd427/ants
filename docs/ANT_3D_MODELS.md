# Procedural 3D Models & Game Packs

For the optional high-detail build from native GLB exports, see [Studio model packs](studio-model-packs.md).

Procedural stylized 3D models (`glTF 2.0` `.glb`) for all six ant classes, 221 map items, and 239-tile PBR terrain of Ants 3D, compiled into deterministic `ANTS3DPK` v1 binary game packs loaded directly by the native and WebAssembly game engine.

## Overhead plants (#510)

At the smallest per-cell scale, the old clover leaf undersides reached as low as 0.40 tiles and the lowest lily petals reached 1.49. The previous flower-only check used a fixed 1.40-tile threshold. At load time the renderer extends short static stems below the lowest clover leaf or petal to give 1.75 tiles of clearance. Roots stay grounded, the crown moves as a unit, and the map footprint stays unchanged. Taller plants and joint-animated flowers retain their authored geometry.

Build the packs with `py -m tools.ant_models.build_game_pack` before running `test_gl3d_smoke` to check all 14 canopies against Walk and CarryWalk vertices, including headgear, for all six classes at both detail levels. The geometry checks run with the dummy SDL video driver. A synthetic stem test also runs without packs.

## Selection tracking (#215)

Ant brackets and health bars follow the current walk, flight and terrain pose. Hill brackets use a fixed ground point. Both use the gameplay projection and actual viewport. Keep HUD translations fractional through GL batching to avoid logical-pixel jumps during pans. Classic sprites retain integer placement.

## Ant classes and animations

The generator in [`tools/ant_models/`](../tools/ant_models/) builds all six playable unit classes on a shared articulated base rig (`base_ant.py`, `leg_rig.py`, `mesh_core.py`, `materials.py`, `textures.py`, `gltf_writer.py`, `lod_profiles.py`):

| Class | Module | Signature gear | Animations |
|---|---|---|---|
| Worker | `ant_worker.py` | Bare expressive head, curved antennae, articulated mandibles | 13 clips (Blink, Idle, Attack, Hit, Walk, Harvest, CantGo, Enter, Hatch, BlownBack, BlownUp, Stunned, Drown) |
| Combat | `ant_combat.py` | Olive soldier helmet with star emblem, rifle, ammo bandolier | 13 clips |
| Thief | `ant_thief.py` | Wide-brimmed yellow hat, dark shades, red bandana, lasso whip | 15 clips (including IdleLookout and Steal) |
| Bomber | `ant_bomber.py` | Rounded helmet with yellow visor brow and `A` insignia, lit bomb | 15 clips (including PlantBomb and DefuseBomb) |
| Swimmer | `ant_swimmer.py` | Diving mask, snorkel with valve, swim flippers, spade | 17 clips (including Swim, Dive, Surface, Shovel, ShovelWater; Swimmer does not drown) |
| Fire | `ant_fire.py` | Yellow firefighter helmet with badge, magnifying glass, extinguisher | 15 clips (including StartFire and Extinguish) |

All 88 animation clips match the original 1998 sprite durations from pixel-free animation metadata (`assets/metadata/anim_meta.bin`, exported by `tools/export_anim_meta.py` from `docs/chd_table4_animations.json`). Hidden effect props (stun stars, splashes, whip segments, fire sparks, foam) stay scaled to zero at rest so rest bounds remain grounded at `Y = 0`. Each class is built at two detail levels (`lod0` near-showcase and `lod1` <= 950 triangles) with `team_slot` material tags (`0`/`1`/`2`) for per-team recoloring.

### Fire Ant abilities (#258)

In `StartFire` (1.76 s), the ant leans forward and squints over a 39-degree lens, recoils at ignition and returns the glass to its belt. At 0.92 s the lens center is `(0.012, 0.414093, 0.648)` in model space. Keep this anchor in sync with `emit_fire_preignition` and `test_fire_ant_vfx.py`. Standalone GLBs show a translucent cone down to Y = 0.002. The game skips the preview cone and flame meshes. During a cast, the lens glints and the visible target receives a glow, sparks and a starter flame. The cast emits no light beams. The regression test in `test_vfx_3d` checks all eight directions and target fog (#509).

In `Extinguish` (1.20 s), the right hand holds the carry handle and the left steadies the hose. The red tank has a silver valve, split levers, pull ring, dial, generic instruction band and retaining strap. Foam follows the flared nozzle through recoil at every detail level.

### Anthill entry and hatching (#250)

All six classes keep their normal 3D scale and original clip durations. `Enter` pivots headfirst above the lip, descends vertically, stays submerged through the deposit or heal beat (43-57%), then reverses to standing. `Hatch` starts submerged and climbs backwards with the abdomen and alternating hind legs first. The ant rights itself only after its head clears the lip.

The clips tuck equipment with rigid transforms and have no `upper_body` scale track. The renderer centers the shaft, seats the pose by up to 0.12 tiles and stops drawing only past 0.94 depth. The clearance test checks the sculpted outer walls with weather gear included, at authored keys and across interpolated 30 Hz poses for every heading.

## Game packs (`ANTS3DPK` v1)

`tools/ant_models/build_game_pack.py` compiles the procedural 3D assets into four deterministic flat binary archives, `.pack.gz` companions (`mtime=0`), and `manifest_3d.json` under `assets/models_3d/` (gitignored):

| Pack | Contents |
|---|---|
| `textures_3d.pack` | Deduplicated shared PBR PNG textures across all material families |
| `ants_3d.pack` | All 6 ant classes x (`lod0` + `lod1`), all 88 animation clips intact, `team_slot` material tags |
| `items_3d.pack` | All 221 map items (food, plants, toys, rocks, power-ups, bombs, anthills, and 5 bridges) plus `item_metrics.json` computed at `kLift = 0.7535541` (`cot(53 deg)`) |
| `terrain_3d.pack` | Procedural 3D PBR `ground.png` (239 64x64 tiles) and smooth RGBA biome weight masks `ground_masks.png` |

Each `ANTS3DPK` v1 file begins with a 16-byte little-endian header (`magic="ANTS3DPK"`, `version=1`, `entry_count`), followed by lexicographically sorted table-of-contents entries (`name_len`, 8-byte aligned `offset`, `size`, raw 32-byte `sha256`, UTF-8 `name`) and 8-byte aligned GLB/PNG/JSON payloads. The C++ engine (`model_pack.cpp`) reads these archives directly with zero zip dependency and verifies payload digests.

## Sculpted Tactical Atelier power-up pickups & atlas icons (issues #214, #470)

All five 3D in-world map power-up pickups (`62:pu_comb`, `63:pu_thief`, `64:pu_bomb`, `65:pu_swim`, `66:pu_mason` in `tools/ant_models/sculpted/`, `tools/ant_models/sculpted_powerups.py`, `tools/ant_models/map_items/items_powerups.py`, and `item_materials.py`, plus the five `FD_*` flower-dropper nectar reveals that embed them) and their matching Map Maker 3D atlas tiles (`assets/ui_3d/mapmaker_atlas_3d/{objects.png,atlas.json}`) use sculpted Tactical Atelier hero meshes and shared 256x256 PBR texture triplets (`atelier_brass`, `atelier_cloth`, `atelier_explosive`, `atelier_lacquer`, `atelier_leather`, `atelier_rubber`) externalized into `textures_3d.pack`:

- **`62:pu_comb` (Combat):** The [draped Combat belt](combat-belt.md) carries twelve stitched pouches and a raised brass buckle. Its standalone model embeds a 512x512 atlas derived from the Atelier maps. The pickup and flower reveal share the packed 256x256 atlas (`scale=0.9348, ox=0.6094, oz=0.5235`).
- **`63:pu_thief` (Thief):** Sculpted golden-tan cloth bandit bandana mask with contoured eye openings, saddle-stitched hems, side knot, and twin flowing tails (`scale=1.0364, ox=0.5312, oz=0.5075`).
- **`64:pu_bomb` (Bomber):** Sculpted knurled-brass and dark-leather aviator goggles with translucent sea-glass lenses framing an explosive charge core and braided unlit hemp fuse (`scale=1.2003, ox=0.5313, oz=0.6718`).
- **`65:pu_swim` (Swimmer):** Sculpted yellow-silicone and matte dark-rubber scuba mask with brushed-brass trim, translucent aqua dive glass, and collared snorkel (`scale=1.0872, ox=0.5000, oz=0.7145`).
- **`66:pu_mason` (Fire):** Sculpted fluted golden-lacquer firefighter helmet with dark cloth lining, leather sweatband, brushed-brass hardware, and raised crimson `'A'` front crest (`scale=1.0815, ox=0.5469, oz=0.4590`).

## Solid prop placement (#217, #468, #713)

The pack builder fits sprites in screen space using X and `Z - kLift * Y`. The renderer adds the pack offsets to the layer-2 drawing anchor. The solid cells used for movement can cover only part of the drawing.

On TREASURE, the full swirled cracker (`373`) draws at (29, 5) and Steak Whiz (`377`) at (32, 5). The steak is printed on the can. There is no separate paste pickup at this spot. Sprite 546 starts 70 pixels left and 50 pixels above the anchor and spans 166 pixels. Its nozzle overlaps the right edge of sprite 542 by two pixels at 32 pixels per tile.

The old rectangle fit shrank the can to 3.92 tiles and centered it on (33, 4), separating it from the cracker. Keeping the pack offsets alone still left both models too narrow because the uniform fit favored height. Both OpenGL and WebGL2 now run `fit_whiz_sprite` once at upload. It restores the two widths from pack metadata and matches the nozzle height using the projected tip of each mesh. The can bypasses rectangle fitting. At full depth the barrel hid workers on row 5, so its depth is capped at 0.4 tile along the camera ray while preserving screen coordinates and shading normals. Depletion, walkable cells and map data are unchanged.

`fit_obstacle` retains natural placement for food and solid anchors. For other static objects with passable anchors it tries an owned solid rectangle with a 0.04-tile inset, then the union bounds with a 0.01-tile inset. Each requires at least 85% of pack scale. On TREASURE only three props have a walkable drawing anchor and solid cells elsewhere. Steak Whiz and Pizza In A Tube bypass the fit. The branch on `stick2a` stays at full size because the occupied cells cover only part of the stick.

### Full TREASURE audit (#717)

The 60 by 60 map has 202 layer-2 anchors (15 foods, 163 other props, 20 pickups and four hills) plus five canopy placements. Compare the union of each sprite's frames against the seated mesh at 53 degrees, using a half-tile offset for canopy entries. Measuring just the first piece of the stick produced a false horizontal shift of 75 pixels. The comparison uses the same terrain, rest poses and 32 pixels per tile for both sides.

- Pizza In A Tube (`389`, column 2, row 28) was pulled north against the solid union. Sprite 558 extends from -37 to +28 pixels vertically. Restoring its projected center to -4.5 pixels moves the Studio tube about 20 pixels south at full scale. No other new collision-fit correction was needed.
- The Studio repacker now matches the projected center after simplification for replacement food, toys, plants and rocks. The meat tin was 7.95 pixels low and 18 percent too narrow. Fit all four stages to the sprite box. Other offsets included the bear body (7.59 pixels low), glasses (5.86 low), chicken (4.32 high) and clovers (8.82 high).
- Account for the renderer's hedge offsets and scale. The 36 vertical hedges move eight pixels south and stop at row + 4 to protect adjacent food. Their taller blades extend north of the sprite. Preserve the four hill entrances, spinning pickup pivots and Steak Whiz nozzle alignment. No changes to collision cells or food depletion.

With packs installed, `test_gl3d_smoke` verifies 181 solid placements across six official maps, including the projected nozzle, cracker edge and pizza tube drawing anchor. Use `--dump-screenshots` to capture `treasure_top.png` without ants and `steakwhiz_verify.png` with workers on neighboring walkable cells.

## Building locally

Requirements: Python 3 with `numpy` and `Pillow`.

```bash
# Build deterministic ANTS3DPK v1 game packs into assets/models_3d/
python3 -m tools.ant_models.build_game_pack --out assets/models_3d

# Build standalone .glb unit models and manifest.json for local inspection
python3 -m tools.ant_models.build_all

# Build a single class into a custom directory
python3 -m tools.ant_models.build_all --only worker --out /tmp/ant_models_out

# Render a headless multi-angle PNG contact sheet
python3 -m tools.ant_models.build_all --render-preview /tmp/ants_sheet.png --team green
```

Generated pack files in `assets/models_3d/` and standalone `.glb` outputs in `tools/ant_models/models/` are gitignored and never committed; CI, desktop installer builds, and the web Docker image build the game packs deterministically during assembly.

## Desktop Electron installers

`.github/workflows/release-installers.yml` builds full-detail desktop 3D packs (`lod0` + `lod1`, without `--web`) once in its `assets-3d` job (`python3 -m tools.ant_models.build_game_pack --out assets/models_3d`), strips the `.pack.gz` companions, and downloads `manifest_3d.json`, `textures_3d.pack`, `ants_3d.pack`, `items_3d.pack`, and `terrain_3d.pack` into `assets/models_3d/` before running `electron-builder` for Windows, macOS, and Linux. `electron-client/package.json` also excludes `!models_3d/*.gz` from `extraResources`.

When packaging an Electron installer locally (`cd electron-client && npm run dist`), generate `assets/models_3d/` first with `python3 -m tools.ant_models.build_game_pack --out assets/models_3d`.

## Docker build stage

`Dockerfile` builds the `ANTS3DPK` v1 game packs and procedural 3D map previews in its own stage (`ant-models-env` -> `ant-models`, pinned `debian:13-slim` with `python3`, `python3-numpy`, and `python3-pil`), leaving the Emscripten `emsdk-warm` stage untouched:

- Runs `python3 -m tools.ant_models.build_game_pack --out models_3d_pack --quiet`, removes the companion `.gz` files (since `builder` gzips `index.data` as a whole), and copies `manifest_3d.json` and the four `.pack` files into `builder`'s `assets/models_3d/` before linking the WebAssembly `index.data` bundle.
- Runs `tools/render_map_preview_3d.py` across `Community-Maps/` and `assets/maps/` using the procedural 3D map atlas (`assets/ui_3d/mapmaker_atlas_3d/`) to produce WebP and PNG previews copied into `/srv/community-maps/previews/` in the `runner` stage.

## Verification

- Procedural 3D model and `ANTS3DPK` v1 pack unit tests: `python3 -m unittest tests.scripts.test_ant_models`.
- Docker build stage and layer caching checks: `tests/scripts/test_docker_layers.py`.
