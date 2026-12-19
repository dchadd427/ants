import math
import os
import sys

import bpy as b
from mathutils import Vector

b.ops.wm.read_factory_settings(use_empty=True)
s = b.context.scene
s.render.engine = "CYCLES"
p = b.context.preferences.addons["cycles"].preferences
p.compute_device_type = "OPTIX"
p.get_devices()
for d in p.devices:
    d.use = d.type == "OPTIX" and "2070" in d.name
    print(d.name, d.type, d.use, flush=True)
assert any(d.use for d in p.devices)
s.cycles.device = "GPU"
s.cycles.samples = int(sys.argv[1])
s.cycles.use_denoising = True
s.cycles.max_bounces = 5
s.render.resolution_x = int(sys.argv[2])
s.render.resolution_y = int(sys.argv[2]) * 4 // 5
s.render.resolution_percentage = 100
s.world = b.data.worlds.new("Softbox")
s.world.color = (0.105, 0.115, 0.13)
s.view_settings.look = "AgX - Medium High Contrast"
b.ops.mesh.primitive_plane_add(size=100, location=(0, 0, -0.00003))
m = b.data.materials.new("Slate")
m.use_nodes = True
b.context.object.data.materials.append(m)
n = m.node_tree.nodes
l = m.node_tree.links.new
bs = n.get("Principled BSDF")
bs.inputs["Base Color"].default_value = (0.011, 0.012, 0.014, 1)
bs.inputs["Specular IOR Level"].default_value = 0.055
bs.inputs["Roughness"].default_value = 0.68
noise = n.new("ShaderNodeTexNoise")
noise.inputs["Scale"].default_value = 260
noise.inputs["Detail"].default_value = 4
l(n.new("ShaderNodeTexCoord").outputs["Object"], noise.inputs[0])
bump = n.new("ShaderNodeBump")
bump.inputs["Distance"].default_value = 0.0006
bump.inputs["Strength"].default_value = 0.48
l(noise.outputs[0], bump.inputs["Height"])
l(bump.outputs[0], bs.inputs["Normal"])
for loc, w, h, e, col in [
    ((-1.2, -0.7, 1.6), 1.35, 1, 58, (1, 0.88, 0.72)),
    ((0.6, 1.4, 1.25), 1.8, 0.45, 61, (0.76, 0.88, 1)),
    ((1.6, -0.38, 0.55), 0.26, 1.4, 17, (1, 0.91, 0.8)),
]:
    b.ops.object.light_add(type="AREA", location=loc)
    a = b.context.object
    a.rotation_euler = (-Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    a.data.shape = "RECTANGLE"
    a.data.size = w
    a.data.size_y = h
    a.data.energy = e * 0.74
    a.data.color = col
b.ops.object.camera_add()
c = b.context.object
s.camera = c
c.data.type = "ORTHO"
import numpy as np
from mathutils import Matrix

width = int(sys.argv[2])
for i in map(int, sys.argv[3]):
    name = "hyper_corndog_s" + str(i) if i <= 5 else "hyper_arm" + str(1 + (i - 6) % 2)
    b.ops.import_scene.gltf(filepath=os.path.abspath(name + ".glb"))
    objs = list(b.context.selected_objects)
    food = i <= 5
    detail = i >= 8
    s.render.resolution_x = width if food or detail else width * 2
    s.render.resolution_y = int(width * 1.52) if food else width
    az, alt, roll = (
        (-120, 51, 180) if food else ((-42, 32, 0) if i == 6 else (49, 35, 0))
    )
    if detail:
        az, alt = (-62, 24) if i == 8 else (73, 32)
    R = (
        Matrix.Rotation(math.radians(az), 3, "Z")
        @ Matrix.Rotation(math.radians(90 - alt), 3, "X")
        @ Matrix.Rotation(math.radians(roll), 3, "Z")
    )
    c.rotation_euler = R.to_euler()

    def points(o):
        v = np.empty(len(o.data.vertices) * 3, "f")
        o.data.vertices.foreach_get("co", v)
        return v.reshape(-1, 3) @ np.array(o.matrix_world.to_3x3()).T + np.array(
            o.matrix_world.translation
        )

    b.context.view_layer.update()
    v = np.vstack([points(o) for o in objs if o.type == "MESH"]) @ np.array(R)
    if detail:
        v = np.vstack(
            [
                points(o)
                for o in objs
                if o.type == "MESH" and o.data.materials[0].name.startswith("Bearing")
            ]
        ) @ np.array(R)
    center = (v.min(0) + v.max(0)) / 2
    c.location = R @ Vector((center[0], center[1], 4))
    c.data.ortho_scale = (
        0.135
        if detail
        else max(
            np.ptp(v[:, 0]) * (1.52 if food else 1),
            np.ptp(v[:, 1]) * (1 if food else 2),
        )
        * 1.15
    )
    s.render.filepath = os.path.abspath(f"p{i}.png")
    b.ops.render.render(write_still=True)
    for o in objs:
        b.data.objects.remove(o, do_unlink=True)
