# WALLUP04 pure flames

Issue #338 supersedes the batch 8 fire tile only. Use this builder last. The studio retains the source images, generated GLB and proof. No runtime pack changes.

## Reference and scale

Catalog entry 134 lists 9fire01 through 9fire05. The action atlas contains IDs 316 through 319, sized 29 x 33, 30 x 31, 30 x 32 and 30 x 31 pixels. ID 320 is absent. Frame 316 at (1464, 1322) is the comparison crop. At 32 pixels per tile its full front bounds are 0.90625 wide and 1.03125 tall. Fire-colored pixels occupy rows 0 through 30. The effect carries the fire through the last two brown rows to ground level. The central plume, two neighboring peaks and low curling fans guide the silhouette. The original has no depth channel. The 12-pixel depth is an artistic estimate from the low fans.

The initial red-heavy render was adjusted toward the atlas gold and white cores, with more visible sparks. The proof plane was extended to remove the far edge. The plane is exclusive to the render scene. All four GLB meshes use alpha blending. The 32 morph poses wrap to the first pose at 2.5 seconds. Sparks shrink to zero across their reset.

## Reproduction

From a clean output directory, use the scripts in tools/wallup04. Supply the studio root containing inputs/actions149.json and inputs/atlas143.png, and the studio wet mud bridge macro plate for fine edge variation and the proof ground.

1. Run `python build.py STUDIO_ROOT MACRO_JPEG` with Pillow and NumPy.
2. Run `node audit.mjs` with three and gltf-validator installed. The validator reads the complete GLB. The Three.js geometry audit skips texture decoding.
3. Run `python render.py MACRO_JPEG 1440 32` using Blender 4.5 bpy with OptiX, then `python proof.py PROOF_DIRECTORY` with Pillow and Segoe UI.
4. Install hyper_wallup04.glb in native exports. Recheck with `node audit.mjs EXPORT_DIRECTORY`.

Verified byte-identical rebuild, 8,580 triangles, Khronos zero errors and warnings, matching loop endpoints and zero minimum Y at 151 playback samples. The 2946 x 2086 proof compares the original crop with the front render at equal scale, then shows a 56-degree RTS angle and matching low camera views at 0 and 1.25 seconds. Native game playback and alpha ordering remain unverified.
