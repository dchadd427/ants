# Hyperrealism preview (#271)

The desktop 3D world opts in with `--hyperrealism`. The default path retains the existing scene targets and maps the three new eye IDs to the original glass shader. Portraits and podiums also use the original output transform. WebGL does not enable the HDR target.

The preview renders into `GL_RGBA16F` with a sampleable `GL_DEPTH_COMPONENT24` attachment (`src/ants_app/render3d/renderer_3d_hyperrealism.cpp`). It supports optional CC0 2K photogrammetry PBR ground texture arrays (`--photo-dir <dir>`: Inigo Quilez 3-tap equilateral hex-lattice stochastic texture bombing with inverse-rotated tangent normals & `textureGrad` eliminating grid tiling, 8-step dry-soil POM, smooth viscous glossy wet dark-brown backyard mud with physical Fresnel HDRI specular reflections & damp moisture rim, and a damp fringe extending up to 0.48 tiles from the shoreline), real outdoor Rose Garden HDRI IBL (`GL_RGBA16F` equirectangular mipmapped environment), realistic shallow Beer-Lambert backyard puddle water (darkened submerged wet mud/pebble bed near banks deepening into reflective olive-slate centers with smooth Fresnel canopy reflections, delicate wind micro-ripples, and sun + firelight glints — zero cartoon cyan Voronoi fractals), natural irregular clustered GPU-instanced 3D micro-debris (open smooth dirt zones + varied-scale `0.35x–1.70x` pebble/twig/grass clusters tucked near mud edges, water banks, and anthill skirts), seamless world-space terrain-to-soil blending (`v_teamSlot == 4u`) on anthills and half-buried prop berms (`item_hyper_soil_berm`), matte-satin pebbled chitin with glassy cornea/iris/pupil eye highlights, exact 1998 `wallup04` 1-tile fire wall bounds (`29–31 × 31–33 px`), and dynamic flickering orange fire point lights (`u_glows[8]`). Two half-size separable Gaussian warm-halation bloom passes feed the full-size National Geographic 100mm Macro Cinema Lens composite (`kHyperPostFs`): bilateral depth-aware static-Bayer Contact SSAO, Troy Sobotka AgX Filmic tone-mapping (single linear-to-sRGB encode), FXAA 3.11 edge/subpixel AA, Toksvig screen-space Specular AA, 12-tap optical edge & depth macro bokeh softening (keeping central combat tack-sharp), subtle outer-corner lateral chromatic aberration (`r > 0.48`), backlit floating sunlit pollen/dust motes, natural cos^4 lens vignette, and fine cinema sensor grain. `TextureLibrary3D` (`src/ants_app/render3d/gltf_gpu.cpp`) deduplicates embedded GLB PNG layers by content hash and expands desktop 2D texture-array headroom (`cap <= 256`). Failure to initialize the HDR pipeline falls back cleanly to ordinary rendering; the capture harness rejects that fallback.

## Phase 5.5

See [pond water, blinks, RTS detail and pack size](phase-5-5-gameplay-detail.md).



## Phase 5.4

See [tile readability and showcase checks](phase-5-4-tile-readability.md) for the current bank profile, mud cues and validation limits. [Phase 5.3](hyperrealism-v53.md) covers the underlying materials and fire.

## Capture

Build the standalone `hyperrealism_preview` target and run it from the repository root with `--out <directory>` (plus optional `--models <pack_dir>`, `--photo-dir <2k_photo_dir>`, `--only-before`, `--only-after`, `--no-clip`, `--phone`). Use a separate output directory outside the source tree. The tool requires the original `TREASURE.LVL`, animation metadata, live 3D model pack, and a desktop OpenGL 3.3 Core context. It uses a single hidden SDL window (`SDL_WINDOW_HIDDEN`) and skips CTest registration.

* The closeup shows six classes beside the green anthill at `3.05x` and `1,200 ms`. It includes the fire wall, bomb, five pickups, Pizza, Potted Meat, Burger, Fried Chicken and Corn Dog. Add `--phone` for the phone and Pizza in a Tube.
* Gameplay uses tick 90 at `1.75x` zoom on `TREASURE.LVL` with 3 cleanly-separated distinct-class hero duels (Fire vs Combat, Combat vs Thief, Swimmer vs Bomber), harvesting workers, food, fire, and power-ups. Changes stay in memory.
* Each pair shares one camera, world snapshot, and pinned animation clock. The tool writes native `1920x1080` PNGs named `closeup_before.png`, `hyperrealism_v54_closeup.png`, `gameplay_before.png`, and `gameplay_after.png`. Use `--mode v51_small --models <pack_dir>` for `hyperrealism_v54_gameplay.png` on SMALL.
* The clip continues live AI simulation at `50 ms` per tick, writing `frames/frame_000.png` through `frame_239.png` at native `1920x1080` (4.0 seconds at 60 FPS for crisp 24-bit H.264 `.mp4` encoding).

Reported frame times measure GPU-synchronized render passes (`glFinish()`), excluding simulation stepping, pixel readback, and PNG encoding.

## Historical verification for Phase 4.3

* Built and verified with 0 warnings/errors under MSVC Release (`/W4 /WX`) and strict Linux GCC 13 (`-Wall -Wextra -Werror -Werror=conversion -Werror=sign-conversion -Wshadow -Woverlength-strings`). All GLSL raw-string chunks verified `<= 4,028 B` (`<= 4,095 B` cap).
* Desktop OpenGL 3.3 Core capture (RTX 2070, native `1920x1080` GPU-synchronized) with Phase 4.3 full stack (100mm Macro Cinema Lens AgX + Hex-Bombed 2K Soil + Smooth Glossy Wet Mud + Shallow Backyard Puddle Water + Irregular Clustered 3D Debris + Exact 1998 Fire Bounds + Angled Half-Buried Phone Berm + Astra Pizza/Pizza Tube/Potted Meat + Matte Studio v7 Ants):
  * `gameplay_before` (Classic models + Current Ultra): `4.38 ms/frame` (`228.3 FPS`)
  * `gameplay_after` (Phase 4.3 full stack): `10.16 ms/frame` (`98.4 FPS`)
  * `closeup_before` (Classic models + Current Ultra): `4.04 ms/frame` (`247.3 FPS`)
  * `closeup_after` (Phase 4.3 full stack): `10.93 ms/frame` (`91.5 FPS`)
* Visual art-director passes verified zero terrain tiling, zero cobblestone mud artifacts, zero fake cyan water fractals, zero equal-spaced polka-dot pebbles, seamless anthill and half-buried phone dirt mound skirts, exact 1998 1-tile fire wall bounds, and natural 100mm macro film optical character.
