# Deep, organic backyard perimeter (#401)

## TL;DR

The #387 earthen ridge still read as a ruled rectangle and stopped a few tiles out. The boundary now wobbles, and the yard behind it is built in three bands that run well past the farthest camera pan. The playable rectangle, picking, fog and the shadow atlas are untouched. All new geometry sits outside the map.

## What changed

All of it lives in the meadow apron (`kMeadowApronVs` / `kMeadowApronFs`), so it reuses the existing instanced per-tile sections. No new draw calls, buffers or textures.

**Broken-up boundary**
- The earthen crest's height and width follow a slow noise along the edge (`edgeWobble`) instead of a constant ridge.
- The soil/turf boundary is warped by `edgeWarp`, so turf creeps toward the border in places and soil spreads outward in others. The photo and procedural paths share the warp.
- Damp soil darkens near the border and carries moss patches (`dampSoil`).
- Each tile section adds one clumped dirt mound just outside the crest.

**Inner band (0-3 tiles out)**
Moss, gravel, stones, buried roots, ragged blades, fallen twigs and bark strips, and dried leaves.

**Mid band (3-10 tiles out)**
- Rolling yard mounds added to `lawn()`.
- Larger weathered fieldstones, gated per tile so they stay scattered.
- Clover tufts with white, yellow or lilac wildflower heads. Clover-tinted ground patches (`midYard`).
- More twigs and leaf litter (`leafLitter`).

**Deep band (10+ tiles out)**
- Two ranks of dark hedgerow crowns at about 10-14 and 15-22 tiles out.
- A cool shaded falloff (`deepShade`). The haze on props is reduced so the hedge silhouettes stay darker than the sky haze.

## Budget

Each tile section grows from 244 to 488 triangles. The draw call count is unchanged. Section culling pads 4 tiles behind and 8 ahead so the tall hedges never pop in at screen margins. Every GLSL chunk stays at or below 4095 bytes.

The `edge401` mode of `hyperrealism_preview` captures the north edge and a zoomed-out north-west corner of RAMPDEMO and times the whole scene.

## Behaviour that must not change

- Props and tips are clamped outside the map on every side, as in #387.
- The apron is still excluded from picking, fog of war and the shadow atlas.
- Classic maps stay flat. The apron remains a purely decorative surround.

## Verification

- **Timing.** An A/B of the baseline and this change, with identical preview code, used 1080p Ultra, the playtest models and the 2K photo pack on RAMPDEMO. The GPU was shared with other work, so individual frames were noisy. Best of four runs was 4.95 vs 4.59 ms at the north edge and 3.16 vs 3.10 ms at the north-west corner (baseline vs change). The added cost sits inside the noise and well under the 0.40 ms budget.
- **Tests.** `test_gl3d_smoke`, `test_vfx_3d`, `test_pointer_model`, `test_camera_3d`, `test_scene_list` and `test_slope_speed` pass in Release with warnings as errors. No mutant spec references the modified files.
- **Known artifact, not from this change.** Thin radial streaks appear in the far apron beyond about 25 tiles at the extreme zoomed-out corner. They are present in the baseline too. Darkening the far lawn makes them slightly more visible.
