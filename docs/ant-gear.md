# Swimmer and Combat studio gear

Issue #311 covers two native studio exports. This change supplies the rebuild and checks. The GLBs and proof stay in the studio workspace.

## Fit

The original Swimmer carried a narrow support. The first saddle touched the abdomen and the neck swept through the valve in Swim. A shorter contoured saddle, paired closed webbing loops, stainless cams, a padded extension to the original shoulder harness and a raised regulator line clear the sampled motion. The webbing routing follows [Dive Rite's TransPac manual](https://www.diverite.com/wp-content/uploads/2024/01/TransPac-XT-Harness-Manual.pdf#page=25).

The original rigid thorax hierarchy carries the tank and hose. A neck-driven morph extends the back pad for head clearance. Three more hose targets follow the mask socket. The mouthpiece moves with the mask. All original animation tracks, skeletons, skin data, team materials and image bytes remain intact. Playback needs glTF morph-weight support.

Combat has five waist pouches per side and ten unchanged shoulder pouches. Each waist module reuses the original leather, canvas, stitching, UVs, colors and snap. A rear pouch was lifted to clear the leg bristles in Stunned. Measured with nearest canvas vertices between neighbors on each side, the average gap changed from 0.10874 to 0.05284 model units. Buckle openings are excluded.

## Reproduction

Run from a studio working directory with the original hyper_ant_swimmer_pbr.glb and hyper_ant_combat_pbr.glb in sculpt/tmp_backups. The builder checks source hashes. Create the gear311 output directory and place the scripts from tools/ant_gear there. Use NumPy, SciPy, Pillow and a separate Blender 4.5 bpy interpreter with Cycles OptiX for rendering. Install three, three-mesh-bvh and gltf-validator where Node can resolve them.

1. Run `python gear311/build.py` then `python gear311/gaps.py`.
2. Run `node gear311/audit.mjs 60` to compare original tracks and embedded data, validate both files, measure rest bounds and sample all key times plus a 60 Hz grid. The last column lists unexpected mesh intersections. The preceding count tracks hose contact with the socket while the model is visible. Death clips scale the model to zero.
3. With bpy run `python gear311/render.py 32 1800 2301 gear311`. Then run `python gear311/sheet.py ant_gear_swimmer_combat_proof.png`.

The final builds passed Khronos with zero errors and warnings each. Rest minY was zero for both. The 19 Combat and 26 Swimmer clips yielded 7,556 sampled poses with no unexpected intersections between the waist modules and tested limbs or between the tank/hose and tested head, abdomen and limbs. This is a sampled geometry check. Game playback remains untested.
