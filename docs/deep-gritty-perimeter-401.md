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

## Corner follow-up (#415)

The original north and south gardens stopped five sections past the corners. The east and west gardens discarded all outlying sections. The bare diagonal exposed a second issue. The lawn widened at every row, stretching triangles outward from the corner. Height differences across long, narrow triangles left visible rays in the shaded ground.

- Each of the four ground instances now draws a 96 by 32 side strip and one 32 by 32 corner patch. Both axes use the same row spacing, so every shared vertex matches. The crest uses the nearest point on the playable rectangle for its noise coordinate. The ground flattens between 16 and 20 tiles out, before the widely spaced outer rows. Texture coordinates remain in world space.
- Soil, moss, turf, mounds and haze use distance to the nearest point on the map. Each neighboring garden wraps through 45 degrees. A whole plant or rock belongs to one half of the corner, and its offsets stay in world space. Root ribbons use their section center for ownership so clipping cannot split a root.
- The existing per-side draws extend up to 23 sections beyond either end for the far hedge and its jitter. Culling allows seven extra tiles where the arc bends inward. Beyond 12 sections the vertex shader skips everything except the two deep hedge lobes. There are no new draw calls, textures or buffers.

For a visual regression check, run the Release preview in `edge401` mode at 1920 by 1080 with the stocky Combat Ant models and 2K photo pack. Inspect the northwest view at 1x for continuity between hedge ranks, lines in the exposed outer lawn and gaps in the soil crest. Check the north edge at 2x for encroachment on the first playable row.

### Verification for #415

- Inspected all four corner pans. The two canopy ranks turn continuously, and the long radial streaks are gone from the exposed outer lawn. The north close-up and northwest pan use the unchanged #401 camera settings.
- A temporary OpenGL elapsed-time query measured the entire apron pass. Early wide runs under load reached 0.71 ms. After skipping unreachable geometry, bank warp and distant leaf calculations, the wide view still varied from 0.58 to 0.71 ms under load. Three runs after builds finished averaged **0.325 ms wide** and **0.144 ms close** (300 warm-up frames and 120 measured frames per view per run). Both final pictures matched their instrumented captures byte for byte.
- Release with warnings as errors passed the six suites above plus `test_islands_render_406`. None of 238 LF-normalized mutant specs referenced the changed files. The largest sky shader literal measured 3,661 bytes with LF and 3,727 with CRLF. The C++ conversion audit found only float bounds and in-range integer draw counts, with the instance count explicitly converted to the GL size type.
