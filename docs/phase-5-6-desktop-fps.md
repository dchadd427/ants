# Phase 5.6: desktop OpenGL frame-time polish

Goal: hold 60+ FPS at 1080p Ultra Hyperrealism on an RTX 2070 without changing the look.

## What changed

- **Static shadow cache.** A second 4096 square depth target holds the shadow of terrain, props and debris. It is rebuilt only when its hash changes (sun, quality, height revision, static item layout, debris grid). Each frame the cache is blitted into the live shadow map and only ants, power-ups and other dynamic casters are drawn on top. Idle item sway is excluded from the hash.
- **Spatial debris culling.** Debris is sorted into 8x8-tile cells with per-kind prefix sums; only cell rows inside the view (shadow: light footprint) are drawn. The old per-kind row caps are replaced by a 250k safety cap.
- **Early-Z on desktop.** Opaque models, ants, canopy and debris draw before the terrain passes so covered ground fragments are rejected.
- **Two-pass post.** Pass A (AO, bloom, AgX) writes an RGBA16F target with luma in alpha; Pass B (FXAA, CAS, DoF, chromatic aberration) reads single fetches. All GLSL chunks stay under 3,800 bytes.
- **Async height readback.** Terrain height bakes read back through a PBO plus fence sync and are polled without stalling; unsupported drivers fall back to the synchronous path.
- **Adaptive VSync.** Opt-in with `--adaptive-vsync` or `ANTS_ADAPTIVE_VSYNC=1` (swap interval -1, falls back to 1 when rejected). Not runtime-verified on a second machine.
- **Tile seams.** Mud rhythm uses a continuous noise term instead of a floor/fract lattice, debris spawns across the whole tile, and the chunk-edge height clamp uses the 131 texel halo (clamp 130).
- **Pack v56.** `tools/ant_models/repack_hyperreal_pack.py` decimates meshes (ant LOD0 14k, LOD1 4k triangles, props 5k, food 6k, flora 3k) and refreshes the egg model. Ants 259 MB to 173 MiB, items 855 MB to 185 MiB. This is the item level-of-detail step: there is no separate runtime LOD switch.

## Measured (1080p Ultra, v51_small clip, 600 frames, GPU synchronized)

The GPU is shared with other processes, so runs are noisy. Interleaved A/B, same machine:

| Build | Clip ms/frame (runs) |
|---|---|
| Phase 5.5 head | 31.3, 19.6, 28.5, 17.4, 33.3 |
| Phase 5.6 with v56 pack | 15.1, 15.5, 15.7, 17.7, 18.6 |

Best quiet pairs: 17.4 ms (57.6 FPS) before, 15.1 ms (66.3 FPS) after. Phase 5.6 code with the old v55 pack was not consistently faster (27.9 to 32.4 ms in noisy runs), so most of the win depends on the decimated pack plus the post split.

## Not done

- BC7/BC5 ground texture A/B: no compressor is available in this environment.
- GCC/Clang `-Werror` builds were not run (no such compiler installed); modified code was reviewed by hand for conversion and sign-conversion.
