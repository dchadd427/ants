# Center-map rendering and playtest fixes

**TL;DR** Land shading dominated the RTX 2070 profile. Caching the noise lattice cut median land time by 43% at 1080p and 40% at 1440p.

## Method

Compare `20b1aa6ed` and this change with the same SDL3 Release preview fixture. Run `hyperrealism_preview` with `--mode center396`, `--models` pointing to models_3d_playtest, `--photo-dir` pointing to polyhaven_2k_v50, an `--out` directory and the desired `--width` and `--height`. RAMPDEMO is centered at 2x, Day, Ultra, native resolution, shadows on, fog off. The snapshot stages a worker entering a green hill, a Fire Ant fighting a wall, three other classes and a dancing flower. The animation clock advances while simulation poses stay fixed.

After 40 warmups the preview measures 180 frames with a GPU wait each frame, then 360 frames with a single wait at the end. Both exclude disk writes, simulation, HUD and presentation. VSync is disabled. Neither run measures displayed FPS or reproduces the reported live 72 Hz transition.

Median of three runs per resolution and build. Other GPU work occasionally overlapped the runs.

| Native resolution and wait policy | Before ms/frame | Before FPS | After ms/frame | After FPS |
|---|---:|---:|---:|---:|
| 1080p, each frame | 7.35 | 136.04 | 5.38 | 186.00 |
| 1080p, batch | 6.56 | 152.51 | 4.59 | 217.98 |
| 1440p, each frame | 10.69 | 93.58 | 7.65 | 130.76 |
| 1440p, batch | 9.53 | 104.98 | 6.85 | 145.96 |

1080p cleared 6.94 ms in both modes. The 1440p batch reached 145.69 to 146.28 FPS with just 0.09 ms of median headroom. Waiting after each frame exceeded budget. Sustained live 144 Hz remains unverified.

## GPU pass times

Median milliseconds from temporary OpenGL timestamp queries over the same 540 warm frames, collected separately. Independent medians need not sum to the frame median. Desktop uses opaque models and debris for early depth rejection. The shader combines several post effects in each draw.

| Pass | 1080p before | 1080p after | 1440p before | 1440p after |
|---|---:|---:|---:|---:|
| Static shadow rebuild | 0 | 0 | 0 | 0 |
| Depth copy and dynamic casters | 0.369 | 0.372 | 0.381 | 0.384 |
| Opaque items | 0.506 | 0.511 | 0.608 | 0.614 |
| Units | 0.178 | 0.158 | 0.211 | 0.198 |
| Canopy | 0.048 | 0.049 | 0.144 | 0.145 |
| Micro-debris | 0.013 | 0.012 | 0.029 | 0.029 |
| Land | 4.299 | 2.465 | 6.443 | 3.836 |
| Pond bed | 0.001 | 0.001 | 0.001 | 0.001 |
| Water and blended models | 0.126 | 0.120 | 0.187 | 0.172 |
| Volumetric effects | 0.012 | 0.014 | 0.012 | 0.016 |
| Bloom blur | 0.065 | 0.065 | 0.105 | 0.106 |
| GTAO, SSCS and tone mapping | 0.319 | 0.322 | 0.559 | 0.565 |
| FXAA, CAS and bokeh | 0.303 | 0.305 | 0.533 | 0.538 |
| **GPU frame** | **6.297** | **4.419** | **9.340** | **6.650** |

## Findings

- **#396** Explicit photo mips saved little. The five parallax steps now fetch heights together and select the first intersection in order. Anisotropic sampling and shadow filters remain. Windows and Linux photo terrain now interpolates a 2048-square R16F lattice of the original hash values. This uses 8 MiB and repeats every 2048 lattice samples. Rounding and distant noise can differ. Slate keeps the same two nearest distances and skips covered soil. Web and macOS retain their existing noise lookup. Normal presentation already swaps without a forced GPU finish.
- **#390** Static depth stayed cached for all warm frames. Both builds refreshed the mixed scene on every 7 ms step. The isolated hash test covers sub-row flower motion. The pan margin covers diagonal motion. The stationary regression excludes animated cola and meat while the full sweep keeps them. The live overlay now tracks the full fractional pose and advancing animated canopy clock.
- **#389** Replace the packed foam nodes with a world-space arc to the raised wall emitter. Render it after fire, with separate source and impact heights.
- **#392** The four shaft centers measured near local Z -0.020. Green centers at X -0.110 and the others near -0.140. Restore the stripped local travel, use the hill's terrain sample and switch from Enter to Hatch underground.
- **#391** Keep the 385 ms spin, helix and pulse. Give each class distinct particles and tilt the shockwave along continuous slopes.

## Verification

Release with warnings as errors passed the seven requested suites plus the glTF loader. Live GL and VFX used the compact regression assets. The benchmark and proof used the playtest assets. In a 380 by 300 upper-left terrain crop, mean absolute RGB channel differences from baseline were each below 0.16 on a 0-255 scale at both resolutions. GCC and Clang conversion audits passed, GLSL chunks fit the 4095-byte limit and all 200 LF-normalized mutant specs applied.
