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
    d.use = d.type == "OPTIX"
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
s.world.color = (0.155, 0.17, 0.195)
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
    ((-1.2, -0.7, 1.6), 1.35, 1, 74, (1, 0.88, 0.72)),
    ((0.6, 1.4, 1.25), 1.8, 0.45, 65, (0.76, 0.88, 1)),
    ((1.6, -0.38, 0.95), 0.26, 1.4, 17, (1, 0.91, 0.8)),
]:
    b.ops.object.light_add(type="AREA", location=loc)
    a = b.context.object
    a.rotation_euler = (-Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    a.data.shape = "RECTANGLE"
    a.data.size = w
    a.data.size_y = h
    a.data.energy = e
    a.data.color = col
b.ops.object.camera_add()
c = b.context.object
s.camera = c
c.data.type = "ORTHO"
from mathutils import Matrix
import numpy as np

floor = next(o for o in s.objects if o.type == "MESH")
for i in map(int, sys.argv[3].split(",")):
    name = (
        ["ant_swimmer_pbr"] * 2
        + ["elvished"] * 3
        + [
            "wallup04",
            "earbuds",
            "iced_coffee",
            "keychain",
            "dump_truck",
            "french_fries",
            "water_bottle",
        ]
    )
    floor.hide_render = i < 2
    s.view_settings.exposure = 1.1 if i < 2 else 0
    b.ops.import_scene.gltf(
        filepath=os.path.abspath("batch8/out/hyper_" + name[i] + ".glb")
    )
    objs = list(b.context.selected_objects)
    if i < 2:
        for o in objs:
            if o.animation_data:
                o.animation_data_clear()
            if o.type == "MESH" and o.data.shape_keys:
                sk = o.data.shape_keys
                sk.animation_data_clear()
                for key in sk.key_blocks[1:]:
                    key.value = 0
    s.frame_set(12 if i == 5 else 0)
    b.context.view_layer.update()
    az, alt, roll = [
        (0, -21, 0),
        (8, -41, 0),
        (0, 90, 0),
        (94.584, 0, -22.345),
        (41, 17, -12),
        (21, 13, 0),
        (-26, 31, 0),
        (-36, 24, 0),
        (10, 54, 0),
        (-41, 23, 0),
        (28, 27, 0),
        (-39, 26, 0),
    ][i]
    R = (
        Matrix.Rotation(math.radians(az), 3, "Z")
        @ Matrix.Rotation(math.radians(90 - alt), 3, "X")
        @ Matrix.Rotation(math.radians(roll), 3, "Z")
    )
    c.rotation_euler = R.to_euler()
    if i < 2:
        center, span = [
            ((0.005, -0.107, 0.419), 0.238),
            ((-0.008, -0.225, 0.55), 0.416),
        ][i]
        c.location = Vector(center) + R @ Vector((0, 0, 4))
    else:
        v = np.vstack(
            [
                np.array([tuple(v.co) for v in o.data.vertices])
                @ np.array(o.matrix_world.to_3x3()).T
                + np.array(o.matrix_world.translation)
                for o in objs
                if o.type == "MESH"
            ]
        ) @ np.array(R)
        mid = (v.min(0) + v.max(0)) / 2
        c.location = R @ Vector((mid[0], mid[1], 4))
        span = max(np.ptp(v[:, 0]), np.ptp(v[:, 1]) * 1.25) * 1.11
    c.data.ortho_scale = span
    s.render.filepath = os.path.abspath("batch8/p%d.png" % i)
    b.ops.render.render(write_still=True)
    for o in objs:
        b.data.objects.remove(o, do_unlink=True)
    b.ops.outliner.orphans_purge(do_recursive=True)
