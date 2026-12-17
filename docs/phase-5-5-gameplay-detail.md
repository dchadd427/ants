# Phase 5.5: pond water, per-ant blinks, RTS-distance detail, size-capped pack

* **Pond water:** the horizontal dark oval stripes came from stretched (anisotropic) water noise. The water shader now uses isotropic ripples, depth absorption and a soft shoreline; `hyperrealism_v55_water_before_after` compares the same SMALL.LVL pond framing before and after.
* **Per-ant blinks:** `include/ants_app/render3d/ant_blink.hpp` is a stateless scheduler seeded by entity id: one blink per 5.4 s slot with up to 2.8 s of jitter (2.6 to 8.2 s apart), about 15% quick double blinks 0.26 s later. Units blink while Idle, Walking, Swimming, Attacking or Harvesting (never while dead, burning, drowning or powering up). The vertex shader replays the model's `Blink` clip eyelid nodes (`GlModelAsset::eyelid_blinks()`, uploaded by `Renderer3D::upload_eyelid_uniforms`). Podium and portrait ants use the same scheduler.
* **RTS-distance detail:** mip-safe meso-scale chitin contrast and cavity AO and a distance-aware Fresnel rim in `shaders_3d_pbr.inc`; contrast adaptive sharpening in the post composite (`shaders_3d_world.inc`).
* **Pack size:** `tools/ant_models/repack_hyperreal_pack.py` refreshes entries from the master GLB exports and downscales embedded PNGs while packing only (props and foods 512 px, hero ants and anthills 1024 px). Masters are never modified. The runtime samples every material layer at 256 px, so the cap costs no on-screen detail. Result: `items_3d.pack` 816 MB (was 1.18 GiB), whole pack 1,069 MB.

## Verification

* MSVC Release build: 0 warnings, 0 errors. GCC 13 `-Wall -Wextra -Werror -Werror=conversion -Werror=sign-conversion -Wshadow -Woverlength-strings` on every modified `.cpp`: exit 0.
* `test_gltf_loader`, `test_model_pack`, `test_camera_3d` pass. `test_gl3d_smoke` (shadow-update flag on a lightning frame) and `test_vfx_3d` (ant count in an empty occlusion scene) fail on assertions that do not touch blinking; not yet compared against a clean `HEAD` build.
* RTX 2070, 1080p, `v51_small_clip` 600 frames: 43.7 to 50.3 FPS, measured while other processes were using the GPU. Phase 5.4 measured 62.1 FPS on a quieter machine, so the 60 FPS target is **not** confirmed for Phase 5.5; compare against a clean `HEAD` build on an idle GPU before attributing the gap to the new sharpening and AO.
