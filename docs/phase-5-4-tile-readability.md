# Phase 5.4 tile readability

The [desktop preview](HYPERREALISM_PREVIEW.md) uses the original ground masks for terrain steps and diagonal corners. The 16-tap bank filter has a 0.26-tile radius and retains 48% of the unwarped mask. Twelve paired-direction samples at 0.55 tile control submerged depth. The water plane stays at -0.055.

Mud uses 70% local mask coverage plus four nearby taps for soil breakup and a damp fringe. Slight moisture differences and shallow, irregular troughs mark each 32-pixel interval on exposed mud. The pond-edge damp and glossy ranges are 0.48 and 0.24 tile. Slate retains its mossy joints and a tighter soil perimeter.

## Closeup

Desktop packs allow 2 GiB. WebGL2 retains 1 GiB. The 3.05x TREASURE still uses a separate grid and matching world snapshot because the original food footprints cover up to 4x4 cells. The three hero models each use 2x2 cells.

| Model | CHD | Anchor (column, row) |
| --- | --- | --- |
| Burger | 253 | (26, 22) or (26, 20) with `--phone` |
| Fried Chicken | 399 | (25, 26) |
| Corn Dog | 361 | (38, 26) |

Moving the Corn Dog one column inward cleared a nearby mud edge. Reserving only the phone's intended footprint preserved the Swimmer pickup. Both layouts changed exactly 12 dry cells for the new foods. The probe checked six ant positions, five pickups, bomb, fire wall, original food anchors, hill ownership and mud adjacency. The default layout also cleared diagonal mud neighbors.

## Swimmer Idle Water Bobbing

`UnitsRenderer3D::swimmer_idle_water_clip_u` now advances `IdleWater` through a strictly monotonic organic time warp averaging `0.48x` speed (~9.1 s average cycle) modulated by two incommensurate slow frequencies and per-ant phase offsets so successive dips and peeks vary naturally instead of repeating mechanically. `eval_swimmer_idle_peek` uses a C2-continuous quintic rise (`0.62 s` clip / ~1.3 s real), gentle buoyant float pause, and matching smooth descent (`0.62 s` clip / ~1.3 s real) layered with subtle continuous wave float (`eval_swimmer_buoyant_bob`). `emit_swimmer_head_peek_ripple` in `vfx_3d_collect.cpp` tracks the updated surfacing and submerge windows so surface rings and droplets stay synchronized.

## Verification

- MSVC Release (`/W4 /WX`) built `ants`, `hyperrealism_preview`, and `test_gl3d_smoke` with 0 warnings and 0 errors. All 146 renderer GLSL chunks stay below 3,800 bytes with CRLF (maximum 3,746 bytes).
- WSL GCC 13 (`-std=c++17 -Wall -Wextra -Werror -Werror=conversion -Werror=sign-conversion -Wshadow -Woverlength-strings`) exited 0 across all 10 audited renderer/preview translation units (`gltf_asset.cpp`, `items_3d.cpp`, `model_pack.cpp`, `renderer_3d.cpp`, `renderer_3d_hyperrealism.cpp`, `terrain_3d.cpp`, `units_3d.cpp`, `vfx_3d.cpp`, `vfx_3d_collect.cpp`, `hyperrealism_preview.cpp`).
- RTX 2070 linked desktop GLSL 330 and ES 300 terrain variants, loaded the full 1,176.01 MB Wave B1 `items_3d.pack` cleanly under the 2 GiB desktop pack ceiling, and sustained **`62.10 FPS` (`16.10 ms/frame`)** over 600 GPU-synchronized 1080p frames (`v51_small_clip`).
- Straight-bank rise dropped from 0.328 to 0.196 per quarter tile after pairing depth samples and rescaling coverage; stepped and diagonal probes reached 0.218 with single water-plane crossings on 129 of 129 rows and max horizontal contour offset reduced to 0.132 tile.
- `py -3 tools/check_hygiene.py` passed with exit 0, and 1:1 inspection verified crisp 1-tile steps and 45-degree diagonals on dirt/mud, mud/water, and slate/dirt alongside Burger S1, Fried Chicken S1, and Corn Dog S1 with zero overlaps.
