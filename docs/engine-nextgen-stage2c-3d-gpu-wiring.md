# Epic #339 Stage 2 Milestone C: live 3D gameplay on the SDL_GPU RHI

Part of the [next-generation engine upgrade](NEXTGEN_ENGINE_UPGRADE.md). Milestone A added `SdlGpu2dBackend` (2D HUD on SDL_GPU) and
Milestone B the [3D RHI and shader pipeline](engine-nextgen-stage2b-3d-gpu.md). Milestone C wires the game into that RHI: with
`--gpu-backend sdl-gpu` the match, the start-menu fly-over and the HUD all run natively on Direct3D 12, Vulkan or Metal through one
`SDL_GPUDevice` and one swapchain.

The OpenGL path (`--gpu-backend gl`, `Gl2dBackend` + `Renderer3D`) and the classic 2D backends are unchanged. `gl` stays the default.

## What happens per frame

```
Renderer::render_world (3D view active on SdlGpu2dBackend)
  scene_list::build(...)                      same fog-gated SceneList as the OpenGL 3D path
  Renderer::render_world_gpu3d
    SdlGpu2dBackend::begin_external_target()  flushes 2D batches, returns the RGBA8 HUD canvas
    Gpu3DWorldRenderer::render_world
      build_frame   terrain (dirty-tracked) + water rects + instanced meshes + VFX from SceneList,
                    Camera3D vp_world -> gl_clip_to_gpu_clip, placement inside the canvas
      render        own command buffer: instance uploads, shadow pass, HDR scene pass, FSR 1 / blit composite
  2D overlays (selection brackets, health bars) through the Renderer3D-compatible overlay projection
HUD draws on top through the normal 2D path; present() blits the canvas to the swapchain
```

Mouse picking needs nothing new: `Camera3D` is a bijection with the 2D `ViewportCamera` on the ground plane, and on elevated maps the
camera's elevation sampler reads the bridge's heightfield. Screenshots read the canvas back, so they include the 3D world and the HUD.

## Files

| File | What |
|---|---|
| `include/ants_app/render3d/gpu3d_world.hpp` | `Gpu3DWorldRenderer` and the GPU-free helpers |
| `src/ants_app/render3d/gpu3d_world.cpp` | device / packs / meshes / terrain resources, `build_frame`, `render` |
| `src/ants_app/render3d/gpu3d_world_assets.cpp` | procedural meshes, GLB conversion, heightfield, albedo, clip and placement math |
| `src/ants_app/renderer_gpu3d.cpp` | `Renderer` side: canvas hand-off, view parameters, overlay projection, elevation sampler |
| `tests/test_app/test_gpu3d_gameplay.cpp` | suite 3.61 |

`Renderer::enable_view_3d` now accepts `BackendKind::Gpu2d` and builds a `Gpu3DWorldRenderer` on `SdlGpu2dBackend::gpu_device()`;
`renderer_3d()` stays null in that mode, `gpu_world_3d()` returns the bridge.

## The bridge

- **Terrain.** One R16_UNORM texel per tile from `TileCell::elevation` (millitiles); water tiles sink 0.20 tiles so the shader's sand
  band forms the banks. Render space is gameplay space lifted by the deepest basin; the view-projection subtracts the lift again, so the
  picture lines up with `Camera3D` exactly. The heightfield is uploaded on level change and when a 60-frame terrain signature check (terrain
  type, surface, elevation of every cell) sees an edit, never every frame. Albedo is a procedural 4-layer array (grass, dirt, rock, sand).
- **Water.** Per-row runs of water tiles (same elevation) become Stage 2B water rectangles.
- **Meshes.** With the `models_3d` packs installed, ants (`ant_<class>_lod1.glb`, LOD0 as fallback) and items (`items_3d.pack`, same CHD-id /
  animation-name lookup as `ItemsRenderer3D`) go through `bake_glb_cpu`, then `convert_baked_glb`: material base color times the base texture
  sampled at each vertex UV becomes the vertex color, team-slot vertices get a neutral base so the team color reads exactly, glTF materials
  map onto the 8-entry frame material table, blend batches are left out, rigid-node pose rows go into an RGBA32F pose texture. Without packs
  every ant class and item kind has a procedural mesh, so the 3D view never fails for missing art.
- **Instances.** Ants: `draw_x / draw_y`, terrain or water height, `kFacingYawRad` yaw, clip from the unit state (walk, carrywalk, swim,
  attack, hit, stunned, drown, death, idle), pose row from `clip_elapsed_ms`, team id with full tint. Structures: static decor, food,
  anthills, bridges, fire walls, bombs, lunchboxes and power-ups (hover and spin) at the pack metrics' offset and scale. Plants from the object
  list. One instance buffer per mesh, written whole each frame so SDL_GPU cycles it.
- **VFX.** Fire-wall flames and smoke, bomb fuse sparks, power-up auras, selection rings colored by health, the hill-selection ring, swim
  ripples, burn flames and scene effects (explosions, splashes, smoke) as Stage 2B billboards and ground discs.
- **Placement.** `compute_world_placement` repeats `Renderer3D`'s backing-pixel math (`CanvasLayout` letterboxing of the camera view into the
  output pixels). If the view ever leaves the canvas, the destination is clamped and an NDC crop keeps the projection undistorted.
- **FSR 1.** `--render-scale` (0.5 to 1.0) is the Stage 2B render scale: EASU + RCAS when below 1, a blit otherwise.
- **Menus.** The start-menu fly-over camera (`FlyoverCamera3D`) renders through the same bridge with its perspective matrix.

## Debugging

- `SDL_GPU_DRIVER=direct3d12|vulkan|metal` picks the driver (SDL hint).
- `ANTS_GPU_DEBUG=1` turns on the SDL_GPU debug layer for `SdlGpu2dBackend` (D3D12 / Vulkan validation).

## Verification (Windows x64, MSVC, `-DANTS_WERROR=ON`)

`test_gpu3d_gameplay` (suite 3.61):

- Headless pure checks (also under `SDL_VIDEO_DRIVER=dummy`): procedural meshes (index ranges, team slots, feet on the ground), material
  slots, facing yaw, clip keys and pose rows, `ISLANDS.LVL` heightfield (water area equals the water cell count, land at the lift, basins
  lower), the terrain signature, the classic-map flat lock (#405), placement and NDC crop, albedo layers, and real GLB conversion when the
  packs are present.
- Headless Direct3D 12 and Vulkan devices with validation on, real `ISLANDS.LVL` simulation frames: ants, items, water and VFX drawn, more
  than 2,000 distinct colors, one terrain upload across 12 frames, a second one after a terrain edit, bit-exact determinism, ants change the
  image, FSR 1 at 0.75 close to native, Direct3D 12 / Vulkan parity (mean difference about 0.000003 / 255).
- Live hidden window per driver: a real `Renderer` on `SdlGpu2dBackend` boots the 3D view, renders 30 `TREASURE.LVL` simulation frames with
  the HUD drawn on top, reads the canvas back (world and HUD both present), checks the overlay projection and frame pacing.
- Zero SDL GPU warnings or errors in all of the above.

Also: the full `ctest` suite (including `test_gpu2d_backend`, `test_gpu3d_rhi`, `test_gl3d_smoke`, `test_pointer_model`, `test_camera_3d`,
`test_scene_list`, `test_app_integration`), GCC 13 `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings
-Werror` on every changed C++ file, and a 1920x1080 Direct3D 12 run of the real game (`--gpu-backend sdl-gpu --map ISLANDS.LVL`).

## Not done yet (next steps)

- **Visual parity with the OpenGL world** (tile atlas terrain, fog-of-war shading on the ground, glows, sky, hyperrealism photo assets,
  blend batches, skinned blend weights, LOD switching, death skulls, weather) needs more Stage 2B shader families; the bridge already carries
  the data paths.
- **3D HUD widgets that render through `Renderer3D`** (podium, ant portraits, lunchbox / power-up icons) fall back to their 2D versions.
- **Metal:** the MSL is generated and the bridge is API-neutral, but it has not been run on macOS yet.

## Elevated terrain and deck motion (#446)

Grand Canyon and Volcano share a grid size and platform schedule. They need different OpenGL textures. Canyon stores two bank widths per sample along the river. Volcano stores one coverage value per cell so the shader can match the rounded caldera walls. Reading widths as coverage discarded the basalt before shading. The south face now runs from the terrace height to the lawn on each side, leaving the channel open.

The mesa uses a continuous sand material across the underlying tile boundaries. Both renderers lift the riverbed and basalt while keeping surface variation, normals and shadows. Regenerate the embedded GPU shader with `tools/compile_gpu_shaders.py --only 3d` after editing HLSL.

Deck rendering interpolates absolute positions over a simulation tick. Food and riders use that position relative to the current logical column. Apply translation after fitting a model to solid cells, since fitting can recenter the model. Damage and healing use the projected ant anchor and health-bar clearance, including the last terrain position when the ant disappears.

For regression checks, run `test_gpu3d_gameplay` through a full simulated ferry cycle and `test_gl3d_smoke --require-gl` with the model packs installed. Pass `--photo-dir` with the photo assets and `--dump-screenshots` with an output directory to inspect both maps. Check both south edges and compare the rims to the outer sand. Run the health mark, health change, HUD and GPU RHI suites alongside these checks.

Release verification passed all six suites under MSVC and GCC 13. Live OpenGL passed on both, and Windows Direct3D 12 and Vulkan passed. After rebuilding all renderer consumers and switching the Linux Vulkan run from offscreen to X11, the first run exceeded the single-frame limit and the repeat passed. The photo shader compiled separately. The captures used the standard assets because the optional photo set was unavailable. All 179 affected mutations applied after LF normalization. The wider scan found an unrelated stale Map Maker mutation.
