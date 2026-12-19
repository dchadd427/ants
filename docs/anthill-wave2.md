# Wave 2 studio anthills

Six independent GLBs share the 168 Greenhill perimeter points, 0.467476874 height and a zero ground plane. The builder reuses the original worker body and alternating leg tripods. Four workers travel between the approach and the gallery. Four follow a ray-fitted crown patrol. A 12-second Idle_Colony clip drives both groups and four traveling cloth shapes. Hide Steal_Lock_Cover to open the hatch. Tint chitin_team, chitin_gaster and Team_Accent together.

## Reproduction

Supply the original 1344 by 756 Wave 2 v2 concept sheet (SHA-256 c48f307a50d16967ae5ddf42f5ccafb69cf23c91a7565da234b4523dbdb54622) and Greenhill (SHA-256 6632bb7176b56603745fd177e058100a1a0a4ec4a31c1b4863f887b267c741c7). The builder samples the sheet for periodic color, normal and surface maps. Curved crowns use six whole repeats around the meridian. The can has an original starburst emblem.

Use Python 3.14 with NumPy, Pillow, SciPy, trimesh and manifold3d. For rendering use a separate Python with bpy 4.5 and OptiX. Run in a scratch directory with the scripts available, an empty panels directory and Node dependencies gltf-validator, three and puppeteer-core. Pass the Node module directory and browser executable to web.cjs.

~~~sh
python build.py concept.jpg hyper_greenhill.glb out 012345
python check.py hyper_greenhill.glb out
node validate.cjs out
node web.cjs "$MODULES" "$BROWSER"
python render.py 32 1600 032145 out panels
python sheet.py panels proof.png
~~~

## Review

The first pass hid the jar chambers, left gaps around the tunnel liner and put gravel close to the legs. Reduced glass opacity, widened the buried liner, lowered the threshold, seated the beach shells and moved gravel up the walls. Adjusted crown routes around the stem and battlements.

| Selector | Skin | Triangles in scene |
| --- | --- | ---: |
| 0 | Soda can | 186692 |
| 1 | Tennis ball | 254092 |
| 2 | Mason jar | 168862 |
| 3 | Igloo | 173186 |
| 4 | Pumpkin | 172856 |
| 5 | Sandcastle | 149486 |

All six passed Khronos with zero errors and warnings. The motion checker tests the body and each leg tripod against decorative obstacle bounds at all 361 keys, excluding walking surfaces and other workers. It checks hidden reversals, animated bounds and flag movement. Three.js rendered both openings with the cover hidden. Nine rays per opening reached the recessed passage on every asset. The proof uses six preview tints and a fill light at the mouth. Both studio export sets have matching SHA-256 digests. Runtime integration and performance remain untested.
