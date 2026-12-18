# Flower dropper paddles · #341

The catalog maps the dancing dropper to 420 and the still flower to 421. The action atlas omitted the head frames, so comparison uses the legacy 118 × 118 sprite_0597.png. Eight white paddles surround the face. Their broad sections span about 14–16 pixels against roughly 59 pixels of glasses. The previous two studio GLBs were identical and already contained eight shells. The small-map impression of sixteen remains unverified in the game.

The rebuild keeps the centerlines and increases maximum paddle width from 0.090 to 0.099–0.105 on a 0.796 bloom with a 0.393 frame. The rounded cap starts at 86.5% of petal length instead of 77%. The original cupping, droplets, warm bases and veins remain. The first tangent pass produced zero vectors at the 16 cap centers, where UV gradients vanish. The final pass constructs orthogonal cap tangents. The comparison camera isolates the head and aligns to its normal to avoid foreshortening and cropped tips.

## Reproduction

Use a separate output directory. Keep the original studio GLB as source.glb. The builder checks its SHA-256 before editing. Install three 0.187.0, three-mesh-bvh 0.10.1 and gltf-validator 2.0.0-dev.3.10 where the scripts can resolve them. Run the following with the script paths adjusted to tools/flower_dropper.

1. Run `node build.mjs source.glb` to generate hyper_flower_dropper.glb and hyper_flower1.glb. Apply this after any full studio rebuild.
2. Run `node audit.mjs . source.glb`. After installing both files in native exports, rerun with the export directory in place of the dot.
3. With Blender 4.5 bpy and OptiX run `python render.py SOIL_JPEG 1600 48`. Use the studio soil plate. With Pillow and Segoe UI run `python proof.py sprite_0597.png flower_dropper_exact_petals_proof.png`.

Both installed outputs have SHA-256 `8b95321ffa097834cf658fedbee3d58d6d946dc6499f2e81e98c2d7a461a23d3`. Rebuilds match. Each has 84,264 triangles, zero Khronos errors and warnings, and minimum Y 0.0000 at rest and throughout 241 Idle and 141 Dance samples. Only petal positions, normals, tangents and position bounds change. The studio retains the GLBs and proof. No runtime pack change.
