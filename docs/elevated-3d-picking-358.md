# 3D Elevated Terrain Picking, Ramp Flagstone Seams, Flower Dropper Sync, and Clipboard Capture (#358)

## Summary
Resolves five gameplay, rendering, and capture defects surfaced while playtesting elevated 3D maps (`RAMPDEMO.LVL`):

1. **Height-Aware 3D Oblique Mouse Picking & Elevated Ant Hit-Testing**
   - `ViewportCamera` now carries an optional read-only terrain elevation sampler (`elevation_sampler` / `elevation_ctx`, wired by `Renderer::render_world` only when 3D simulation elevation is active; `nullptr` fast-path on flat maps and 2D Classic for bit-exact parity).
   - `ViewportCamera::pick_ground_at_offset` and `screen_to_world_ground` invert the `53 deg` oblique projection (`wz - kLift * H(wx, wz) = wz0`) front-to-back with 6-step bisection so hovering, move orders, food eating (lollipop candy head and pretzels), anthill clicks, special painting, hover tile readouts, and tactical pings land on the exact visible tile.
   - `HUD::pick_ant_at`, `pick_attackable_enemy_at`, `pick_ant_for_action`, and `select_ants_in_rect` shift each ant's vertical hitbox up by `camera->elevation_lift_px(ant.px, ant.py)` and widen the vertical neighborhood scan (`dy = -1..+3`), so clicking an elevated enemy attacks cleanly, box-selecting matches visual ant positions, and clicking the tile below an elevated ant's feet never accidentally selects it.
   - `Renderer3D::ground_point` and 3D ground VFX (`xmarks` click indicators, explosion rings, ground combat bursts) now lift onto the simulation heightfield.
2. **RAMPDEMO.LVL Block 2 Food Schedules**
   - Regenerated `assets/maps/RAMPDEMO.LVL` with proper LVL Block 2 `FoodSchedule` entries for all 6 intended 2x2 foods (center plateau lollipop, 4 central plateau pretzels, and NW valley starter pretzel) while clearing the 4 stray `SMALL.LVL` ramp-blocking pretzels.
3. **Slate Flagstone Ramp Seam Removal**
   - In `tgSlateSurface` (`src/ants_app/render3d/shaders_3d_world.inc`), replaced discontinuous `dot(fract(q) - 0.5, ...)` with continuous `dot(-bestO, ...)` from the winning Voronoi seed center, eliminating straight horizontal/vertical normal and POM-shadow lines cutting across flagstones.
4. **Flower Power-Up Dropper Dewdrop Proxy Filtering & 8-Petal Pack Sync**
   - Filtered OpenGL-untransmissive dewdrop/meniscus proxy materials (`mat_dewdrop`, `item_dewdrop`, `macro_dewdrop`, `mat_meniscus`, `item_meniscus`) in `gltf_asset.cpp` so they no longer appear as opaque white-grey bumps on flower petals.
   - Synchronized runtime `flower1.glb` with the verified 8-broad-petal `dflower1.glb` (#341/#342).
5. **Live In-Game Clipboard Screenshot With Cursor (`F12` / `PrintScreen`)**
   - Pressing `F12` in 3D/menus (or `Ctrl+F12` anywhere, or `PrintScreen` when delivered by the OS) renders the active cursor directly into the capture frame (`Shift` omits cursor), reads the live OpenGL backbuffer before swap, and copies a 32-bit `CF_DIB` straight to the Windows clipboard, bypassing stale OpenGL DWM surfaces.
