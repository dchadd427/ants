# Issue #361: Big Cliff Overlook, Cliff-Fall Physics & 3D Polish

## Summary of Changes

1. **Big Sheer Cliff Overlook (+3.91 tiles) & Cliff-Fall Knock-Off Physics**
   - Raised 3D elevation shader/heightmap and picking ceilings (`kElevMaxTiles = 4.20f`, `kElevTexRange = 4.50f`, ray-march `kMaxElevTiles = 4.50` / `kSteps = 56`, HUD picking `max_dy = 5`).
   - Updated `RAMPDEMO.LVL` with a sheer +3.91-tile north cliff overlook, East and West slate ramps, two cliff-edge pretzels, a Combat Ant on the overlook, a target enemy in the canyon below, and a Combat power-up beside Green's ramp.
   - Added parabolic cliff-fall flight with 3D tumbling rotation and impact dust burst VFX when ants are knocked off elevated cliffs.

2. **Slowed 3D Death Choreography (~3.15 s) & Elevated Skeletons**
   - Extended live 3D death playback to ~3.15 s with presentation-only lingering corpses and skeletons placed flush on elevated tiles and slopes (preserving deterministic zero-dt test staging).

3. **Upright +30 deg 8-Petal Flower Dropper & 60-144 FPS Dynamic Shadows**
   - Repacked `items_3d.pack` (`flower1.glb` / `dflower1.glb`) to remove the sideways neck kink and restore clean +30 deg upright tilt.
   - Routed non-grass animated items (`clip_max_row > 0`) into the dynamic shadow pass so swaying flower shadows update every frame instead of freezing in the static shadow map.

4. **Desktop Focus-Loss Music Pause & Resume**
   - Pauses background music when the desktop window loses focus and resumes in place when focus returns.

5. **4.0x Deep 3D Macro Zoom (`kIn3D = 4.0f`)**
   - Enabled 4.0x zoom in 3D view while preserving legacy 2D zoom clamping (`kIn = 2.0f`) and `zoom::parse_level` defaults.

6. **PrintScreen / F12 Screenshot Split**
   - Removed in-game interception of `PrintScreen` so OS snipping shortcuts are never intercepted, keeping `F12` for full-frame clipboard screenshots with cursor compositing.

## Verification

- Release build compiled cleanly with zero errors and GCC/Clang sign-conversion and GLSL chunk-size checks clean (`<= 3854 B`).
- `test_slope_speed` (7/7), `test_pointer_model` (3,612/3,612), `test_zoom_model` (1,376,665/1,376,665), `test_camera_3d` (1,830/1,830), `test_others_view` (5/5), `test_engine_claims` (10/10), `test_app_integration` (242/242), and Issue #361 `test_gl3d_smoke` cliff-fall & live-death checks all passed.
- LF-normalized mutant specs: 32/32 passed; `test_order_writers.py`: 7/7 passed.
