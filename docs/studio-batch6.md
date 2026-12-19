# Backyard foods and Colony Crunch

Issue #322 covers seven native studio outputs. The GLBs, photo inputs and proof sheet stay in the studio. This PR supplies the builders and checks. No runtime pack or game logic changes.

## Scene contract

The six single-stage foods use Edible_Body. Watermelon rind, twin birch sticks and the apple stem and leaf use NonEdible_Core. The donut, waffle cone and nachos are entirely edible. Horizontal spans range from 0.750 to 0.980 including loose crumbs, sticks or drips. The source burger spans 0.910 and pizza spans 0.874.

Colony Crunch matches the original wrapped bounds of 0.950 wide, 0.116 high and 0.698 deep. Chunk_01 through Chunk_12 have local pivots and layered wafer and cocoa faces. Demo_Eat_Unwrap uses bite scale tracks at 0.48 second intervals. Wrapper_Shell carries two material primitives with 24 position and normal targets each. Allow extra clearance behind and above the rest bounds during playback. Play once and clamp at six seconds to hold the empty foil. For interactive consumption the game can drive the chunk scales independently and sample wrapper weights by progress.

## Rebuild and review

Copy tools/studio_batch6 to batch6 under a studio working directory with the native export directory present. The build replaces the seven named outputs. Use Python with NumPy, SciPy and Pillow, Node with three and gltf-validator, Blender 4.5 bpy with OptiX and Segoe UI fonts. The plate directory must contain the supplied Nano Banana Wave 1 concept and photo_tex JPEGs for golden sponge cake, grass blade, gummy worm, cracker surface, chocolate bar, crumpled foil and the Colony Crunch wrapper. The builder uses the first matching filename alphabetically. Cropped photographic detail drives color and normals. The printed sleeve uses the original full plate.

1. Run `python batch6/build.py PLATES` then `python batch6/audit.py`.
2. Run `node batch6/validate.cjs` and `node batch6/playback.mjs`. The headless mixer check skips image decoding.
3. Run `python batch6/render.py 36 1280 012345678` with bpy, then `python batch6/sheet.py OUTPUT_DIRECTORY`.

The first render exposed leaf clipping, a cut-face seam and pointed chip outlines. Revised framing and profiles resolved these. Opening the leaf tip slightly fixed degenerate normals and dropping vertex-buffer usage from time samples fixed the animation accessors. All seven rebuilt byte-for-byte, passed Khronos with zero errors and warnings and measured minimum Y of zero. Three.js verified forward and reverse seeking including 12, 6 and 0 remaining chunks at 0, 3 and 6 seconds. Cycles OptiX rendered those frames and all six foods at 36 samples per pixel. The native viewer and gameplay integration remain separate checks.
