# Combat belt pickup (item 62)

The pickup and the Combat flower reveal both use `tools/ant_models/sculpted/pu_comb.glb`.
The pack builder loads that file through `map_items/items_powerups.py`. Rebuild it from
the repository root with Python, Blender's `bpy==4.3.0`, NumPy and Pillow.

```sh
python -m tools.ant_models.build_combat_belt
python tools/ant_models/build_game_pack.py
python tests/scripts/test_ant_models.py
```

Round 2 Option B uses four curved arms with rolled tips, three tangent-aligned pouches
per arm and a domed brass stud. The game uses Y up and a centered ground pivot.
The four tips sit at Y = 0, without the presentation render's floor offset.
The X/Z footprint stays 0.88269 by 0.78850. Height increases from 0.157 to 0.43241.
The existing scale and sprite offsets stay in `SCULPTED_POWERUP_METRICS`.

## Material bake and checks

The original belt referenced nine external Atelier PNGs. The first draped version
kept those references and projected UVs obliquely, leaving 51 triangles with
zero UV area. The current Blender build unwraps the straps along their sampled
curves and maps the lids separately from the side walls. Repeated components
share atlas regions. UV seams split 5,050 positions into 7,090 vertices.
The mesh retains 9,180 triangles and the original bounds.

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

The 849,668-byte standalone GLB embeds three 512-square indexed PNGs for
base color, normals and metallic-roughness. The default pack rebuilds the
same atlas at its 256-pixel cap and shares it with the flower reveal.
The compressed packs total 18.81 MiB.
Prior Khronos validation found no errors and six runtime tangent warnings.
Cycles renders were checked at two elevations. Live renderer review remains
outstanding.
