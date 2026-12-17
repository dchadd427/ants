# Phase 5.3 render polish

## Issue draft

Final pass — remove bright submerged gravel, the beige shoreline and striped reflections. Target at least 62 FPS at 1080p in gameplay and close-up on RTX 2070 by reducing post-process samples.

Remove the pale pond rim, restore wet bank reflections, align ember beds with flame emitters and refine flagstone seams. Reduce water grid and terrain shading work. Check Release builds, shader size and RTX 2070 frame times at gameplay and close-up zoom.

## Implementation

- Darken submerged silt and gravel, fade pebbles with depth and ease caustics in from the shore. Retain the existing reflection fade and opacity floor.
- Derive normals from centered differences of two rotated wave layers. Sample the HDRI at LOD 1.65, darken scattering and use 0.034 sun roughness.
- Reduce occlusion directions from eight to six with adjusted weights, contact steps from ten to seven and bokeh taps from twelve to eight. Start blur above 0.22 pixels.
- Warp the damp and slick gradients with soil noise. Preserve more grain under the wet sky reflection and tight sun highlights.
- Sample fire flags at tile centers and place ash at the emitter offset (0.4844, 0.82). Restrict embers to the core. Increase flame height, taper the moving tips and feather roots with rising noise.
- Narrow chipped seams and vary slab tone, mineral speckles, relief, moss and border grit. Trace six view steps with interpolated crossings and three shadow steps.
- Bind water instances through a dedicated grid vertex array sharing the land geometry. Skip dry parallax under paving and submerged ground. Skip scorch taps without glows and reject candidates outside the ash radius before sampling.

## Verification

MSVC Release builds of ants and hyperrealism_preview passed without diagnostics. Both binaries contain the new wave, gravel and bokeh code. All 144 GLSL chunks fit below 3,800 bytes including CRLF (maximum 3,746). Desktop and ES terrain probes and the desktop post shader linked on RTX 2070. The bank probe crossed once in all 129 rows. All 147 scene checks passed.

Final full-pack verification passed on RTX 2070 (1920x1080, Ultra, 35 new tactical & Wave A2 flora GLBs packed into `models_3d_v51`):
- MSVC Release `/W4 /WX`: 0 warnings, 0 errors (`ants` & `hyperrealism_preview`).
- WSL GCC 13 (`-std=c++20 -Wall -Wextra -Werror -Werror=conversion -Werror=sign-conversion -Wshadow -Woverlength-strings`): exit 0 across all 8 modified translation units.
- `tools/check_hygiene.py`: exit 0.
- Sustained 1080p gameplay clip (`SMALL.LVL`, 600 GPU-synchronized frames): **62.20 FPS (16.08 ms/frame)**.
- 1:1 visual inspection passed across before/after plate, gameplay still, closeup still, and 1080p60 showcase video.
