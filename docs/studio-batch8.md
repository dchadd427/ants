# Native studio batch 8

Issue #326 covers nine native exports. Source plates, original GLBs, generated binaries and renders stay in the studio. No runtime pack, damage rules, food logic or model registration changes.

## Build and inspect

Copy the tools/studio_batch8 scripts into a batch8 directory under a studio working folder. Create batch8/orig and batch8/out. Put the Batch 4 swimmer in orig as hyper_ant_swimmer_pbr.glb. Set PLATES to the studio plate directory and OUT to batch8/out. Inputs include the existing figurine lean reference, the everyday concept sheet and photo_tex JPEGs for backyard hardware, rubber toys, crayon wax, golden sponge and spilled cola. Use the same plate versions across rebuilds.

Use Python with NumPy, SciPy, Pillow, Shapely and mapbox-earcut. The checks use Node with three, three-mesh-bvh and gltf-validator. Rendering uses Blender 4.5 bpy with OptiX, then Pillow with Segoe UI.

1. Run `python batch8/swim.py`, `python batch8/head.py` and `python batch8/build.py PLATES_DIRECTORY`.
2. Run `node batch8/validate.cjs` and `node batch8/audit.mjs`. Both take an optional export directory. The playback audit skips texture decoding.
3. Run `node batch8/jaws.mjs 90` and `node batch8/jaws.mjs 60 harness` against the staged swimmer. The BVH checks include clip key times and regularly spaced samples.
4. Run `python batch8/render.py 36 1280 0,1,2,3,4,5,6,7,8,9,10,11` with bpy and `python batch8/sheet.py PROOF_DIRECTORY` with Pillow.

## Findings and verification

- The swimmer had a separate legacy harness under the new straps. Replace that geometry with a single release and matching D-rings and discard unused buffers. Mirroring the original side strap exposed arm contacts. The final pair curves inward at the sockets and waist. The regulator and hose retain their original mounts. The lower seal rises over the jaws, whose upper surfaces taper away from the skirt. The release and rings share the tank flex sampler. All 26 original clips retain their sampler data. No intersections were found in 6,304 mask versus jaw poses and 5,559 front harness versus arm, head and jaw poses.
- The figurine uses a square quad patch with a matched boundary and shared smoothing at the temples. The first pass left a visible seam. Averaging across the joined perimeter removed it. Directional strand normals use roughness 0.555. The single curl and softened nose replace the pointed locks and pinched profile. The result has 75,568 triangles and retains the original 0.612 by 0.812 by 0.688 bounds.
- The fire tile uses scorched soil, emissive clinker, curved flame sheets, translucent smoke and rising sparks. The Idle morph tracks close at 2.5 seconds. Across 151 samples the swept footprint was approximately 0.774 by 0.508. Check transparency ordering and morph support in each target renderer before integration.
- Six unbranded props cover a charcoal sport earbud case, iced coffee, a three-key ring, a sandbox truck, fries and a loop-cap insulated bottle. Horizontal spans range from 0.77 to 1.06. The single-stage foods separate Edible_Body from NonEdible_Core. Reviews caught a shallow charging well, open corners on the truck panels, stretched coating texture and fries crossing the tray. Revised geometry and UV detail are in the final proofs.
- Nine byte-identical rebuilds. Khronos reported zero errors and zero warnings for every installed GLB. All measured minimum Y values were 0.0000 at rest. The 12-panel Cycles OptiX sheet measures 3956 by 4756 at 36 samples per pixel. Native viewer and game playback remain unverified.
