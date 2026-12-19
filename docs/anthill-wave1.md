# Wave 1 anthill skins

These are standalone studio exports. The game pack and runtime remain unchanged. Supply the original 1024 by 1024 macro sheet and Greenhill GLB separately. The plate has terracotta and porcelain across the top, oak and gingerbread below. The reference SHA-256 is 6632bb7176b56603745fd177e058100a1a0a4ec4a31c1b4863f887b267c741c7.

## Build and check

Use Python 3.14 with NumPy, Pillow, SciPy, trimesh 5.1 and manifold3d 4.0. Node needs gltf-validator on its module path. Make an empty panel directory before rendering. The render script runs under a separate Python with Blender 4.5 bpy and Cycles OptiX. It selects the RTX 2070.

~~~sh
python tools/anthill_wave1/build.py plate.jpg hyper_greenhill.glb exports/hyper 0123
python tools/anthill_wave1/check.py hyper_greenhill.glb exports/hyper
node tools/anthill_wave1/validate.cjs exports/hyper
python tools/anthill_wave1/render.py 48 1800 0123 exports/hyper panels
python tools/anthill_wave1/sheet.py hyper_anthill_wave1_v3_proof.png panels
~~~

Each digit selects a quadrant in reading order. The generator samples surface patches, blends offset crops and adds relief, pores and local occlusion. It embeds PNG color, tangent normal and packed occlusion, roughness and metalness maps. The geometric assemblies have separate closed solids with overlapping details. Weld UV and shading splits for topology checks.

The Greenhill shaft opens upward. The new ground arches face its downhill approach on +Z. All 168 ground perimeter points match, with radius 0.501538494, height 0.467476875 and minimum Y zero. Hide Steal_Lock_Cover to show the open state in the proof. Tint Team_Accent, chitin_team and chitin_gaster together, retaining the darker abdomen. The gingerbread lamps use emissive strength with additional studio lighting in the proof.

## Living colony revision

Greenhill supplies the worker body, eyes, antennae and alternating leg tripods. The reference has ten workers and three clips including an eight-second idle. Wave 1 v3 instances eight workers on a 12-second Idle_Colony loop. Four workers follow staggered paths through the arch with separate approach lanes. They shrink to zero in the dark inner gallery before reversing. The others patrol the exterior. Seeded timing changes vary their stride and pause for small exploratory turns. Antennae move with the worker body.

The old acorn pivot has been removed. All four accents have four position and normal morph targets. Two pairs of out-of-phase waves propagate down the fabric, fading to zero at the support. The mug tag uses sixteen subdivisions per edge. The flag and leaf have 28 stations. The bow uses its knot as the attachment. Playback needs animated morph weights and node scale. The studio proof applies example team colors in Blender. Runtime tint and animation support need separate integration testing.

Both entrances have hollow tapered linings with uneven shelves, gravel, branching roots and vertex shading. The threshold rises above the forest floor so the passage can descend without breaking the ground plane. The proof uses local fill lights inside the openings. These lights are studio aids and are absent from the exported models.

Initial gravel extended below ground. Limiting stone size by local height fixed the bounds. Motion probes exposed intersections with moss, cupule scales, sugar and the bank at the candy doorway. The revised paths use ray hits, periodic splines and extra body support samples over uneven surfaces. The earlier six-second cycle passed five body probes per worker. The v3 check covers transformed bounds at every key. This check does not guarantee continuous foot contact between keys.

## Verification for issue 307

The first pass exposed degenerate pennant caps, an overhanging twig and coincident icing endpoints. Centered cap triangulation, shorter rear supports and offset icing starts resolved them. The second lighting pass improved vent shadows and porcelain crazing. Checked the decoded GLBs for positive closed volume, nondegenerate triangles, dimensions, material maps and named meshes. Khronos reported zero errors and warnings on every file. The combined review sheet uses 24 samples per hill panel and includes two cloth poses. Windows line endings affected the initial repository checks. All 200 mutant specs passed against LF-normalized sources.

The checker verifies loop endpoints, two animated leg groups per worker and transformed worker bounds for 361 keys, hidden gallery turns, the tint materials and cloth motion. Counts include all eight instances.

| Skin | Triangles |
| --- | ---: |
| Flowerpot | 273462 |
| Coffee mug | 187278 |
| Acorn | 263516 |
| Gingerbread | 228006 |

## Flowerpot cleanup for #307

The earlier dominant-axis projection changed direction across the curved wall. The clay now uses six full repeats around the circumference with a whole-tile offset at the back. Color, normal and packed maps share the same coordinates. A denser sector follows a tapered, forked groove instead of subtracting deep prisms.

Oblique WebGL views exposed terrain at the far end of the tunnel and small areas of clay inside the lining. The low floor now extends past the blind bend. The wider arch clears the flared earthen lining and its lower edge sits in the approach. The top moss touches the inset floor. Both patrols turn inward near the tuft.

Use skin selector 0 for the builder and append flowerpot to the checker command for this asset alone. The checker compares all transformed body and leg vertices over 361 keys against a separating plane through the nearest upper moss vertex. The measured clearance was at least 0.0215 model units. All eight workers, the 12-second loop, hidden gallery reversals and four cloth targets passed. Reviewed the export in Three.js WebGL and Cycles OptiX. Khronos reported zero errors and warnings. Minimum Y was zero.
