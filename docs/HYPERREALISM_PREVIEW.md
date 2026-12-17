# Hyperrealism preview (#271)

The desktop 3D world opts in with `--hyperrealism`. The default path retains the existing scene targets and maps the three new eye IDs to the original glass shader. Portraits and podiums also use the original output transform. WebGL does not enable the HDR target.

The preview renders into `GL_RGBA16F` with a sampleable `GL_DEPTH_COMPONENT24` attachment (`src/ants_app/render3d/renderer_3d_hyperrealism.cpp`). It shades models with a smooth golden-hour garden HDRI IBL environment, dual-layer insect chitin clearcoat with macro cuticle relief, glassy wet cornea/iris/pupil eye materials with twin catchlights, backlit subsurface scattering, deepened crevice/contact AO, smooth two-scale macro soil relief, balanced crimson-orange-gold HDR fire radiance, and dynamic flickering orange fire point lights (`u_glows[8]`) bouncing onto both nearby terrain and ant/prop PBR clearcoat shells. Two half-size separable Gaussian bloom passes feed the full-size composite, which applies depth-based Contact SSAO, ACES Filmic tonemapping, edge-directed AA, gentle CAS sharpening, subtle miniature tilt-shift macro Depth of Field (keeping the central combat band 100% tack-sharp), subtle optical vignette, and sRGB encoding. `TextureLibrary3D` (`src/ants_app/render3d/gltf_gpu.cpp`) deduplicates embedded GLB PNG layers by content hash and expands desktop 2D texture-array headroom (`cap <= 256`) so high-detail multi-textured Studio R9.11 ant and prop packs never exhaust array slots. Failure to initialize the HDR pipeline falls back cleanly to ordinary rendering; the capture harness rejects that fallback.

## Capture

Build the standalone `hyperrealism_preview` target and run it from the repository root with `--out <directory>` (plus optional `--models <pack_dir>`, `--only-before`, `--only-after`, `--no-clip`). Use a separate output directory outside the source tree. The tool requires the original `TREASURE.LVL`, animation metadata, live 3D model pack, and a desktop OpenGL 3.3 Core context. It uses a single hidden SDL window (`SDL_WINDOW_HIDDEN`) and skips CTest registration.

* The close-up uses a staged six-class hero snapshot beside the green anthill at `3.15x` zoom and `1,200 ms` (all 6 live ant classes + anthill + pizza + Potted Meat + power-ups + fire wall).
* Gameplay uses tick 90 at `1.30x` zoom on `TREASURE.LVL` with live skirmishing ants, food, fire, and power-ups. Changes stay in memory.
* Each pair shares one camera, world snapshot, and pinned animation clock. The tool writes 1280x720 PNGs named `closeup_before.png`, `closeup_after.png`, `gameplay_before.png`, and `gameplay_after.png`.
* The clip continues live AI simulation at `50 ms` per tick, writing `frames/frame_000.png` through `frame_119.png` at full `1280x720` (4.0 seconds at 30 FPS for crisp 24-bit H.264 `.mp4` encoding).

Reported frame times measure GPU-synchronized render passes (`glFinish()`), excluding simulation stepping, pixel readback, and PNG encoding.

## Verification status

* Built and verified with 0 warnings/errors under MSVC Release (`/W4 /WX`) and strict Linux GCC 13 (`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings -Werror`).
* Desktop OpenGL 3.3 Core capture (RTX 2070, `1280x720` GPU-synchronized) with Studio R9.11 v6 73k-triangle sculpted ants + upgraded Studio R9.11 power-up props + dynamic fire point lights + tilt-shift DoF + HDR bloom:
  * `gameplay_before` (Classic models + Current Ultra): `3.38 ms/frame` (`295.9 FPS`)
  * `gameplay_after` (Studio R9.11 v6 + `--hyperrealism` v2): `5.24 ms/frame` (`190.9 FPS`, `+1.86 ms` total)
  * `closeup_before` (Classic models + Current Ultra): `8.19 ms/frame` (`122.1 FPS`)
  * `closeup_after` (Studio R9.11 v6 + `--hyperrealism` v2): `5.64 ms/frame` (`177.3 FPS`)
* Visual art-director passes eliminated high-frequency canopy-noise specular fireflies, terrain sandpaper grain, additive fire blowout, and embedded-PNG texture-array exhaustion (restoring crisp Potted Meat labels alongside multi-textured Studio R9.11 v6 ants).
