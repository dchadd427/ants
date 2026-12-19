# Rounded terrain and cliff rims (#417)

**TL;DR** Hyperrealism now rounds material boundaries on every map. Only maps with elevation get contour changes.

The chunk bake filters mud, sand, paving and water together. Uncovered ground supplies the dirt and grass base. A four-octave displacement field bends the filtered edges in world coordinates, so neighboring chunks agree and camera movement cannot move the pattern. Snow and surface details use those same weights. The photo shader keeps sand lighter than soil. The pond bank mesh follows the two broadest octaves. After rounding, the bake narrows the blend band to limit mixed-material shading. The displacement runs during mask generation and replaces the extra per-frame land warp.

On elevated maps, short-range smoothing varies near steep steps while shore pins and anthill pads remain in place. Grand Canyon uses one sampled profile for both the visible plateau cutout and the sandstone wall. The profile meets each dock at its full width. Navigation, platform motion, picking and fall checks still use the simulation grid.

## Performance

The first wide blur increased frame time. Sharpening the filtered weights in the cache kept the contours and restored throughput. At the center of TREASURE, the final 1920 × 1080 Hyperrealism comparison averaged 7.83 ms per frame on the base and 7.65 ms with this change. Each build ran twice, with 20 warmup frames and 500 measured frames per run. These are local whole-frame measurements, including simulation.

## Verification

The seven Release suites passed with warnings treated as errors. The live OpenGL runs used the standard regression models. The two review captures used the stocky combat ant pack. GCC passed conversion, sign-conversion and string-length checks. No mutation spec referenced the modified files.

- Check both banks at tile centers and across all three crossings in `test_moving_platform`.
- Check the switch from raised maps back to flat ISLANDS, SMALL and TREASURE in `test_slope_speed`.
- Use `test_gl3d_smoke`, `test_vfx_3d`, `test_islands_render_406`, `test_pointer_model` and `test_scene_list` for rendering and interaction regressions.
- Review Grand Canyon and ISLANDS at 1920 × 1080 for curved paving, readable material edges, shoreline coverage and continuous walls.
