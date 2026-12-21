# Combat belt pickup (item 62)

The pickup and the Combat flower reveal both use `tools/ant_models/sculpted/pu_comb.glb`.
The pack builder loads that file through `map_items/items_powerups.py`. Rebuild it from
the repository root with Python, Blender's `bpy==4.3.0`, NumPy and Pillow.

```sh
python -m tools.ant_models.build_combat_belt
python tests/scripts/test_ant_models.py -k studio_r911
```

Round 2 Option B uses four curved arms with rolled tips, three tangent-aligned pouches
per arm and a domed brass stud. The game uses Y up and a centered ground pivot.
The four tips sit at Y = 0, without the presentation render's floor offset.
The X/Z footprint stays 0.88269 by 0.78850. Height increases from 0.157 to 0.43241.
The existing scale and sprite offsets stay in `SCULPTED_POWERUP_METRICS`.

The Blender generator uses single-segment bevels and shared vertices to keep the model
under 10,000 triangles and 6,000 vertices. It sorts triangles to stabilize Blender's
face order across exports. Vertex colors adapt the six shared Atelier materials to the
review palette. The pack supplies the external PBR maps and the renderer derives
tangent space, which accounts for the six Khronos tangent warnings.
