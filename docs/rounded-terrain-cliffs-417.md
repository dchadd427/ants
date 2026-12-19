# Rounded terrain and cliff rims (#417)

**TL;DR** Each diagonal step has a short, rounded shoulder. Classic maps stay flat. Placement, picking, movement and falls still use the simulation grid.

## What changed after playtesting

The first pass carried a common tangent through successive canyon steps. That made a run of equal steps look like a straight cut. Both banks now ease each step separately over a radius of 0.32 to 0.42 tiles. The radius varies deterministically by row and bank. Smaller rock chips preserve the shape. The plateau cutout and sandstone wall still use the same samples, and the full width of each dock stays flush.

Painted diagonals in the terrain atlas could also hide the tile pattern. The chunk bake now mixes 70% of the tile's center material with 30% of the local paint. Water follows the gameplay footprint. A shared Gaussian filter rounds both, then a narrower blend band limits mixed-material shading. The initial filter left some ISLANDS corners too square, so the final pass uses a 5.6-pixel sigma at 24 pixels per tile. The pond mesh follows the same scale and the two broadest octaves of the reduced world-space displacement.

## Verification

- Built Release with warnings as errors and four jobs. GCC and Clang passed conversion, sign-conversion and string-length checks. The largest GLSL chunk in the renderer includes was 3,993 bytes. No mutation spec referenced the changed files.
- All seven suites passed with the standard regression assets. `test_moving_platform` checks the middle of a diagonal and the rise across each bend on both banks, plus tile centers and dock coverage. `test_slope_speed` covers returning to flat ISLANDS, SMALL and TREASURE after raised maps.
- `test_gl3d_smoke`, `test_vfx_3d` and `test_islands_render_406` ran with live OpenGL. `test_pointer_model` and `test_scene_list` passed. An earlier run with the larger local art packs failed the eyelid-angle and VRAM assertions. The test thresholds are unchanged.
- Reviewed 1920 × 1080 Hyperrealism captures with the stocky combat ant pack. Compare the sandstone bends between docks on Grand Canyon and the lower-left bank of the northwest starting island on ISLANDS.

## Center-map performance

The extra samples run when baking chunks. The steady-state land shader is unchanged. At the center of TREASURE, the 1920 × 1080 Hyperrealism preview averaged 7.47 ms/frame on `50edd370e` and 7.43 ms/frame after the refinement. Each version ran twice with 20 warmup frames and 500 measured frames per run, using the same fixed world state and advancing the animation clock. These timings exclude simulation and initial chunk generation.
