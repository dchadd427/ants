# Arena surfaces, first four studies

Issue #330 covers four native studio cutaways. The studio retains the reference, GLBs and proof. No pack or runtime changes.

## Reproduction

Copy the six scripts into batch10 at the studio root. Create the native export directory before building. Run build.py with the original 1344 by 756 arena biomes concept sheet JPEG as its first argument. An optional list of names limits the rebuild. Use Python 3.14 with NumPy, Pillow and SciPy. The four top-row panels supply the photographic detail. The 2048-square albedo, tangent normal and packed occlusion, roughness and metallic maps combine those lower resolution samples with synthesized microstructure. The oil colors are baked into the metal finish. Resin and rain use glTF transmission.

Run validate.cjs and orbit.cjs with Node, gltf-validator and three. The headless loader substitutes image handles to test geometry. Blender decodes the real embedded maps. Run render.py with arguments 48 1520 in Blender 4.5 bpy with Cycles OptiX, then sheet.py with the destination PNG using Pillow and Segoe UI and Consolas fonts.

## Review results

| Surface | Footprint in metres | Triangles |
|---|---|---:|
| Stump | 2.005 by 1.991 | 378944 |
| Concrete | 2.035 by 2.029 | 246320 |
| Metal | 2.000 by 2.000 | 128424 |
| Sand | 2.029 by 2.032 | 190920 |

Full corner clipping collapsed faces, so the slab corners use partial compression. Explicit tangents cleared two validator warnings per tile. The first proof led to finer moss tips, darker aggregate, chamfered bolt corners, subtler oil and a front fill for the cut edges. The initial bark footprint reached 2.19 metres and was reduced before the final render.

All four rebuilt byte-for-byte, passed Khronos with zero errors and warnings, and had exact zero minimum Y. All 96 Three.js orbital rays hit. The 3120 by 2784 sheet uses the imported exports. Profile the dense showcase geometry and check transmission in the native viewer before game integration.
