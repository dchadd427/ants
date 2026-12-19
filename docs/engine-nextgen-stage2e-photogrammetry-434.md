# Stage 2E ? Native garden materials and Volcano (#434)

**TL;DR** The SDL_GPU backend accepts the same external 2K photo set as OpenGL. Use
`--gpu-backend sdl-gpu --models-dir <model-pack> --photo-dir <photo-set>` with the
Wave 4 models and `polyhaven_2k_v50`. The two directories serve different purposes.
Models supply scene geometry and item textures. The photo set supplies ground and shell materials and the garden environment.

## Material contract

The loader decodes sand, mud, grass and chitin in that layer order. Each material has three
2048 ? 2048 PNGs with suffixes `_albedo`, `_normal` and `_rh`. Albedo uses sRGB sampling.
The remaining channels stay linear. Roughness controls the highlight, height offsets the dry
soil lookup and shapes the mud blend, and the mud trough channel darkens damp recesses.
The garden RGBF header must specify 512 ? 256. Radiance is converted to filterable RGBA16F.
SDL generates mipmaps after all layers of each array have uploaded.

The renderer switches bindings only after the full set succeeds. A failed reload leaves the
previous set intact. With no set, the eight generated terrain layers, hemispheric lighting
and a gradient sky remain available. The complete photo set uses about 257 MiB of GPU
texture memory including mipmaps. Packs and captures remain external.

## Scene behavior

- Terrain and water share the same warped shoulder function. The interpolation radius varies
  from 0.32 to 0.42 tiles. Weighted cell centers keep narrow paths readable. Two staggered
  ranks of clustered vegetation follow the distance to the rectangle, including its corners.
  The canyon mouth stays open. Volcanic ground gets rock scatter.
- Terrain uses a four-tile dry mineral repeat and a separate mud scale. Small stones, dark
  paving joints and wet edges sit over that base. The model pass samples chitin on team
  materials. Rough reflections and diffuse fill use the garden panorama before AgX.
- Volcano reuses the moving decks and collision heights. Its terrain shader displaces the
  four vent cones and shades basalt and drifting crust. Warning rings, airborne fire,
  active pools and cooling follow the simulation's vent targets and phases.
- The application already selects the full-bleed HUD and passes camera tilt to SDL_GPU.
  The live test fixture previously selected the classic layout. It now enables the same
  Cedar/Slate HUD. A fullscreen sky pass fills uncovered pixels behind the terrain.

## Reproduction

Run `tools/compile_gpu_shaders.py --only 3d` with DXC and SPIRV-Cross. The generated
index includes 19 entries with DXIL, SPIR-V and Metal source. Build Release with
`ANTS_WERROR=ON` and at most four jobs. Use the application screenshot option with
a 1920 ? 1080 window, 16:9 aspect, native render scale and a zero-second start card.
The gameplay test also accepts `--models`, `--photo-dir`, `--proof-islands`,
`--proof-canyon` and `--proof-volcano` for deterministic live fixtures.

## Validation and review

The initial D3D12 sky pipeline rejected a mismatched pixel input signature. Including
the fullscreen position before UV fixed the register layout. Rebuilding older app
objects cleared a startup fault in the reused build. The Volcano fixture includes the
simulation's 200-tick quiet period before checking for overlapping warnings and lava.
Visual review caught the mound being tinted like chitin. The converter now preserves
clay and pennant slots separately. The final ground uses a rotated second sample to
break up repeats and tones down bright green foliage.

- Windows Release passed all 11 requested CTest targets. The RHI suite passed 563 checks,
  gameplay passed 362, and the live run with models, photos and three proof fixtures passed
  425. The GPU log checks found no validation warnings. Both D3D12 and Vulkan ran with
  normal video. Dummy video passed 228 checks using headless D3D12. SDL skipped Vulkan
  and live windows under that driver.
- The 30-frame D3D12 photo fixtures at 1920 ? 1080 measured median frame times of 9.42 ms
  on Islands, 7.47 ms on Grand Canyon and 10.36 ms on Volcano. The saved review captures
  came from the application with shadows enabled. The Volcano frame shows one molten
  pool and the next target ring. A separate 16? smoke capture centered on the home mound.
- Shader generation produced 157,864 bytes of DXIL, 373,352 bytes of SPIR-V and 295,440
  bytes of MSL. Metal runtime behavior remains unverified.
- GCC 13 passed C++17 syntax checks across the changed translation units with all requested
  warnings treated as errors. LF-normalized checks passed all 179 mutations across the three
  affected specs. The full suite still reports the unrelated Map Maker mutant
  `app_play_needed_at_start` because its expected module list predates elevation support.
  Repository hygiene reports 37 findings on both the base and this branch, none in changed files.
