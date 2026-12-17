# Hyperrealism preview (#271)

The desktop 3D world opts in with `--hyperrealism`. The default path retains the existing scene targets and maps the three new eye IDs to the original glass shader. Portraits and podiums also use the original output transform. WebGL does not enable the HDR target.

The preview renders into `GL_RGBA16F` with a sampleable `GL_DEPTH_COMPONENT24` attachment (`src/ants_app/render3d/renderer_3d_hyperrealism.cpp`). It supports optional CC0 2K photogrammetry PBR ground texture arrays (`--photo-dir <dir>`: 2K scanned sandy soil, wet dark mud, and meadow grass with 16x anisotropic mipmaps + 8-step Parallax Occlusion Mapping + wet mud puddle reflections), real outdoor Garden HDRI IBL (`GL_RGBA16F` equirectangular mipmapped environment), GPU-instanced 3D micro-debris scatter (~3,500 organic river pebbles, fallen twigs, and wind-swaying micro grass sprouts in 3 instanced draw calls), animated sunlit caustic water, dual-layer insect chitin clearcoat, glassy wet cornea/iris/pupil eye materials with twin catchlights, backlit subsurface scattering, balanced crimson-orange-gold HDR fire radiance, and dynamic flickering orange fire point lights (`u_glows[8]`) bouncing onto both terrain and ant/prop PBR shells. Two half-size separable Gaussian bloom passes feed the full-size composite, which applies bilateral depth-aware static-Bayer Contact SSAO, ACES Filmic tonemapping, FXAA 3.11 edge/subpixel AA, Toksvig screen-space Specular AA (eliminating moving specular/edge shimmer), subtle miniature tilt-shift macro Depth of Field (keeping the central combat band 100% tack-sharp), subtle optical vignette, and sRGB encoding. `TextureLibrary3D` (`src/ants_app/render3d/gltf_gpu.cpp`) deduplicates embedded GLB PNG layers by content hash and expands desktop 2D texture-array headroom (`cap <= 256`). Failure to initialize the HDR pipeline falls back cleanly to ordinary rendering; the capture harness rejects that fallback.

## Capture

Build the standalone `hyperrealism_preview` target and run it from the repository root with `--out <directory>` (plus optional `--models <pack_dir>`, `--photo-dir <2k_photo_dir>`, `--only-before`, `--only-after`, `--no-clip`). Use a separate output directory outside the source tree. The tool requires the original `TREASURE.LVL`, animation metadata, live 3D model pack, and a desktop OpenGL 3.3 Core context. It uses a single hidden SDL window (`SDL_WINDOW_HIDDEN`) and skips CTest registration.

* The close-up uses a staged six-class hero snapshot beside the green anthill at `3.15x` zoom and `1,200 ms` (all 6 live ant classes + anthill + pizza + Potted Meat + power-ups + fire wall).
* Gameplay uses tick 90 at `1.30x` zoom on `TREASURE.LVL` with 3 cleanly-separated distinct-class hero duels (Fire vs Combat, Combat vs Thief, Swimmer vs Bomber), harvesting workers, food, fire, and power-ups. Changes stay in memory.
* Each pair shares one camera, world snapshot, and pinned animation clock. The tool writes 1280x720 PNGs named `closeup_before.png`, `closeup_after.png`, `gameplay_before.png`, and `gameplay_after.png`.
* The clip continues live AI simulation at `50 ms` per tick, writing `frames/frame_000.png` through `frame_119.png` at full `1280x720` (4.0 seconds at 30 FPS for crisp 24-bit H.264 `.mp4` encoding).

Reported frame times measure GPU-synchronized render passes (`glFinish()`), excluding simulation stepping, pixel readback, and PNG encoding.

## Verification status

* Built and verified with 0 warnings/errors under MSVC Release (`/W4 /WX`) and strict Linux GCC 13 (`-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Woverlength-strings -Werror`).
* Desktop OpenGL 3.3 Core capture (RTX 2070, `1280x720` GPU-synchronized) with Phase 4 2K CC0 photogrammetry POM ground + real Garden HDRI + 3,500+ GPU-instanced 3D micro-debris + Studio R9.11 v7 ants + flagship hero props + Toksvig Specular AA + FXAA 3.11 + dynamic fire point lights + tilt-shift DoF + HDR bloom:
  * `gameplay_before` (Classic models + Current Ultra): `3.38 ms/frame` (`295.9 FPS`)
  * `gameplay_after` (Phase 4 full stack): `5.70 ms/frame` (`175.3 FPS`, `+2.32 ms` total)
  * `closeup_before` (Classic models + Current Ultra): `8.19 ms/frame` (`122.1 FPS`)
  * `closeup_after` (Phase 4 full stack): `10.52 ms/frame` (`95.0 FPS`)
* Visual art-director passes eliminated specular/edge motion shimmer (Toksvig Specular AA + FXAA 3.11 + 16x Aniso + bilateral static-Bayer SSAO), fixed the overlapping duplicate Red Thief battle-clip staging artifact, and verified zero missing textures or floating/sunken props.
