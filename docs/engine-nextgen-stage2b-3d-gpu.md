# Epic #339 Stage 2 Milestone B: SDL_GPU 3D RHI and shader pipeline

Part of the [next-generation engine upgrade](NEXTGEN_ENGINE_UPGRADE.md). Milestone A added `SdlGpu2dBackend` (2D HUD on SDL_GPU). Milestone B adds the
3D layer underneath: a small render hardware interface (RHI) on SDL_GPU, the four core 3D pass families as HLSL compiled to DXIL / SPIR-V / MSL,
and a scene renderer that composites the 3D world into the same canvas the 2D HUD draws into. One `SDL_GPUDevice`, one canvas, one native
swapchain (Direct3D 12, Vulkan or Metal), no OpenGL and no DWM interop.

The OpenGL 3.3 / WebGL2 path (`Gl2dBackend` + `Renderer3D`) is untouched and stays the default (`--backend gl`). Wiring the game's `SceneList`
into this renderer is the next milestone (see [Handoff](#handoff-milestone-c-stage-3-stage-4)).

## Architecture

```
SdlGpu2dBackend (Milestone A)          owns SDL_GPUDevice + window swapchain + RGBA8 HUD canvas
  begin_external_target()  ----------> flushes 2D batches, hands the canvas to the 3D composite
render3d::gpu::Gpu3DDevice             attach(device) borrows it | create_headless() owns one (tests, offscreen)
  GpuBuffer / GpuTexture / GpuSampler / GpuPipeline   move-only RAII wrappers
  Gpu3DContext                         per-frame recording: staged uploads (one transfer buffer, one copy pass),
                                       render passes, binding, uniform pushes, draws, submit / submit-and-wait
render3d::gpu::Gpu3DSceneRenderer      11 pipelines over 18 shaders, frame order:
  1 copy pass     instance uploads (water, billboards, discs, beams)
  2 shadow pass   2048^2 depth-only directional map: terrain heightfield + instanced models (depth bias)
  3 scene pass    RGBA16F HDR + depth at the FSR render scale: terrain, PBR models, water, discs, billboards, beams
  4 composite     FSR 1 EASU + RCAS (scale < 1) or a native blit, ACES tone map + sRGB encode, into a sub-rect of the canvas
```

Then the HUD draws on top through the normal 2D path and `present()` blits the canvas to the swapchain.

| File | What |
|---|---|
| `include/ants_app/render3d/gpu3d_device.hpp`, `src/ants_app/render3d/gpu3d_device.cpp` | RHI: device, RAII resources, pipeline builder, context, pure math helpers |
| `include/ants_app/render3d/gpu3d_scene.hpp`, `src/ants_app/render3d/gpu3d_scene.cpp` | scene renderer, frame / instance / constant layouts |
| `src/ants_app/shaders/gpu3d_*.hlsl`, `gpu3d_*.hlsli` | HLSL 6.0 sources (one source for all three APIs) |
| `src/ants_app/render3d/gpu3d_shaders.inc`, `gpu3d_shaders/*.inc` | generated blobs, one file per shader (index + 18 files) |
| `tools/compile_gpu_shaders.py` | offline shader build (2D and 3D) |
| `include/ants_app/render_backend_gpu.hpp` | `SdlGpu2dBackend::begin_external_target()`, `canvas_format()` |
| `tests/test_app/test_gpu3d_rhi.cpp` | suite 3.60 |

### Pass families

| Pass | Shaders | Notes |
|---|---|---|
| Terrain | `vs_terrain`, `vs_terrain_shadow`, `ps_terrain` | Grid displaced in the vertex stage from an R16_UNORM elevation texture (bilinear), normals from central differences, 4-layer sRGB albedo 2D array (grass / dirt / rock / sand) blended by height, slope and water line |
| Instanced PBR models | `vs_model`, `vs_model_shadow`, `ps_model` | Same vertex / instance layout as `shaders_3d_pbr.inc` (node, team slot, material, flags; position + yaw, pose row + clip cap + scale, team). RGBA32F pose texture (3 texels per node, one row per frame, two rows interpolated). Team tint, 8-entry material table, optional albedo array |
| Shadow | `ps_depth_only` + the two shadow VS | Comparison sampler, 3x3 hardware PCF, slope-scaled bias |
| Water and VFX | `vs/ps_water`, `vs/ps_billboard`, `vs/ps_disc`, `vs/ps_beam` | Analytic sine-wave water with Fresnel sky reflection and shadowed specular; billboards (smoke alpha, flame and spark additive, split into two instance ranges); ground rings / auras; camera-facing jittered lightning ribbons |
| Composite | `vs_fullscreen`, `ps_composite_easu`, `ps_composite_blit` | Direct HLSL port of the GL `kWebFsr1Fs` (12-tap EASU + inline RCAS) |

### Conventions

- World: +Y up, 1 unit = 1 tile. Matrices are `Mat4f` column-major, uploaded as is (`mul(M, v)` in HLSL equals GLSL `M * v`).
- Clip space: SDL_GPU uses z in [0, 1]. `gl_clip_to_gpu_clip()` converts the existing `Camera3D` matrices (`z' = 0.5 z + 0.5 w`); the suite checks
  it against the real 53-degree oblique camera. `mat4_ortho_gpu` / `mat4_perspective_gpu` / `directional_light_view_proj` build GPU-space
  matrices directly.
- Constant blocks are all `float4` / `float4x4`, so DXIL and SPIR-V layouts are identical (`static_assert`ed sizes: 208, 304 and 48 bytes).
- Binding slots follow `SDL_CreateGPUShader`: vertex textures `(t, space0)` / set 0, vertex uniforms `(b, space1)` / set 1, fragment textures
  `(t, space2)` / set 2, fragment uniforms `(b, space3)` / set 3. MSL uses `--msl-decoration-binding`, so binding N is `texture(N)` /
  `sampler(N)` / `buffer(N)`. No storage buffers in shaders (their MSL numbering differs from SPIR-V's), pose data uses textures.
- Depth format: D32_FLOAT, then D24_UNORM, then D16_UNORM, picked with `SDL_GPUTextureSupportsFormat`.
- Upload staging: whole-buffer writes cycle (no stall on frames in flight); partial writes keep the rest of the buffer.

## Shader build

```
python3 tools/compile_gpu_shaders.py            (2D and 3D)
python3 tools/compile_gpu_shaders.py --only 3d
```

- `dxc` must have SPIR-V code generation. The `dxc.exe` in the Windows SDK does **not** ("SPIR-V CodeGen not available"); use the official
  DirectXShaderCompiler release (or the Vulkan SDK one) and point `ANTS_DXC` at it.
- `spirv-cross` (Khronos, builds in a minute with CMake) generates the 3D MSL; point `ANTS_SPIRV_CROSS` at it.
- `-WX` is on for every shader; DXIL builds pass `-Wno-ignored-attributes` because DXIL ignores the `[[vk::...]]` attributes by design.
- The 3D blobs are written one file per shader at 32 bytes per line, so the largest (the FSR 1 composite) stays well under the 1,500-line
  production-file base. The 2D output is byte-identical to Milestone A's.
- The game build needs none of these tools: the blobs are checked in.

## CLI

`--gpu-backend sdl-gpu|gl|sdl` is an alias of `--backend gpu|gl|sdl` (also `--backend sdl-gpu`). The default is still `gl`.

## Verification (Windows x64, MSVC, `-DANTS_WERROR=ON`)

`test_gpu3d_rhi` (suite 3.60), 537 checks:

- Headless (also under `SDL_VIDEO_DRIVER=dummy`): every shader in every format (DXBC / SPIR-V magic, MSL entry points), format priority,
  sampler / uniform counts, clip conversion against `Camera3D`, projection and light math, FSR plan, height encoding, depth / texel tables,
  constant packing, unit meshes, `--gpu-backend` parsing, uninitialized safety.
- Per native driver (Direct3D 12 and Vulkan here, both with debug validation on): 11 pipelines, a full frame (3 passes, 10 draws, more than
  3,400 distinct colors), bit-exact determinism, pass isolation (shadows, models, VFX, water and pose animation each change the image), FSR 1
  at 0.75 (mean difference about 2 / 255 from native), sub-rect composite that leaves the rest of the target untouched, the real `Camera3D`,
  zero SDL GPU warnings or errors.
- Cross-API parity: the Vulkan frame matches the Direct3D 12 frame with a mean difference of about 0.001 / 255.
- Live: a hidden window where `SdlGpu2dBackend` owns the device and swapchain, the RHI attaches to it, the 3D world composites at render scale
  0.8 under a HUD bar, a HUD widget is drawn after it, the pixels are read back and the frame is presented.
- `ANTS_GPU3D_DUMP=<folder>` writes the reference frames as PNG for a visual check.

Also: GCC 13 `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings -Werror` on every changed C++ file
(0 warnings); the full `ctest` suite.

## Handoff (Milestone C, Stage 3, Stage 4)

- **Milestone C, game wiring:** with `--backend gpu`, `Renderer::enable_view_3d` still refuses 3D (it needs `Gl2dBackend`), so the match uses the
  2D world. Next: build a `Gpu3DFrame` from `SceneList` (terrain elevation from the level, GLB packs through `gltf_gpu` into
  `Gpu3DModelVertex` + pose textures, `vfx_3d_collect` output into billboards / discs / beams), take the camera from `Camera3D`
  (`gl_clip_to_gpu_clip(vp_world)`), and composite into `map_view_rect` through `begin_external_target()`.
- **Visual parity** with the GL world shaders (2,000-line `shaders_3d_world.inc`: tile atlas, masks, fog of war, glows, ripples, sky) is not
  attempted here; the Stage 2B shaders are the pipeline foundation.
- **Metal:** the MSL is generated and structurally checked, but it has not been compiled on macOS yet. Run `test_gpu3d_rhi` on a Mac.
- **Stage 3 (WebGPU):** the same HLSL can go to WGSL (via SPIR-V and Tint / Naga); the RHI keeps all API calls in two files.
- **Stage 4 (KTX2 / BC7 / ASTC):** `Gpu3DTextureDesc` already takes any `SDL_GPUTextureFormat`; add block-compressed uploads (row pitch in
  blocks) to `Gpu3DDevice::upload_texture`.
- **Later:** mip chains, MSAA, timestamp queries (SDL_GPU has none yet), and a per-frame transfer ring instead of the one grown buffer.
