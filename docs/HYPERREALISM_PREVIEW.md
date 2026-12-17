# Hyperrealism preview (#271)

The desktop 3D world opts in with `--hyperrealism`. The default path retains the existing scene targets and maps the three new eye IDs to the original glass shader. Portraits and podiums also use the original output transform. WebGL does not enable the HDR target.

The preview renders into `GL_RGBA16F` with a sampleable `GL_DEPTH_COMPONENT24` attachment (`src/ants_app/render3d/renderer_3d_hyperrealism.cpp`). It shades models with a smooth golden-hour garden HDRI IBL environment, dual-layer insect chitin clearcoat with macro cuticle relief, glassy wet cornea/iris/pupil eye materials with twin catchlights, backlit subsurface scattering, deepened crevice/contact AO, smooth two-scale macro soil relief, and balanced crimson-orange-gold HDR fire radiance. Two half-size separable Gaussian bloom passes feed the full-size composite, which applies depth-based Contact SSAO, ACES Filmic tonemapping, edge-directed AA, gentle CAS sharpening, subtle optical vignette, and sRGB encoding. Failure to initialize the HDR pipeline falls back cleanly to ordinary rendering; the capture harness rejects that fallback.

## Capture

Build the standalone `hyperrealism_preview` target and run it from the repository root with `--out <directory>`. Use a separate output directory outside the source tree. The tool requires the original `TREASURE.LVL`, animation metadata, live 3D model pack, and a desktop OpenGL 3.3 Core context. It uses a single hidden SDL window (`SDL_WINDOW_HIDDEN`) and skips CTest registration.

* The close-up uses a staged six-class hero snapshot beside the green anthill at `3.15x` zoom and `1,200 ms` (all 6 live ant classes + anthill + pizza + Potted Meat + golden power-up + fire wall).
* Gameplay uses tick 90 at `1.30x` zoom on `TREASURE.LVL` with live skirmishing ants, food, fire, and power-ups. Changes stay in memory.
* Each pair shares one camera, world snapshot, and pinned animation clock. The tool writes 1280x720 PNGs named `closeup_before.png`, `closeup_after.png`, `gameplay_before.png`, and `gameplay_after.png`.
* The clip continues live AI simulation at `50 ms` per tick, writing `frames/frame_000.png` through `frame_119.png` (`960x540`, 4 seconds at 30 FPS).

Reported frame times measure GPU-synchronized render passes (`glFinish()`), excluding simulation stepping, pixel readback, and PNG encoding.

## Verification status

* Built and verified with 0 warnings/errors under MSVC Release (`/W4 /WX`) and strict Linux GCC 13 (`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings -Werror`).
* Desktop OpenGL 3.3 Core capture (RTX 2070, 1280x720 GPU-synchronized):
  * `gameplay_before` (Current Ultra): `~3.2–5.2 ms/frame` (`192–315 FPS`)
  * `gameplay_after` (`--hyperrealism`): `~4.0–6.8 ms/frame` (`148–251 FPS`, ~1.1–1.6 ms overhead)
  * `closeup_after` (`--hyperrealism`): `~4.7–6.2 ms/frame` (`161–215 FPS`)
* Visual art-director pass eliminated high-frequency canopy-noise specular fireflies, terrain sandpaper grain, and additive fire blowout, verifying crisp dual-layer chitin sheen, wet eyes, grounded Contact SSAO, and fiery crimson-orange-gold HDR bloom.
