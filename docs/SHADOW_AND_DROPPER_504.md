# Shadow filtering and flower drops (#504)

## Shadow sampling

The original light projection already snapped to a common texel grid. Both clients used 24-bit depth, linear hardware depth comparison and deterministic sampling. WebGL2 also requested high precision shadow samplers. There was no random rotation to remove.

The object shader now offsets the receiver along the mesh normal before material detail changes the lighting normal. This keeps normal-map grain out of the projected coordinates. Both clients use the same texel-aligned weighted PCF. Bias depends on light incidence and the texel size of each map. The WebGL2 moving shadow map retains its own resolution and bias floor.

Low uses one comparison. Medium uses four. High uses nine for ground and four for objects, with nine for desktop objects under soft weather presets. Ultra uses nine. WebGL2 moving casters use one or four. Desktop soft weather no longer spreads taps across a 29-sample disk, so those shadows can look sharper.

### Follow-up after live playtest

Playtesting the first pass showed acne on rounded food corners and grain on grass on desktop. WebGL2 was noisy almost everywhere. The audit found:

- **Not the cause:** precision and depth format. Every fragment shader already defaults to `highp` float, int and shadow samplers. Every shadow map, including the WebGL2 moving map, is `GL_DEPTH_COMPONENT24` with `GL_LINEAR` hardware comparison. The shadow helpers now say `highp` explicitly, and the ground no longer stores visibility in a `mediump` local.
- **Object acne:** the receiver normal offset was a fixed 0.028 to 0.040 world units. On desktop High (4096 map) that is about two texels. On WebGL2 Medium (1024 map) and on the 1024 moving map it is under one texel, smaller than the PCF footprint. The offset is now `max(old fixed offset, texelWorld * (0.75 + (kernelRadius + 1.5) * (1 - N.L)))`. The texel's world size comes from the light matrix row (`2 * texel / |row0|`), and WebGL2 uses the coarser of its two maps.
- **Rounded corners:** smooth vertex normals stay lit on facets that already face away from the light, so the self-shadow test stepped along triangle edges. N.L already darkens that band, so the shadow term now fades out over `N.L` 0.02 to 0.22.
- **Grass grain (WebGL2):** the chunk bake writes about 14 texels per tile. It evaluated 14.5 and 19 cycle-per-tile noise, plus 7.2 and 9.5 cycle edge noise, at those texels. That baked permanent speckle into the albedo. Each layer is now faded by its cycles per bake texel.
- **Grass grain (both):** the runtime fine noise, fine gravel, silt and sand glints faded out only well past Nyquist. Their derivative micro bump turned that into crawling 2x2-pixel grain. Every land layer now fades between 0.25 and 0.5 cycles per pixel (`tgBand`).
- **Desktop object noise:** stone, fabric and liquid procedural detail used up to 105 cycles per world unit with no fade. They now fade with `fwidth(worldPos)` (`pbrBand`).
- **Shadow pass state:** back-face culling for single-sided casters, culling off for double-sided ones, and polygon offset 1.1/1.5 (static) and 1.25/1.8 (WebGL2 moving). These were checked and left unchanged. The receiver now handles the slope, so a larger polygon offset would only add peter-panning. Front-face culling was rejected because single-sided open props would stop casting.

## Drop origin

The simulation posts a drop, then replaces the tile at 820 ms. SceneList supplies the landing tile and elapsed time. The 3D clip already animates the descent and stops before the loop reset. Its pack metrics also include the height of the first 2D sprite projected into the ground plane. In the tested pack this put the clip about 2.96 tiles behind the tile origin. The pickups use offsets between 0.46 and 0.71 tiles ahead.

The renderer cancels the sprite offset and anchors the whole clip to the matching pickup, falling back to tile center. The simulation clock, replacement rules, fog gate and 2D path are unchanged.

## Verification

- Release MSVC and GCC 13 with warnings as errors. The CPU runs of test_vfx_3d, test_scene_list and test_powerup_actions passed on both. The LF-normalized mutant spec suite passed.
- Chrome WebGL2 linked both programs on hardware. An isolated High-quality comparison used two synthetic depth maps and 300 draws per timed batch. Over 61 measured batches per variant the median fell from 15.8 to 15.4 ms for ground and 14.9 to 14.3 ms for objects. Shorter batches gave mixed results. This does not establish whole-match performance.
- Desktop OpenGL passed the showcase and map sweep. The required-GL run failed the empty-scene ant count and projected WebGL2 memory budget (259.7 MiB versus 256 MiB). Both assertions also failed with the same assets on base 9e1f56e1b.
- For visual review, pan slowly past thin casters in daylight and soft weather, then watch a full drop on SMALL through the pickup handoff. Check both clients at the same zoom.
- Follow-up: zoom in and out over grass and food on both clients at Medium and High. Fine ground grain should appear only when zoomed in. Rounded food should show a smooth terminator with no stepped dark bands.
