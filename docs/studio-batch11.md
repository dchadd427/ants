# Batch 11 terrain studies

Issue #332 covers four approximately two-meter cutaway tiles. The native studio holds the source plates, exports and proof. The repository holds the builders and checks. No runtime pack changes.

## Build and review

Copy the scripts from tools/studio_batch11 into batch11 in the studio workspace. Run from the studio root with the existing native export directory.

1. Run plates.py with the source directory argument using Pillow and NumPy. Use the original arena concept sheet, wet mud bridge and mossy granite plates. The bottom row supplies the cedar, ceramic and winter samples. The script adds fine relief, grain and weave and derives tangent normals and packed occlusion and roughness.
2. Run build.py with bpy 4.5.3. It replaces the four native studio GLBs. An isolated rebuild reproduced every position, index, normal, UV and embedded image. Blender tangent buffers varied on three models.
3. Run validate.cjs with Node and gltf-validator. It reads the actual vertex positions and node translations. All four exports passed with zero errors, zero warnings and exact zero minimum Y.
4. Run render.py with bpy and arguments 40 1440 3 2 0 1 for the Cycles OptiX panels. Run sheet.py with the output PNG argument using Pillow and Segoe UI. It checks all 33 embedded images for 2048 by 2048 dimensions before composing the labeled proof.

| Study | Triangles | Proof review |
| --- | ---: | --- |
| Picnic | 68,788 | Raised the gingham folds to clear the nail caps and cedar. |
| Kitchen | 32,870 | Increased syrup transmission and rounded its meniscus to reveal the grout. |
| Winter | 295,594 | Deepened the ice color and widened the snow margin around the fractures. |
| Autumn | 280,348 | Tapered the root into the soil and replaced grain on the leaves with mottled detail. |

These are showcase meshes. Check frame cost and transmission support in the target renderer before game integration.
