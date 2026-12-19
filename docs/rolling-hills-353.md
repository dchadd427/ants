# 3D Rolling Hills & Slope Alignment (#353)

## Overview

Wires the deterministic simulation elevation heightfield (`#305`) into both Desktop OpenGL 3.3 and Mobile/Web WebGL2 terrain rendering, entity grounding, contact shadows, and smooth per-ant body slope pitch/roll. Opt-in via `--hills` / `--elevation` on desktop or `hills=1` / `elev=1` in the web player query string so existing flat maps preserve 100% visual and simulation parity.

## Implementation

- **Opt-In Triggers:** Added `rolling_hills` to `ApplicationConfig`, parsed `--hills` and `--elevation` in `application_args.cpp`, populated `sim_.generate_procedural_elevation()` on non-replay match start in `application_match.cpp`, and forwarded `hills=1` / `elev=1` from `web/player_boot.js`.
- **Elevation Heightfield & Subdivided Mesh (`terrain_3d.hpp`, `terrain_3d.cpp`):**
  - Enabled the subdivided chunk mesh on WebGL2 (`64x64` per 32-tile chunk) alongside Desktop (`128x128`) strictly for Pass 0 land when simulation elevation is active; flat WebGL2 maps remain on the 6-vertex quad fast path.
  - Built a pond-safe, border-tapered, anthill-terrace-leveled, 2x Gaussian-smoothed visual heightfield (`[0..1.35]` world tiles) uploaded to a linear 16-bit R+G `RGBA8` texture (`u_elevTex`, bound on unit 12 Desktop / unit 9 WebGL2) with exact matching CPU bilinear `sample_sim_elevation()` and central-difference `sample_slope_gradient()`.
  - Fixed the right/bottom partial-chunk vertical seam (`x >= 32` / `z >= 32`) in `kTileGroundVs` by scaling height-array texel lookups against `min(32, u_mapSizeVs - a_maskOrigin)` and clamping `wetWide` probes inside the 2-tile chunk halo.
  - Split `kTileGroundFsPart2` into `Part2` + `Part3` so every shader string constant stays well below ISO C++'s 65,536-byte limit (`-Woverlength-strings`).
- **Terrain Shading, Grounding & Sloped Ant Tilt (`shaders_3d_world.inc`, `shaders_3d_pbr.inc`, `renderer_3d.cpp`, `units_3d.hpp`, `units_3d.cpp`, `items_3d.cpp`):**
  - Displaced land vertices and folded slope normals into `v_geoNormal` across Desktop Hyperrealism, Desktop/WebGL2 Full Land, and WebGL2 Fast Baked Land.
  - Sampled `u_elevTex` in `kContactShadowVs` so ant contact shadows drape over hillsides without clipping.
  - Passed terrain grounding into `UnitsRenderer3D` and `ItemsRenderer3D` whenever elevation is active while keeping `kHyperWaterY` water-plane offsets and `FireWall` mesh suppression gated strictly on `hyperrealism_active()`.
  - Smoothed per-ant full-body pitch and roll (`±0.42 rad`) along each ant's facing yaw using the existing `i_teamMeta.z > 1.5` vertex shader path (both PBR and shadow passes) and aligned carried lunchbox hand sockets with the tilted body frame.

## Verification

- **Desktop Windows Release (MSVC `/WX`):** `ants`, `test_slope_speed` (4 cases, 38 assertions, 0 failures), and `test_gl3d_smoke` (8 tests, 155,735 assertions, 0 failures, 0 GL errors, 59 draw calls at 1.0x) all built and passed.
- **Emscripten WebGL2 (Clang):** All 260/260 targets compiled cleanly with 0 warnings on modified files and packaged into `dist/`.
- **Mutant Specs & String Audits:** 43 LF-normalized mutant specs (1,728 mutants) passed with 0 failures; all raw GLSL chunks under 4,095 bytes and all concatenated shader constants under 65,536 bytes.
