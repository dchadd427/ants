# Shadow filtering and flower drops (#504)

## Shadow sampling

The original light projection already snapped to a common texel grid. Both clients used 24-bit depth, linear hardware depth comparison and deterministic sampling. WebGL2 also requested high precision shadow samplers. There was no random rotation to remove.

The object shader now offsets the receiver along the mesh normal before material detail changes the lighting normal. This keeps normal-map grain out of the projected coordinates. Both clients use the same texel-aligned weighted PCF. Bias depends on light incidence and the texel size of each map. The WebGL2 moving shadow map retains its own resolution and bias floor.

### Moving silhouettes (#526)

Moving casters used to rebuild the desktop projection with each small sun change. Both clients now hold the shadow direction until the sum of absolute direction changes exceeds 0.012. Diffuse lighting follows the live sun. WebGL2 doubles moving-map resolution to 2048 on non-mobile High and Ultra and keeps 1024 elsewhere.

Grass receivers skip the nearest 0.08 world units along the light ray to suppress intersections between blades. Other groups reset the skip to zero. Foliage blends its receiver normal 35% toward vertical without changing its lighting normal. Check grass near hills, canopy edges and passing ants for loss of contact shadows during playtesting.

The light grid stabilizes a stationary silhouette. An animated edge still crosses depth texels, and each comparison can switch between fully lit and fully shadowed. The old center weights let one texel change visibility by up to 1/4 in the small kernel and 1/9 in the wide kernel. Low used a single bilinear lookup. WebGL2 always used the smaller filter for moving casters above Low, even on High ground.

- Both clients now interpolate a separable [1, 1, 1] or [1, 2, 2, 2, 1] kernel. The maximum contribution from one texel is 1/9 or 1/16. Four or nine bilinear lookups cover the same radii as before. High and Ultra use nine for all presets. Low and Medium use four. The mesh offset uses the selected radius before projection.
- The visible and depth passes already interpolate fractional pose rows and apply instance translation, scale and rotation. Cache keys previously rounded item animation to 1/8 row and ant animation to 1/4 row, with position and angle buckets too. Small changes could reuse stale depth, then jump. The cache now hashes the uploaded transform values, including carried-item tilt. Settled idle breathing and ant blinks still reuse depth.
- WebGL2 Low and mobile Medium could hold changed poses for 33 to 50 ms. Changed poses now refresh immediately. The separate static map remains cached. Desktop still draws one combined map. Low costs more texture lookups and mobile may redraw moving depth more often. Map sizes and depth formats are unchanged.

Validation included a single lit texel in a linearly compared 24-bit WebGL2 depth texture. Across a 129 by 129 grid at 1/16 texel intervals, both filters matched the reference weights within half an 8-bit output step. For a visual check, pause and resume beside a waving hill, a rotating power-up and walking ants. Check a stationary camera first, then pan slowly at fixed zoom. Watch for detached shadows and check mobile frame time.

The Day restoration check originally inherited a held direction from an earlier walk, which changed pixels after switching presets. Both captures now enter Day from Storm at the same pinned times and still require byte-for-byte equality. The GL regressions pin both clocks when testing a position change and remove animated casters from the static pan. The pan stays inside the diagonal guard even at the 100 ms refresh. Occlusion compares against the ambient ant count. Disabling shadows alone still left weather lighting in color differences, so the outfit test measures geometry against empty depth while retaining shadowed color checks. The WebGL2 memory projection runs the production MSAA selector after counting both maps and includes the fallback buffers when 2x MSAA would exceed the cap.

### Follow-up after live playtest

Playtesting the first pass showed acne on rounded food corners and grain on grass on desktop. WebGL2 was noisy almost everywhere. The audit found:

- **Not the cause:** precision and depth format. Every fragment shader already defaults to `highp` float, int and shadow samplers. Every shadow map, including the WebGL2 moving map, is `GL_DEPTH_COMPONENT24` with `GL_LINEAR` hardware comparison. The shadow helpers now say `highp` explicitly, and the ground no longer stores visibility in a `mediump` local.
- **Object acne:** the receiver normal offset was a fixed 0.028 to 0.040 world units. On desktop High (4096 map) that is about two texels. On WebGL2 Medium (1024 map) and on the 1024 moving map it is under one texel, smaller than the PCF footprint. The offset is now `max(old fixed offset, texelWorld * (0.75 + (kernelRadius + 1.5) * (1 - N.L)))`. The texel's world size comes from the light matrix row (`2 * texel / |row0|`), and WebGL2 offsets each lookup using its own texel size.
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

## Static shadow caster invalidation (#743)

- **Root cause:** The cached static shadow check treated any non-zero offset inside `kMaxShadowPanPad` (`is_panning = pan_dx > 0.01f || pan_dz > 0.01f`) as a bypass around the static item count check (`is_panning || static_item_count == last_shadow_items_`), and compared only total instance counts when stationary. After any small camera pan inside the 3.5-tile pad, `is_panning` stayed true even after the camera stopped moving (WebGL2 split dynamic redraws do not refresh `last_shadow_cx_`/`last_shadow_cz_`, and untimed desktop frames without moving dynamic casters also skipped refreshes), so depleting the last piece of food, detonating/defusing a bomb, changing food stages, or dropping/picking up a ground lunchbox left the baked ground shadow on the terrain until panning past the pad or zooming.
- **Fix:** `ItemsRenderer3D` now emits a sorted list of deterministic `StaticShadowCaster` signatures (item index + shadow-pass transform, plus pose rows for falling flower droppers) and `ItemsRenderer3D::static_shadow_casters_match()` diffs the baked and current lists in O(N). When stationary, every caster must match exactly; while offset inside `kMaxShadowPanPad`, only far-offscreen cull-margin churn beyond the conservative inner box (`6.5` tiles for structures, `4.5` tiles for Block-1 plants) is ignored, while any added, removed, stage-changed, or transformed caster inside the box invalidates `shadow_tex_` on the exact same frame across both Desktop OpenGL and WebGL2.
