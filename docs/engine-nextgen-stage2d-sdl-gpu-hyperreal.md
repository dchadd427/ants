# Epic #339 Stage 2 Milestone D: Hyperrealism PBR visual parity on SDL_GPU

Part of the [next-generation engine upgrade](NEXTGEN_ENGINE_UPGRADE.md). Milestone C ([live 3D gameplay wiring](engine-nextgen-stage2c-3d-gpu-wiring.md))
brought real-time 3D gameplay onto native Direct3D 12, Vulkan and Metal through `SDL_GPU`. Milestone D (#414) upgrades the native `SDL_GPU`
shaders and `Gpu3DWorldRenderer` to match OpenGL Hyperrealism visual parity across terrain, shorelines, pond water, Swimmer readability,
per-pixel GLB textures, overhead foliage occlusion, Grand Canyon cliffs and moving platforms, AgX tone mapping and backyard outer surround.

## What changed

### 1. Rich PBR terrain, rounded material transitions and gradual wet shorelines
- **8-layer procedural albedo array (`256x256x8` sRGB):** grass with blade streaks, garden soil loam, weathered fieldstone, warm shoreline sand,
  dark damp mud, mineral slate paving, warm terracotta-ochre Grand Canyon sandstone mesa, and velvety mossy backyard surround (`make_terrain_albedo_layer`).
- **Rounded organic transitions game-wide (`build_heightfield`, `gpu3d_terrain.hlsl`):** per-tile material weights (`R` dirt/sand, `G` mud, `B` slate)
  and a signed shoreline distance field (`A`, centered at `0.50` along the waterline) undergo two passes of `3x3` weighted corner-rounding
  smoothing (`(4, 2, 1)/16`), uploaded as an `R8G8B8A8_UNORM` material texture (`material_tex_`) and sampled through a 2-octave world-space domain
  warp with high-frequency grain feathering. Square 90-degree tile seams and blocky island corners disappear across every map and every material pair.
- **Gradual wet-bank shoreline blending (#388 parity):** banks smoothly slope into sculpted pond basins, darken and drop roughness near the
  waterline, and blend into sandy pebbled pond beds lit by animated Voronoi sunlit caustics.
- **Crisp PCF shadows (`gpu3d_shadow.hlsli`):** upgraded from a 3x3 grid to a deterministic 13-tap Poisson disc with hardware 2x2 bilinear
  comparison per tap, eliminating shadow-edge banding while preserving cross-API Direct3D 12 / Vulkan parity.

### 2. Clear animated backyard pond water and Swimmer visibility (#406 parity)
- **Seamless curved water surface (`gpu3d_fx.hlsl`, `gpu3d_world.cpp`):** renders a single map-spanning water surface sheet clipped smoothly in
  `ps_water` against the exact same domain-warped, corner-rounded shoreline field as `vs_terrain`/`ps_terrain`, eliminating rectangular water-strip
  edges and double-blend seams.
- **Crystal-clear pond transparency and Voronoi caustics:** `baseAlpha` spans `0.10` in the shallows to `0.18–0.20` in deep pond centers with a
  crisp translucent aqua-teal tint, multi-directional animated ripples, sunlit Fresnel reflections and a soft organic shoreline foam meniscus.
- **Swimmer readability (`gpu3d_pbr.hlsl`, `gpu3d_world.cpp`):** swimming ants ride just below the surface (`kGpuWorldSwimmerSwimDepthFrac = -0.40`,
  `kGpuWorldSwimmerHoverDepthFrac = -0.38` with gentle buoyant bob), and `ps_model` applies the #406 light aqua underwater tint plus subtle
  sunlit caustics so the green shell, oxygen tank, snorkel, goggles and flippers remain clearly visible underwater.

### 3. Per-pixel GLB textures, overhead foliage occlusion and Grand Canyon support
- **Per-pixel GLB `Texture2DArray` sampling (`convert_baked_glb`, `gpu3d_pbr.hlsl`):** decoded GLB base-color PNG textures are packed into a
  per-mesh `SDL_GPU_TEXTURETYPE_2D_ARRAY` (up to `512x512`, keeping native pack resolution) and sampled per pixel in `ps_model` with alpha cutout
  (`clip(tex.a - 0.35)`), replacing Stage 2C vertex-corner color baking so foods (pepperoni pizza, pretzels, candles, snacks), anthill caps,
  flowers and ants render at full photographic sharpness. Ants also prefer `lod0` over `lod1` for crisp close-up detail.
- **#406 overhead prop/foliage depth ordering (`gpu_is_overhead_prop`, `Gpu3DModelLayer`):** mirrors `ItemsRenderer3D::is_overhead_prop`
  (tall props `>= 0.60` tiles plus grass, flowers, clovers and mushrooms; excluding bolts, screws, puddles, spills and bridges). `Gpu3DSceneRenderer`
  draws opaque batches in strict order `Ground -> PowerUp -> Unit -> Overhead`, ensuring tall foliage and props tower cleanly over power-ups
  and units underneath while terrain cliffs occlude normally.
- **Grand Canyon (`GRANDCANYON.LVL`, #379/#400 parity):**
  - `build_heightfield` encodes the `3.912`-tile mesa rim and deep gorge with corner-rounded recessed sandstone bays while keeping the three
    platform dock berths straight and flush.
  - `vs_terrain` / `ps_terrain` render stratified terracotta sandstone cliff faces, warm mesas and a meandering sunlit turquoise canyon river
    with animated specular ripples.
  - `make_canyon_deck_mesh` and `make_canyon_piers_mesh` render the three `4x3` timber-plank / black-iron / brass-rivet moving platforms and six
    stone-and-iron dock piers, casting real-time PCF shadows onto the gorge below.
  - Centerpiece 4-bite pepperoni pizzas, lunchboxes and riding ants inherit exact sub-tile platform `deck_offset` and `3.912`-tile elevation,
    matching `Camera3D` picking via `Gpu3DWorldRenderer::sample_sim_elevation`.

### 4. AgX filmic tone mapping and organic outer surround
- **AgX tone mapping (`gpu3d_composite.hlsl`):** replaces the Stage 2B ACES fit with Troy Sobotka's AgX inset/outset matrices, 6th-order contrast
  curve, ~5800K natural midday outdoor white balance (`0.972, 1.000, 1.036`), cinema linear contrast (`2.288`), subtle saturation lift (`1.14`)
  and exact sRGB encoding.
- **Backyard and canyon outer surround (`gpu3d_terrain.hlsl`, `gpu_surround_berm`, `gpu3d_world.cpp`):** extends the terrain `12` tiles past the
  playable bounds with an undulating mossy backyard berm (or sandstone canyon mesa outside the open gorge) plus deterministic perimeter foliage
  and rock scatter seated flush on the berm.

## Recompiled multi-API shader blobs

All 18 shaders in `src/ants_app/shaders/gpu3d_*.hlsl` were recompiled cleanly via `tools/compile_gpu_shaders.py --only 3d` into
`src/ants_app/render3d/gpu3d_shaders.inc` + `gpu3d_shaders/*.inc`:
- **DXIL (Direct3D 12):** 130,708 B
- **SPIR-V (Vulkan):** 302,072 B
- **MSL (Metal):** 236,676 B

## Verification

- `test_gpu3d_rhi`: **539 passed, 0 failed** (Direct3D 12 + Vulkan with debug validation on, 0 warnings; cross-API `mean_abs_diff = 0.098`).
- `test_gpu3d_gameplay`: **368 passed, 0 failed** (Direct3D 12 + Vulkan + `SDL_VIDEO_DRIVER=dummy` `218/218`, 0 GPU validation warnings):
  - Direct3D 12 vs Vulkan parity: `0.152 / 255` mean difference.
  - Live Vulkan `960x540` median frame: **2.16 ms**.
  - Live Direct3D 12 `1920x1080` `ISLANDS.LVL` median frame: **5.91 ms** (`132,505` world colors, Swimmer visible underwater, rounded shorelines, overhead foliage, textured foods).
  - Live Direct3D 12 `1920x1080` `GRANDCANYON.LVL` median frame: **8.70 ms** (`116,939` world colors, rounded sandstone cliffs, `3` moving `4x3` decks, centerpiece pepperoni pizzas).
- Regression suites (Windows x64 Release, `-DANTS_WERROR=ON`): `test_gpu2d_backend` (40/40, `max_rgb_diff=0`), `test_gl3d_smoke` (149,149 assertions),
  `test_moving_platform` (pass), `test_slope_speed` (9 cases / 4,237 assertions), `test_islands_render_406` (43 assertions),
  `test_pointer_model` (3,632 checks), `test_scene_list` (175 checks).
- GCC 13 (`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings -Werror`): **0 warnings** across all modified C++ files.
- Hygiene & mutant checks: `tools/check_hygiene.py` clean across all modified/added files (no local paths, IPs, hostnames or provider names);
  0 mutant specs affected by the `gpu3d_*` files.
