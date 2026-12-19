# Hyperrealism Desktop Performance Optimization (Issue #355)

## TL;DR
Optimized Desktop Hyperrealism rendering (`--hyperrealism --hills --quality ultra` with 2K photo assets) on an RTX 2070 from **50.9 FPS (18.84 ms GPU)** to **118.6 FPS (7.94 ms GPU)** at **native 2560x1440** (**2.37x GPU speedup**) and **144.0 FPS (4.79 ms GPU)** at **native 1920x1080** (**2.46x GPU speedup**) with **zero visual quality regression**. Added `--render-scale <0.5..1.0>` (default `1.0`) wired into the existing AMD FSR 1 (EASU + RCAS) upscaler so 3D scenes can optionally run at `0.80` scale (**5.60 ms GPU / 140+ FPS at 1440p**, **3.72 ms GPU / 144 FPS at 1080p**) while keeping 2D HUD and text crisp at native output resolution.

---

## Root Causes Diagnosed

Profiling `TREASURE.LVL` (`ANTS_PERF_LOG=1`, `--hyperrealism --hills --zoom 1.0 --fps-limit unlimited --quality ultra`) revealed four primary GPU bottlenecks:

1. **Terrain (`ground`: 9.58 ms at 1440p / 5.46 ms at 1080p)**:
   - `kTileGroundFs` executed the entire non-photo procedural biome pipeline (two Voronoi gravel layers, 12-tap mud mask blur, cracks, micro-height derivatives) even though 2K photo mode (`u_hyperrealism != 0 && u_hasPhotoTex != 0 && snowMask < 0.01`) unconditionally overwrote its outputs.
   - Presence of `discard` in the land pass disabled GPU Early-Z rejection of terrain fragments covered by opaque models and debris drawn earlier.
   - Dual 3-tap hex-bombing (`tgHexBombPhoto`) sampled both dry sand and wet mud (18 `textureGrad` fetches) on dry pixels, and evaluated 8+6 POM steps plus 29-tap shadow PCF even inside fully cast shadows or under water.
2. **Models (`models`: 6.91 ms at 1440p / 4.55 ms at 1080p)**:
   - `kPbrInstancedFs` contained two `discard` statements (underwater clip + fog-of-war), disabling hardware Early-Z across overlapping grass tufts, flowers, clovers, rocks, anthills, and ant geometry.
   - `units_3d` and `items_3d` submitted all instances inside the wide 10-11 tile shadow-caster margin to the main colour pass (`tris main 935k`, `draws 68`), burning vertex/skinning/fragment time on off-screen casters.
   - Per-fragment ALU hotspots: 16-tap PCF shadows, 4x finite-difference `cuticle()` in `grainNormal()` (64 `hash31` calls/px), software 8-hash `vnoise3()`, un-gated 9-fetch triplanar chitin sampling, and HDRI `atan/acos/textureLod` on ultra-matte surfaces (`rough > 0.72, met < 0.05`).
   - Some high-poly playtest model packs had inverted LOD1 index counts (heavier than LOD0).
3. **Post-Processing (`post`: 1.22 ms at 1440p / 0.71 ms at 1080p)**:
   - `kHyperToneFs` ran 6 `cos/sin` pairs per pixel inside the GTAO loop and never early-exited SSCS rays on full occlusion.
   - `kHyperPostFs` fetched all 4 diagonal FXAA corners even on flat pixels, ran 2 depth fetches across the sharp screen center where bokeh is zero, recomputed constant bokeh tap trig per pixel, and evaluated 20 `sin()` calls per pixel for the 5 time-dependent dust motes.
4. **No Desktop Internal Resolution Scaling**:
   - `fsr1_prog_` was already compiled on desktop, but only Emscripten used it; desktop lacked a `--render-scale` option to decouple 3D HDR scene resolution from native 2D HUD resolution.

---

## Optimizations Implemented

### 1. Terrain & Debris (`shaders_3d_world.inc`, `terrain_3d.hpp/.cpp`, `renderer_3d_hyperrealism.cpp`)
- **Dedicated `hyper_land_prog_` variant** (`#define TERRAIN_PASS_LAND 1`, `#define TERRAIN_HYPER_NODISCARD 1`, `#define TERRAIN_HYPER_PHOTO_FAST 1`) bound on desktop when `hyperrealism && has_photo_tex && snow <= 0.001f`:
  - Removes `discard` in the land pass, restoring full GPU Early-Z rejection behind opaque models and debris.
  - Eliminates the dead non-photo procedural biome pass at compile time (cutting shader register pressure) while preserving Storm puddles/ripples and keeping full Snow/non-photo fallback via `land_prog_`.
- **Gated hex-bombing & POM**:
  - Computes `mTight` / `mudField` first; skips mud hex-bombing (9 `textureGrad` fetches + `mudDetail`) and warp noise on dry ground (`mudField <= 0.09 && mTight <= 0.015`), and skips POM + hex-bombing on fully submerged pond beds (`depth > 0.065`).
  - Inside `tgHexBombPhoto`: skips negligible hex weights (`ws[k] < 0.008`) with weight renormalization and replaces `pow(b, 2.6)` with `b * b * sqrt(b)`.
  - Reduces POM from `8+6` to `5+3` steps, skips the POM self-shadow loop when already in cast shadow (`sh <= 0.04`), and skips dry POM when fully mud-covered (`mudField >= 0.85`).
- **Castano 9-tap bilinear-weighted PCF** replacing 16-tap/29-tap desktop PCF (WebGL2 `#if defined(ANTS_WEBGL)` paths kept untouched).
- **Debris & textures**: 1-tap hardware bilinear shadow in `kHyperDebrisFs`, skip HDRI lookup when `rough >= 0.72`, slightly lighter procedural pebble (`4x6`) and dirt clod (`3x5`) meshes, and `8x` anisotropic filtering (from `16x`) on photo arrays.

### 2. Models, Culling & PBR Shader (`shaders_3d_pbr.inc`, `units_3d.hpp/.cpp`, `items_3d.hpp/.cpp`, `renderer_3d.hpp/.cpp`, `gl_api.hpp`)
- **Desktop Early-Z zero-discard `pbr_hyper_prog_`** (`#define PBR_CLIP_UNDERWATER 1`, `#define PBR_NO_DISCARD 1`, `#define PBR_HYPER_ONLY 1`):
  - Moves underwater `Y < -0.24` clipping to hardware `gl_ClipDistance[0]` (`GL_CLIP_DISTANCE0`) in the vertex shader and compiles without `discard` when `!fog_enabled`, enabling full hardware Early-Z across overlapping foliage/models while eliminating `studioEnv()` register pressure.
  - Automatically falls back to `pbr_prog_` whenever Fog of War is enabled or hyperrealism is off.
- **Tight main-pass frustum partitioning**:
  - `UnitsRenderer3D::collect()` and `ItemsRenderer3D::collect()` partition on-screen instances (`main_instance_count`) ahead of shadow-only off-screen casters (`instance_count`) using zero-allocation 2-pass appends.
  - Main opaque/blended passes draw `main_instance_count` (cutting main-pass triangles `935k -> 566k` and draw calls `68 -> 59`), while shadow passes still render all casters with order-independent XOR static-shadow hashing so the static shadow cache never invalidates.
- **PBR fragment optimizations**:
  - Reuses the 256x256 terrain noise LUT (`u_pbrNoiseTex` on unit 11, channel G adjusted for exact 1-tap 3D value noise) inside `vnoise3()` (replacing 8 `hash31` calls per sample, with hash fallback when unbound).
  - Replaces 4x `cuticle()` finite-difference in `grainNormal()` with a 1-eval clamped screen-space surface gradient (`dFdx`/`dFdy`).
  - Castano 9-tap bilinear-weighted PCF in `samplePbrShadow` (desktop High/Ultra; WebGL2 untouched).
  - Per-axis weight gating (`bn > 0.035`) with `textureGrad` on bind-space triplanar chitin; tighter `antYAbove` / `propYAbove` dust gating and reused prop noise terms; cheap hemisphere fill instead of HDRI `atan/acos/textureLod` when `met < 0.05 && rough > 0.72`.
- **LOD safety guard**: `UnitsRenderer3D` only selects `LOD1` when `lod1.opaque_index_count() < lod0.opaque_index_count()`.

### 3. Post-Processing & `--render-scale` + FSR 1 (`renderer_3d_hyperrealism.cpp`, `renderer_3d.hpp/.cpp`, `application*.hpp/.cpp`, `renderer.hpp/.cpp`)
- **Post-processing ALU & bandwidth**:
  - `kHyperToneFs`: single `cos/sin` + constant `kGoldenRot` matrix rotation in GTAO, early-break in SSCS on `sunOccl > 0.98`, combined `pow(val, 2.288)` in AgX.
  - `kHyperPostFs`: reuses Pass A alpha luma, defers the 4 diagonal FXAA fetches inside `if (lRange >= ...)`, gates bokeh depth fetches to outer lens region (`radialSoft > 0.001 || tiltBand > 0.001`), precomputes 8 constant bokeh offsets, and moves the 5 dust motes' trig calculation to CPU (`u_dustMotes[5]`).
- **Desktop `--render-scale <0.5..1.0>` (default `1.0`)**:
  - Validates finite range `[0.5, 1.0]` in `Application::parse_arguments` and forwards through `Renderer::set_render_scale_3d` -> `Render3DViewParams::render_scale`.
  - Sizes `hyper_fbo_` (or desktop non-hyper `scene_fbo_`) to `round(gl_vp * render_scale)`, scales GTAO/lens radii proportionally so world-space optics stay identical, writes Pass B into a lazy `RGBA8` `hyper_upscale_fbo_` only when `< 1.0`, and upscales via `draw_fsr1_upscale` (EASU + RCAS) before 2D overlays/HUD draw at full native resolution.

---

## Measured RTX 2070 Results (`TREASURE.LVL`, Ultra, 2K Photo Assets, Rolling Hills)

Command baseline/after: `--map assets/maps/TREASURE.LVL --hyperrealism --hills --zoom 1.0 --fps-limit unlimited --quality ultra --windowed --seed 42 --start-card-seconds 0` (`ANTS_PERF_LOG=1`, steady-state perf window):

| Resolution | Mode | FPS | Total GPU | `sh` | `g` (Terrain) | `m` (Models) | `w` | `bl` | `p` (Post) | Main Tris | Draws | Speedup (GPU) |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **2560x1440** | Before (Native 1.0) | 50.9 | 18.84 ms | 0.37 | 9.58 | 6.91 | 0.26 | 0.49 | 1.22 | 935k | 68 | 1.00x |
| **2560x1440** | **After (Native 1.0)** | **118.6** | **7.94 ms** | 0.37 | **3.39** | **2.22** | 0.24 | 0.49 | 1.23 | **566k** | **59** | **2.37x** |
| **2560x1440** | **After (FSR1 0.80)** | **140.6** | **5.60 ms** | 0.36 | **2.27** | **1.65** | 0.19 | 0.04 | 1.10 | **565k** | **59** | **3.36x** |
| **1920x1080** | Before (Native 1.0) | 81.6 | 11.76 ms | 0.45 | 5.46 | 4.55 | 0.18 | 0.41 | 0.71 | 935k | 68 | 1.00x |
| **1920x1080** | **After (Native 1.0)** | **144.0*** | **4.79 ms** | 0.37 | **1.97** | **1.57** | 0.16 | 0.04 | 0.68 | **566k** | **59** | **2.46x** |
| **1920x1080** | **After (FSR1 0.80)** | **144.0*** | **3.72 ms** | 0.37 | **1.43** | **1.12** | 0.12 | 0.04 | 0.65 | **566k** | **59** | **3.16x** |

*\*Capped at 144 Hz display refresh (208 FPS native / 268 FPS FSR1 GPU headroom).*

---

## Verification & Audits
- **Visual parity**: Side-by-side 2560x1440 screenshots (before vs. after native 1.0 vs. after FSR1 0.80) verified indistinguishable terrain POM relief, pebbles/debris, mud transitions, ant chitin/dust, foliage shadows, and crisp native HUD/text in FSR mode.
- **Weather & fallback smoke**: Verified zero stderr/GL errors across `--fog` (`pbr_prog_` fallback + FSR1), `--lighting snow` (`land_prog_` snow fallback), `--lighting storm` (puddles + ripples), non-hyperrealism `--render-scale 0.80`, and invalid `--render-scale` rejection (`0.2`, `1.5`, `abc`).
- **Build & tests**: Built cleanly with `-DANTS_WERROR=ON`. `test_slope_speed` (4/4), `test_vfx_3d` (unit/shader suites 9/9 + live GL draw/occlusion/17-map sweeps), and `test_gl3d_smoke` (unit/shader suites 6/6 + live 0-GL-error render) verified.
- **Pre-push audits**:
  - All 8 touching mutant specs passed LF-normalized match checks (`0` failures).
  - All raw GLSL string literal chunks verified `<= 4095` bytes each and `<= 65535` bytes concatenated for macOS `-Woverlength-strings` compatibility.
  - Modified C++ hunks audited for GCC/Clang `-Werror=conversion` and `-Werror=sign-conversion`.
