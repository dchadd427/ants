# Next-generation engine upgrade (Epic #339)

The game program moves from SDL2 + OpenGL to SDL3, then to SDL_GPU (Direct3D 12 / Metal / Vulkan) on the desktop and WebGPU (with a WebGL2 fallback) in
the browser, with KTX2 textures (BC7 / ASTC), meshoptimizer, ozz-animation, Tracy and Jolt. All of these libraries have permissive licenses that allow
commercial use. The work is split into stages. Each stage builds, passes every test and ships on its own.

| Stage | What | State |
|---|---|---|
| 1 | SDL2 + SDL2_ttf -> SDL3 + SDL3_ttf (same renderers: SDL_Renderer 2D, OpenGL 2D/3D) | done: PR #350 open (149/149 ctest + Emscripten 5.0.7 Clang `-Werror` + Quick tier green) |
| 2 | SDL_GPU render backend beside the OpenGL one | Milestone A (2D backend + DXIL/SPIR-V/MSL shaders + `--backend gpu` + parity test): PR #351. Milestone B (3D RHI + terrain / PBR / water / VFX / FSR 1 composite passes, [details](engine-nextgen-stage2b-3d-gpu.md)): PR #385. Milestone C (live gameplay, menus and HUD on the 3D RHI with `--gpu-backend sdl-gpu`, [details](engine-nextgen-stage2c-3d-gpu-wiring.md)): PR #412. Milestone D (Hyperrealism PBR visual parity on SDL_GPU — rounded multi-layer terrain, clear pond water & Swimmer visibility, overhead foliage depth ordering, Grand Canyon cliffs & moving platforms, AgX tone mapping, backyard outer surround, [details](engine-nextgen-stage2d-sdl-gpu-hyperreal.md)): done on branch (#414). [Milestone E](engine-nextgen-stage2e-photogrammetry-434.md) adds native 2K PBR materials, garden HDRI, rounded banks, hedgerows, sky and Volcano hazards (#434). |
| 3 | WebGPU in the browser, WebGL2 kept as the fallback | planned |
| 4 | KTX2 (BC7 / ASTC) textures, meshoptimizer | planned |
| 5 | ozz-animation, Jolt, Tracy | planned |

## Stage 1: SDL3 + SDL3_ttf

### Where the libraries come from (`cmake/ants_sdl3.cmake`)

- One interface target, `ants_sdl3`, that `ants_app` links. It carries the include folders, the libraries and `ANTS_ENABLE_SDL_TTF=1`.
- Pinned releases: SDL3 3.2.30, SDL3_ttf 3.2.2.
- Emscripten: the official ports (`--use-port=sdl3 --use-port=sdl3_ttf`). The Dockerfile's warm-up program (`docker/emsdk_warm.cpp`) uses the same ports.
- Native: `find_package(SDL3 CONFIG)` / `find_package(SDL3_ttf CONFIG)` first (Homebrew, distribution packages, `CMAKE_PREFIX_PATH`).
- Windows / MSVC, when nothing is found: the official prebuilt `-VC.zip` packages, downloaded once by FetchContent and checked by SHA-256.
- Elsewhere: `-DANTS_FETCH_SDL3=ON` builds the pinned sources.
- Windows runtime DLLs: the paths are worked out at configure time (`ANTS_SDL3_RUNTIME_DLLS`). This matters because find_package's imported targets
  are visible only in `src/ants_app/`, not in `tests/`. `ants_copy_sdl3_runtime(<target>)` and `tests/test_app_server/CMakeLists.txt` copy the DLLs
  next to the programs. An earlier version used `$<TARGET_FILE:SDL3::SDL3>` from `tests/`, which saw no target and copied nothing. The tests then
  failed with `0xc0000135` (DLL not found).

### Where SDL3 changed a model, not just a name (`include/ants_app/sdl_platform.hpp`)

- **Displays**: SDL3 gives each display a non-zero `SDL_DisplayID`. The game (settings, Display menu, `--display`) keeps SDL2's 0-based index, and
  the `sdl::display_*` helpers turn it into the ID at the SDL call.
- **Fullscreen**: SDL3 has a single `SDL_WINDOW_FULLSCREEN` flag. A window is *exclusive* when a fullscreen display mode is set on it
  (`SDL_SetWindowFullscreenMode`) and *borderless* (SDL2's `SDL_WINDOW_FULLSCREEN_DESKTOP`) when none is. Use `sdl::is_desktop_fullscreen`,
  `sdl::set_desktop_fullscreen`, `sdl::set_exclusive_fullscreen` and `sdl::set_windowed`. `compute_win32_dwm_composition_plan` now takes a
  `desktop_fullscreen` bool, not SDL2 window flags.
- **Time**: event timestamps are nanoseconds (`Uint64`). The game's clocks (double clicks, the wheel accumulator, touch holds) count milliseconds, so
  every handler converts with `sdl::event_ms()`. Synthetic events (gamepad virtual cursor, touch-to-mouse, tests) are stamped with
  `sdl::ms_to_event_ns()` or `SDL_GetTicksNS()`. If you pass a raw `timestamp` to a millisecond parameter, it compiles on MSVC (C4244 is off) but
  truncates nanoseconds to 32 bits.
- **Window IDs**: SDL3's IDs come from a counter that is shared with displays and other objects. `SDL_GetWindowFromID(1)` is no longer the game's
  window. Use `sdl::first_window()`.
- **Text events**: `text.text` / `edit.text` are `const char*`, not `char[32]`. A synthetic event must point at text that outlives it. Use
  `sdl::kept_text()` for strings that are built at run time.
- **Mouse wheel**: `wheel.y` is the precise float amount (SDL2's `preciseY`). `wheel.mouse_x` / `mouse_y` are floats.
- **Mouse and render coordinates**: floats (`SDL_GetMouseState`, `SDL_RenderCoordinatesToWindow`). `sdl::render_coordinates_to_window` gives SDL2's
  truncated integer pixels.
- **Event coordinates (SDL renderer path)**: SDL2's renderer had a built-in event watch. When an event was pushed or came from the window system
  (not `SDL_PeepEvents`), the watch converted mouse motion and buttons of the renderer's window, and every finger, into logical-canvas space.
  Fingers became fractions of the canvas. SDL3 has no such watch. `Sdl2dBackend` installs the same watch (`convert_pointer_event`, built on
  `SDL_ConvertEventToRenderCoordinates`), so `handles_event_scaling()` stays true and the game and its tests see the same events as before. Events
  with no window (ID 0) are still left as they are. A first attempt that converted the coordinates in the application instead broke the click and
  chat tests, because it also brought in the GL path's "released outside the window" rule.
- **Output size**: when a logical presentation is set, `SDL_GetCurrentRenderOutputSize` returns the presentation's area (1280 x 720 of a
  1280 x 960 window). SDL2's `SDL_GetRendererOutputSize` returned the whole output, or the bound target's size. Use `sdl::render_output_size`.
  Using the wrong one cut the screenshot short and made the numbers' size test fail.
- **Lines**: SDL3's `SDL_RenderLine` draws diagonals two pixels thick, whatever `SDL_HINT_RENDER_LINE_METHOD` is set to. `Sdl2dBackend::draw_line`
  draws SDL2's Bresenham points itself (`test_gl2d_parity` compares it with the OpenGL backend pixel by pixel).
- **Renderer**: there are no creation flags. Vsync is `SDL_SetRenderVSync`. The software renderer is requested by name (`SDL_SOFTWARE_RENDERER`), and
  driver details come from renderer properties. The logical size is `SDL_SetRenderLogicalPresentation(..., SDL_LOGICAL_PRESENTATION_LETTERBOX)`.
  SDL3's default texture scale mode is linear, so `Sdl2dBackend` sets nearest on each texture it creates (SDL2 took nearest from a hint).
- **Audio**: `SDL_OpenAudioDeviceStream` with a stream callback that mixes `additional_amount` bytes and puts them into the stream. The device
  buffer size is the `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` hint. The stream converts to the device's rate, so the mixer keeps its own rate.
- **Drivers in the environment**: SDL3 reads `SDL_VIDEO_DRIVER` / `SDL_AUDIO_DRIVER`, not SDL2's `SDL_VIDEODRIVER` / `SDL_AUDIODRIVER`. The tests,
  CI workflows, `tools/package_game.py` and the server's map-picture child process now set the new names.
- **Hints and environment**: `SDL_ClearHints` -> `SDL_ResetHints`, `SDL_setenv` -> `SDL_setenv_unsafe`. DPI awareness is SDL3's default (the
  `SDL_HINT_WINDOWS_DPI_AWARENESS` hint is gone). `SDL_GetDisplayDPI` -> `sdl::display_content_scale`.
- **Surfaces**: `SDL_CreateSurface` / `SDL_CreateSurfaceFrom`, `SDL_ConvertSurface(surface, format)`, `surface->format` is the enum, and
  `SDL_GetRGBA` takes `SDL_GetPixelFormatDetails(format)` and a palette.

### Building and testing (Windows)

```
cmake -S . -B build-sdl3 -G Ninja -DCMAKE_BUILD_TYPE=Release     (from a VS 2022 x64 developer prompt)
cmake --build build-sdl3 -j 4
ctest --test-dir build-sdl3 --output-on-failure -j 4
```

`test_scorecard_3d` and `test_app_integration` (case 4.0c) load the 3D model packs (`assets/models_3d/`, which are not in git) when a real
OpenGL window is available. Without them they fail locally with "assets/models_3d/ directory not found". Both pass under
`SDL_VIDEO_DRIVER=dummy`, as in CI. This is an environment issue, not an SDL3 one. Last local run: 147 of 149 pass; only these two fail.

SDL3 functions return `bool` (true = success), not 0. Tests that used `ASSERT_EQ(SDL_Init(...), 0)` or `ASSERT_EQ(SDL_SetClipboardText(...), 0)`
now use `ASSERT_TRUE`. `TTF_Init()` also returns `bool`.

Mutant specs (`tests/data/*_mutants.json`) whose `old` text quoted SDL2 code (`KMOD_SHIFT`, `SDL_MOUSEBUTTONDOWN`, `SDL_TEXTINPUT`,
`SDL_CreateRGBSurfaceWithFormat`, `-sUSE_SDL=2`) now quote the SDL3 code. `test_docker_layers.py` compares `--use-port=` flags as well as
`-sUSE_*` settings.

### Portability checks

MSVC builds this project with `/wd4244`, so it does not report the narrowing that GCC/Clang `-Werror=conversion` / `-Werror=sign-conversion`
reject. To check the changed files locally, run a syntax-only MSVC pass with those warnings turned back on (`/Zs /w14244 /w14242 /w14267 /w15219`)
over the changed translation units. The real check is still the Linux/macOS CI builds with `ANTS_WERROR=ON`.

## Stage 2: SDL_GPU (Milestone A: 2D Backend + Multi-API Shader Pipeline)

### Architecture (`include/ants_app/render_backend_gpu.hpp`, `src/ants_app/render_backend_gpu.cpp`)

- **`SdlGpu2dBackend`** implements `IRenderBackend2D` alongside `Gl2dBackend` and `Sdl2dBackend`, exposed as `BackendKind::Gpu2d`.
- **Native API coverage:** creates an `SDL_GPUDevice` supporting **Direct3D 12** (DXIL on Windows), **Vulkan** (SPIR-V on Linux/Windows), and **Metal** (MSL on macOS), claiming the window swapchain via `SDL_ClaimWindowForGPUDevice`.
- **Offscreen RGBA8 canvas target:** renders all 2D batches and user `TextureAccess::Target` surfaces into `SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM` targets using three prebuilt pipelines (`BlendMode::None`, `BlendMode::Blend`, `BlendMode::Add`), then blits the canvas to the swapchain via `SDL_BlitGPUTexture` on `present()`. This avoids swapchain format divergence (`BGRA8` vs. `RGBA8`) and keeps `read_pixels_rgba()` top-down and accurate even on hidden test windows.
- **Multi-API shader pipeline (`src/ants_app/shaders/gpu2d.hlsl`, `gpu2d.metal`, `tools/compile_gpu_shaders.py`):**
  - Single HLSL 6.0 source (`gpu2d.hlsl`) compiles offline via `dxc` into embedded **DXIL** (`vs_6_0`/`ps_6_0`) and **SPIR-V** (`-spirv`), paired with **MSL** (`gpu2d.metal`) in `src/ants_app/gpu2d_shaders.inc` (no runtime shader compiler dependency).
  - Follows SDL3's `SDL_CreateGPUShader` binding convention: vertex uniforms in `(b0, space1)` / SPIR-V `(set 1, binding 0)` / MSL `[[buffer(0)]]`; fragment texture + sampler in `(t0/s0, space2)` / SPIR-V combined image sampler `(set 2, binding 0)` / MSL `[[texture(0)]]` + `[[sampler(0)]]`.
- **CLI selection:** `--backend gpu|gl|sdl` (or `--backend=...`). Default stays `gl` until both 2D and 3D `SDL_GPU` passes reach full parity on Windows, macOS, and Linux. When `--backend gpu` cannot create a GPU device (such as under `SDL_VIDEO_DRIVER=dummy`), `Application` logs a message and falls back to OpenGL / SDL cleanly.
- **Verification (`tests/test_app/test_gpu2d_backend.cpp`, suite `3.59`):** verifies embedded DXIL/SPIR-V/MSL magic headers and format priority, CLI `--backend` parsing, headless safety, and live native hardware pixel parity against `Sdl2dBackend` (clear, blend modes, lines, clipping, modulated textures, offscreen render targets, and swapchain present).
  - Verified on Windows x64 hardware: **Direct3D 12 (DXIL)** `max_rgb_diff=0` (`40/40` pass), **Vulkan (SPIR-V)** `max_rgb_diff=0` (`40/40` pass), `SDL_VIDEO_DRIVER=dummy` (`33/33` pass), `test_gl2d_parity` (`10/10`, `307,444` assertions), and Clang 21 `-Wall -Wextra -Wconversion -Wsign-conversion -Wshadow -Werror` (`0` warnings across all Stage 2 files).

### Milestone B: 3D RHI and shader pipeline

- See [Stage 2 Milestone B: SDL_GPU 3D RHI and shader pipeline](engine-nextgen-stage2b-3d-gpu.md): `Gpu3DDevice` / `Gpu3DContext` / RAII resources sharing the
  `SdlGpu2dBackend` device, 18 HLSL shaders (DXIL + SPIR-V via `dxc`, MSL via `spirv-cross`), terrain heightfield, instanced PBR with pose textures,
  shadows, water, billboards, ground discs, lightning beams and the FSR 1 composite into the shared HUD canvas (`test_gpu3d_rhi`, suite 3.60).

### Milestone C: live gameplay on the 3D RHI

- See [Stage 2 Milestone C: live 3D gameplay on the SDL_GPU RHI](engine-nextgen-stage2c-3d-gpu-wiring.md): `Renderer::enable_view_3d` runs on
  `SdlGpu2dBackend`; `Gpu3DWorldRenderer` turns the `SceneList`, the level `Grid` and `Camera3D` into Stage 2B frames (dirty-tracked heightfield
  and water, GLB or procedural ant / item meshes with team colors, facing, pose rows, VFX) and composites them under the HUD in the shared
  canvas, with FSR 1 render scale and the menu fly-over (`test_gpu3d_gameplay`, suite 3.61, Direct3D 12 and Vulkan).

### Milestone D: Hyperrealism PBR visual parity on SDL_GPU

- See [Stage 2 Milestone D: Hyperrealism PBR visual parity on SDL_GPU](engine-nextgen-stage2d-sdl-gpu-hyperreal.md): upgrades all 18 DXIL /
  SPIR-V / MSL shaders and `Gpu3DWorldRenderer` with 8-layer procedural terrain, rounded corner-smoothed material and wet-bank shoreline
  transitions, clear animated backyard pond water with Voronoi caustics and #406 Swimmer underwater visibility, per-pixel GLB `Texture2DArray`
  sampling, #406 overhead prop/foliage depth ordering, Grand Canyon rounded sandstone cliffs + `4x3` moving platforms + centerpiece pizza,
  Troy Sobotka AgX filmic tone mapping, and organic outer backyard/canyon surround framing.

