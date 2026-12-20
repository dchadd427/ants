# Shadow filtering and flower drops (#504)

## Shadow sampling

The original light projection already snapped to a common texel grid. Both clients used 24-bit depth, linear hardware depth comparison and deterministic sampling. WebGL2 also requested high precision shadow samplers. There was no random rotation to remove.

The object shader now offsets the receiver along the mesh normal before material detail changes the lighting normal. This keeps normal-map grain out of the projected coordinates. Both clients use the same texel-aligned weighted PCF. Bias depends on light incidence and the texel size of each map. The WebGL2 moving shadow map retains its own resolution and bias floor.

Low uses one comparison. Medium uses four. High uses nine for ground and four for objects, with nine for desktop objects under soft weather presets. Ultra uses nine. WebGL2 moving casters use one or four. Desktop soft weather no longer spreads taps across a 29-sample disk, so those shadows can look sharper.

## Drop origin

The simulation posts a drop, then replaces the tile at 820 ms. SceneList supplies the landing tile and elapsed time. The 3D clip already animates the descent and stops before the loop reset. Its pack metrics also include the height of the first 2D sprite projected into the ground plane. In the tested pack this put the clip about 2.96 tiles behind the tile origin. The pickups use offsets between 0.46 and 0.71 tiles ahead.

The renderer cancels the sprite offset and anchors the whole clip to the matching pickup, falling back to tile center. The simulation clock, replacement rules, fog gate and 2D path are unchanged.

## Verification

- Release MSVC and GCC 13 with warnings as errors. The CPU runs of test_vfx_3d, test_scene_list and test_powerup_actions passed on both. The LF-normalized mutant spec suite passed.
- Chrome WebGL2 linked both programs on hardware. An isolated High-quality comparison used two synthetic depth maps and 300 draws per timed batch. Over 61 measured batches per variant the median fell from 15.8 to 15.4 ms for ground and 14.9 to 14.3 ms for objects. Shorter batches gave mixed results. This does not establish whole-match performance.
- Desktop OpenGL passed the showcase and map sweep. The required-GL run failed the empty-scene ant count and projected WebGL2 memory budget (259.7 MiB versus 256 MiB). Both assertions also failed with the same assets on base 9e1f56e1b.
- For visual review, pan slowly past thin casters in daylight and soft weather, then watch a full drop on SMALL through the pickup handoff. Check both clients at the same zoom.
