# Batch 9 food animation studies

Issue #328 covers seven native studio GLBs. The assets, source photographs, backups and proof stay in the studio. The repository carries the builders and checks. No game pack, viewer or simulation change.

## Motion and geometry

The old gelatin envelope limited each vertex independently. Near the crown that pinned individual vertices while their neighbors moved. S2 and S3 also had exposed banana geometry at rest. The rebuild seats those slices inside the shell and applies one affine field to every vertex. S1 has photographic fruit detail in its shell texture. Horizontal scale is the inverse square root of vertical scale. Both lateral displacements vary with height. This preserves volume at the keys and keeps the floor fixed. Blender clamped signed weights in the first playback test, so eight nonnegative morph weights now represent the four signed terms. A fruit emission trial was discarded to keep the natural ruby shading. Use the animated bounds for culling.

The two six-second Demo_Melt_Decay clips expand the original wet surfaces while the ice and cream collapse beneath them. The hidden sections of the two paddles extend into the fresh bars so both sticks can settle without stretching. The waffle and its lattice descend together. The scoop carries individual chips into the pool. An early placement clustered the biggest chips in the center. The final layout distributes them by original direction and staggered radius.

The pizza source is a whole pie. The builder extracts a pepperoni sector and follows the photographed radial layers from tip to rim. Both foods have ten individually removable nodes with matching cut contours. The cut faces use the original golden crumb photograph and separate fillings. Demo_Eat hides one node every 0.6 seconds. At six seconds the pizza is gone and the corn dog paddle settles to the ground. Use single playback with the final pose held.

## Rebuild and checks

Copy the scripts into a batch9 folder in the studio workspace. Use the original three Idle gelatin stages, fresh Batch 6 pop and cone, and S1 pizza and corn dog. The first run caches these inputs in batch9/orig. Keep this cache for subsequent runs. The scripts depend on those specific meshes and vertex orders.

1. Run build.py and eat.py from the studio root with Python and NumPy. They write the seven native exports.
2. Install three and gltf-validator for the scripts. Run validate.cjs and playback.mjs with Node. All seven passed with zero errors and warnings and exact zero rest minY. The headless mixer checks duration, reverse seeks, bite order and core persistence.
3. Run crown.py with Blender 4.5 bpy and NumPy. It tests 181 evaluated poses per stage at 60 fps, including both endpoints, and checks fruit containment and shell intersections. All 543 poses passed. Maximum affine residual was below 4e-8. Peak compression occurs at frame 18.
4. Run render.py with bpy and OptiX. Supply 64 1050 0 13 16 for crowns and 32 850 followed by panel numbers 1 through 12 for the food sequences. Run sheet.py with Pillow, Segoe UI fonts and the desired output PNG argument. The proof uses actual imported animation poses.

The runtime still needs an integration check for transmission, animated bounds, morph performance and clip selection.
