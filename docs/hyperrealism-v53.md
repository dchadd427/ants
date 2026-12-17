# Phase 5.3 rendering issue

Phase 5.2 shows a vertical pond wall, hard rim, cyan water, lavender paving and solid flame bases. Replace them in the desktop preview with a continuous wet bank, translucent pond, weathered paving and terrain-rooted fire. Validate live bridges, class pickups and bomb sparks on SMALL and TREASURE. Preserve the classic and WebGL renderers. Target 65 FPS at 1080p on RTX 2070.

## Implementation

* The desktop preview bakes 48 warped mask samples into a floating-point height grid per resident chunk. Land and water use the same 128 by 128 subdivision and triangle diagonal. CPU placement reads the same vertex values once when a chunk first becomes available and interpolates within the triangles.
* Land continues through the bank to the pond floor. The separate bed, bank and seal draws are skipped. Water uses depth testing at Y = -0.055. Shallow silt and gravel show through a depth-dependent absorption layer with wind, rain, wakes, sky and fire reflections. Wet pebbles and clods break up the bank. Bridges and swimmers use the same level.
* Raised flagstones use chipped Voronoi bevels, parallax and directional shadows, with moss and soil in the joints. The ground and anthill skirts share a soil color function. Lower limbs and props pick up dust and damp contact marks.
* Active fire walls emit from the terrain with no solid base. Up to five candidates around the nearest emitter join adjacent scorch marks. Animated coals illuminate the ash below a turbulent flame fade. Static walls retain their meshes. The spark_ember material supplies a spark origin while its triangles remain visible.

## Capture and checks

Use the preview target with --mode v51_small for hyperrealism_v53_gameplay.png and the default TREASURE mode for hyperrealism_v53_closeup.png and battle frames. Keep outputs in the ignored build directory. The SMALL crossing advances actual water cells through bridge stages 4, 3 and 2. The pickup IDs are Bomber 1, Fire 2, Thief 3, Combat 4 and Swimmer 5.

The first synthetic bank test showed a maximum rise of 0.256 per quarter tile. Equal-area disk sampling and a smoother descent reduced it to 0.147. All 129 test rows crossed the water plane once. A scene probe found the tin overwriting the Thief pickup. Moving the pickup to the upper right preserved all five types.

Release builds, CPU tests, WSL GCC 13 strict warning audits, `tools/check_hygiene.py`, 35-GLB asset repacking, 1080p60 captures, sustained RTX 2070 FPS (`62.20 FPS`), and 1:1 visual inspection all passed.

See the [follow-up polish and verification notes](phase-5-3-render-polish.md).
