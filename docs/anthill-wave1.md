# Wave 1 anthill skins

These are standalone studio exports. The game pack and runtime remain unchanged. Supply the original 1024 by 1024 macro sheet and Greenhill GLB separately. The plate has terracotta and porcelain across the top, oak and gingerbread below. The reference SHA-256 is 6632bb7176b56603745fd177e058100a1a0a4ec4a31c1b4863f887b267c741c7.

## Build and check

Use Python 3.14 with NumPy, Pillow, SciPy, trimesh 5.1 and manifold3d 4.0. Node needs gltf-validator on its module path. Make an empty panel directory before rendering. The render script runs under a separate Python with Blender 4.5 bpy and Cycles OptiX. It selects the RTX 2070.

~~~sh
python tools/anthill_wave1/build.py plate.jpg hyper_greenhill.glb exports/hyper 0123
python tools/anthill_wave1/check.py hyper_greenhill.glb exports/hyper
node tools/anthill_wave1/validate.cjs exports/hyper
python tools/anthill_wave1/render.py 48 1600 0123 exports/hyper panels
python tools/anthill_wave1/sheet.py hyper_anthill_wave1_proof.png panels
~~~

Each digit selects a quadrant in reading order. The generator samples surface patches, blends offset crops and adds relief, pores and local occlusion. It embeds PNG color, tangent normal and packed occlusion, roughness and metalness maps. The geometric assemblies have separate closed solids with overlapping details. Weld UV and shading splits for topology checks.

The Greenhill shaft opens upward. The new ground arches face its downhill approach on +Z. All 168 ground perimeter points match, with radius 0.501538494, height 0.467476875 and minimum Y zero. Hide Steal_Lock_Cover to show the open state in the proof. Tint Team_Accent only. The gingerbread lamps use emissive strength with additional studio lighting in the proof.

## Verification for issue 307

The first pass exposed degenerate pennant caps, an overhanging twig and coincident icing endpoints. Centered cap triangulation, shorter rear supports and offset icing starts resolved them. The second lighting pass improved vent shadows and porcelain crazing. Checked the decoded GLBs for positive closed volume, nondegenerate triangles, dimensions, material maps and named meshes. Khronos reported zero errors and warnings on every file. The proof uses 48 samples per panel at 1600 by 1280. Windows line endings affected the initial repository checks. All 200 mutant specs passed against LF-normalized sources.

| Skin | Triangles |
| --- | ---: |
| Flowerpot | 117038 |
| Coffee mug | 128318 |
| Acorn | 207954 |
| Gingerbread | 171850 |
