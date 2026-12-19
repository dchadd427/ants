# Procedural 3D Models & Game Packs

Procedural stylized 3D models (`glTF 2.0` `.glb`) for all six ant classes, 221 map items, and 239-tile PBR terrain of Ants 3D, compiled into deterministic `ANTS3DPK` v1 binary game packs loaded directly by the native and WebAssembly game engine. See also [`HYPERREALISM_PREVIEW.md`](HYPERREALISM_PREVIEW.md) for the opt-in `--hyperrealism` desktop HDR engine prototype.

## TREASURE.LVL hero items (#216, Phase 1)

The pizza tube, potted meat label, pizza surfaces (`pizza_hero` 2x2 atlas:
crust, cheese, sauce, pepperoni), and minced meat + clover leaflets
(`hero_organic` 2-panel atlas) pack into four dedicated 256 px hero PBR
families so WebGL2 GPU texture-array VRAM stays safely under the 256 MiB
ceiling. Foliage, leaf veins, soil, stone, brushed metal, and six petal
patterns also use 256 px maps. These item materials leave the 26 ant slots
unchanged.

The tin has stamped seams, a folded lid and a riveted pull ring. A spoon hollow,
loose mince and floor crumbs distinguish the depletion stages. The meadow adds
straw tips, folded clover leaves, dew, disc florets, toothed cosmos and spotted
lilies. The disguise keeps its animated bow on 420 and still pose on 421.
Each hill has clustered spoil and team props outside the working hatch.

Run `python -m unittest tests.scripts.test_hero_map_items` for the texture,
GLB, rig and clearance checks. The map collision and two-build pack checks
remain in `test_ant_models.All1998ClipsAndViewerTests`.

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

In `StartFire` (1.76 s), the ant leans forward and squints over a 39-degree lens, recoils at ignition and returns the glass to its belt. At 0.92 s the lens center is `(0.012, 0.414093, 0.648)` in model space. Keep this anchor in sync with `emit_fire_preignition` and `test_fire_ant_vfx.py`. Standalone GLBs show a translucent cone down to Y = 0.002. The game skips the preview cone and flame meshes so only the visible target receives the incoming shaft, three tapered beams, lens glint, sparks and starter flame. These instances share the lightning renderer without counting as storm strikes.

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

## Studio R9.11 power-up pickups & atlas icons (issue #214)

All five 3D in-world map power-up pickups (`62:pu_comb`, `63:pu_thief`, `64:pu_bomb`, `65:pu_swim`, `66:pu_mason` in `tools/ant_models/map_items/items_powerups.py` and `item_materials.py`, plus the four `FD_*` flower-dropper nectar reveals that reuse them) and their matching Map Maker 3D atlas tiles (`assets/ui_3d/mapmaker_atlas_3d/{objects.png,atlas.json}`) use upgraded Studio R9.11 geometry and PBR materials:

- **`62:pu_comb` (Combat):** Crossed espresso stitched-leather & golden-canvas X-bandolier with copper piping/rivets, gleaming polished-brass cartridge pouches, gunmetal-and-crimson diamond center buckle, and knotted crimson-magenta warrior ribbon.
- **`63:pu_thief` (Thief):** Hollow woven-gold domino mask with charcoal stitched domino face-shield overlay, polished-brass eye grommets, brass-cinched twin kite tails, and a gathered leather loot satchel with a peeking gold coin.
- **`64:pu_bomb` (Bomber):** Machined brass aviator goggles with knurled bezels, sky-tinted translucent glass lenses, espresso leather strap, and upright crimson/magenta dynamite stick with gunmetal bands, brass hex cap, and glowing golden starburst fuse spark.
- **`65:pu_swim` (Swimmer):** Lacquered golden-yellow dive mask with brass bezel, deep ocean-aqua curved faceplate glass, ribbed breathing hose rising into a brass-and-steel collared snorkel, and a splayed pair of matte-black mini dive flippers.
- **`66:pu_mason` (Fire):** Deeply-fluted golden-yellow firefighter helmet with brass ribs, eagle crown comb, stitched leather chinstrap, glossy crimson `'A'` emblem shield, and a brass-rimmed magnifying glass resting beside the brim.

## Solid prop placement (issue #217)

The pack builder fits the original sprite in screen space using X and `Z - kLift * Y`. Its `ox`, `oz` and uniform scale preserve the projection for the atlas. They cannot identify the blocked ground beneath a model.
On TREASURE, Steak Whiz (377) has a passable drawing anchor at (32, 5). Its solid body occupies columns 31-34 on row 3 and 30-34 on row 4. The desktop GLB originally spanned X 30.228-34.584 and Z 4.189-6.033.

For static props and food, the renderer intersects the current Layer 2 ownership with the solid bit in the world snapshot. It fits the full rest-pose XZ bounds inside an owned rectangle with a 0.04-tile inset, preserving proportions and never enlarging the pack scale.
This places Steak Whiz inside columns 31-34 on rows 3-4. Foliage, ground decals and objects with no solid body keep their existing placement. The pack format, atlas and simulation are unchanged.

The six-map desktop audit counted 89 of 181 solid prop placements whose original bounding boxes touched passable tile interiors. A bounding box can include empty space, so this measures potential overlap.
With packs installed, `test_gl3d_smoke` checks the fitted GLB bounds against the original map cells even with the dummy video driver. Use `--require-gl --dump-screenshots DIR` for the hidden-window capture `steakwhiz_verify.png` with workers on adjacent passable cells.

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
