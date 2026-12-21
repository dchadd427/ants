# Combat belt pickup (item 62)

The pickup and the Combat flower reveal both use `tools/ant_models/sculpted/pu_comb.glb`.
The pack builder loads that file through `map_items/items_powerups.py`. Rebuild it from
the repository root with Python, Blender's `bpy==4.3.0`, NumPy and Pillow.

```sh
python -m tools.ant_models.build_combat_belt
python tools/ant_models/build_game_pack.py
python tests/scripts/test_ant_models.py
```

## Variant B for #594

Four curved arms carry three pouches each. The belt retains its 9,180 triangles
and three byte-identical 512-square PBR maps. Crossed leather straps, webbing,
stitching and brass rivets add 4,848 triangles for a total of 14,028.
The pickup and flower reveal share the asset. Scale and sprite offsets stay
in `SCULPTED_POWERUP_METRICS`.

The +104 degree trial aimed the buckle down. The final +62 degree X rotation
from flat points it 28 degrees above horizontal. Measuring only the belt
left the rear straps below zero. `combat_harness.py` measures both meshes
after tilt and raises the lowest point to Y = 0.018. Rotation about Y
preserves that clearance throughout the spin. The renderer applies its
usual bounding-box adjustment and hover separately.

The lower arms (±131 degrees) originally repeated the upper arms with their
flaps upside down. Each lower pouch now turns 180 degrees around its own
outward normal, including the snaps and stitching. Turning before fitting
rescaled the belt and produced 227 coplanar pairs. The builder now preserves
the original fit, baked tint, UVs and triangle diagonals, then applies the
turn in pouch space. The seat centers stay fixed while the outer edges move.

The standalone bounds are (-0.44706, 0.018, -0.53004) to
(0.44706, 0.80668, 0.24141). A positive-area overlap check in source
coordinates at plane tolerance 1e-6 found 216 inherited coplanar triangle
pairs and zero added pairs. Staggered strap ends meet the belt in all four
quadrants. The rivet rims use separate UV strips to avoid collapsed UVs.

## Material bake and checks

The original belt referenced nine external Atelier PNGs. The first draped version
kept those references and projected UVs obliquely, leaving 51 triangles with
zero UV area. The current Blender build unwraps the straps along their sampled
curves and maps the lids separately from the side walls. Repeated components
share atlas regions. UV seams split 5,050 positions into 7,090 vertices.
These counts describe the original belt before the rear straps are attached.

The original brass sole sat only 0.0005 units below the leather, and the
strips ended in one plane. The leather now ends 0.004 units above the sole.
The strip ends stop at staggered depths inside the beveled cap. Comparing
the exported brass and leather core triangles at each curled tip found
four coplanar pairs before the fix and zero after it (tolerance 0.000001).
All three embedded PNGs matched the previous export byte for byte.

`combat_textures.py` combines the existing leather, cloth and brass maps into
four tiles with a dedicated stitched flap. Seeded stains, worn edges, punched
stitch grooves, raised thread, canvas weave and patina affect color, tangent
normals or material response. A 32-ray hemisphere bake adds short-range
occlusion to the vertex tint. Combat material variants isolate these UVs
from the other pickups.

The 1,237,324-byte standalone GLB embeds indexed PNGs for base color,
normals and metallic-roughness. The default pack rebuilds the same atlas
at its 256-pixel cap. The pickup and flower reveal tests cover both uses.
The final Cycles review used overhead, front and rear views.
