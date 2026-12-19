# Playtest Fixes (#369) and RAMPDEMO Pond (#370)

**TL;DR:** Bomb placement no longer rebuilds or shifts the micro-debris scatter, ant heads and antennae stay seated on the neck on S/SE/SW facings (flat ground and slopes), the anthill bottle cap now opens reliably on a Thief raid, ramp knock-offs get a smooth low arc with a gentle lean (only sheer cliffs somersault), and `RAMPDEMO.LVL` gains a pond and creek with a one-tile walkable muddy beach.

## 1. Bomb placement shifted micro-plants and hitched the frame (#369)

- **Cause:** `ensure_hyper_debris_for_level` hashed `static_solid` for every cell, and the original engine toggles that bit at runtime for bombs, fire walls, bridges, power-ups, food and the invisible placement placeholder. Planting or exploding a bomb changed the grid hash, which forced a synchronous rebuild of up to ~250k debris instances (hitch) and re-scattered the tiny plants near the bomb.
- **Fix:** `debris_static_solid()` (`renderer_3d_hyperrealism.cpp`) masks those runtime objects out of the solid bit. It is used by both the grid hash and the `placeable()` / per-cell scatter checks, so only true map terrain, elevation (`height_revision`) and static wall/obstacle changes rebuild the scatter.

## 2. Head and antennae tearing on SW/S/SE facings (#369)

- **Cause A (pivot):** the head tilt (#298) rotated the head about the `Move_face` node origin. In every ant model `Move_face` compensates its `Neck pivot` parent, so its rest origin is near the floor while the neck is ~0.5 higher. Tilting by 11.5 to 14 degrees swung the skull and antennae forward off the neck. `gltf_asset.cpp` now uses the parent neck joint as `head_pivot` for `Move_face` heads.
- **Cause B (channel conflict):** on a slope the instance switched to the body-tilt path (`flags = 2.0`), which dropped the head tilt entirely and popped the head when an ant crossed the slope threshold. Slope ants now carry the head pitch in the fraction of the tilt flag (`2.0 + pitch`); `shaders_3d_pbr.inc` (main and shadow vertex shaders) decodes it, applies the head tilt first and the body pitch/roll after. Largest GLSL chunk stays under the 4095 B limit.

## 3. Bottle cap not opening on a Thief steal (#369)

- `items_3d.cpp` now derives the raid clip time from the raider's own sim clip cursor (exact, independent of the fog-gated scene ant list) and resolves the victim hill from `target_team_id`, falling back to the hill whose raid tile (anchor + 3, + 2) the Infiltrating thief stands on. The non-looping `raid` clip therefore advances and the cap pops open even when the raider is not in the visible scene list.

## 4. Ramp knock-off animation (#369)

- Fall time grows with the square root of the drop; arc height scales with the drop (`0.22 + 0.20 * drop`).
- Drops under 1.75 tiles (ramps) get a gentle back-lean, a small yaw twist and shoulder roll. Only sheer cliffs (>= 1.75 tiles) get one full somersault with the flailing clip.
- Every tumble term returns to level (or a full turn) exactly at touchdown, removing the old landing pop (yaw and roll used to end mid-swing).
- Impact dust scales smoothly with the drop and sits on the real landing height (it used to be drawn at a fixed height under elevated ground).

## 5. RAMPDEMO pond and creek (#370)

- `assets/maps/RAMPDEMO.LVL`: a kidney-shaped pond east of the valley floor (south of the east ramp, clear of the south-east anthill corridor) with a short creek, using water tile `w01a` and mud tiles `M01a-d`. Every water tile is ringed by one tile of walkable mud (the #352 beach), so non-swimmers stop at the shore while Swimmer power-ups (dropped by the east flower dropper) can cross it. The Big Cliff Overlook, ramps, foods and anthills are untouched; only layer-1 terrain ids changed.

## Tests

- `test_slope_speed` SS8 (pond, beach ring, cliff untouched), `test_gl3d_smoke` ramp-drop lean assertion, plus the existing cliff-fall, vfx, pointer-model and integration suites.
