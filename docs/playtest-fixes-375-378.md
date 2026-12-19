# Playtest Fixes (#375, #378)

**TL;DR:** Bombs planted on sloped ramps now interpolate smoothly from the Bomber's standing surface to the exact target bomb surface with zero snap, Fire Ant casts eliminate NaN/Inf bloom-box flashes and ground pre-ignition flames on elevated tiles, and carrying ants render strictly one lunchbox (suppressing the duplicate standalone prop when the GLB's own animated `Lunchbox` mesh is visible).

## 1. Bomb placement elevation snap on ramps (#375)

- **Cause:** During `PlantingBomb`, the release-to-ground handoff (`items_3d.cpp`) sampled `sample_hyper_height` at the lerped horizontal position instead of smoothly interpolating between the Bomber's standing surface and the target bomb cell surface, and used a hardcoded `1360 ms` duration even on E/W clips (`1400 ms`).
- **Fix:** Use the sim clip's actual `total_duration_ms()` (fallback `1360 ms`), linearly interpolate height from the Bomber's standing tile to `(tc + bm.ox, tr + bm.oz)` plus the release arc, and compensate the local terrain height before passing `y_lift` to `emit_item`. Also allow non-hyperrealism `FireWall` placement (`wallup04`) to sample terrain elevation instead of sitting at `y = 0`.

## 2. Intermittent yellow boxes during Fire Ant cast (#375)

- **Cause:** Unclamped `pow(0.0, y)` / degenerate `normalize()` in the `sunbeam` PBR shader (`shaders_3d_pbr.inc`) and VFX shaders (`shaders_3d_vfx.inc`) can yield `NaN`/`Inf` in the `RGBA16F` HDR buffer, which the separable 9-tap half-resolution warm bloom kernel (`kHyperBloomFs`, tinted warm amber) expands into a sharp rectangular yellow box. In addition, pre-ignition `FireEmitter3D` instances started at hardcoded `y = 0.04f` instead of lifting with `sim_elevation`, and the non-hyperrealism `groundMask` clipped flames in low valleys below `y = 0.012`.
- **Fix:** Reject non-finite HDR samples and clamp bloom input in `kHyperBloomFs`; guard `pow()` bases (`max(..., 1e-4)` / `1e-5`), `normalize(v_worldNormal)`, and `hdrLinear` peak in `shaders_3d_pbr.inc` and `shaders_3d_vfx.inc`; make non-hyperrealism fire `groundMask` relative to `v_baseY`; and lift only pre-ignition `fire_emitters` (index `>= counts.fire_walls`) by `sample_sim_elevation` in `renderer_3d.cpp`.

## 3. Combat Ant renders two lunchboxes when carrying food (#378)

- **Cause:** All 6 hyperreal ant GLBs contain an embedded animated `Lunchbox` mesh node (scaled `0.505` on Combat, `0.427` on the other 5 classes in `CarryWalk`/`CarryIdle`, and animated during `Steal` on Thief) with no `lunchbox_socket` node. `UnitsRenderer3D` unconditionally emitted a second standalone `lunchbox.glb` instance alongside the embedded mesh.
- **Fix:** `extract_lunchbox_rig_info` (`units_3d.cpp`) records per-pose-row embedded `Lunchbox` visibility directly from the baked pose matrix X-basis scale (`> 0.05`). `emit_carried_lunchbox` skips emitting the standalone `lunchbox.glb` whenever the embedded `Lunchbox` mesh is visible at either blended pose row, while still supporting legacy `lunchbox_socket` packs and clips where the embedded box is collapsed.

## Verification

- Release incremental build (`-j 4`) and unit tests: `test_vfx_3d`, `test_gl3d_smoke`, and `test_pointer_model`.
- GLSL chunk lengths verified `<= 4095 B` (`shaders_3d_vfx.inc` max 3611 B, `shaders_3d_pbr.inc` max 3854 B, `renderer_3d_hyperrealism.cpp` max 3545 B).
