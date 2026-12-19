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
for i in map(int, sys.argv[3]):
    name = [
        "donut",
        "watermelon",
        "popsicle",
        "apple",
        "waffle_cone",
        "nachos",
        "choc_eatable",
        "choc_eatable",
        "choc_eatable",
    ][i]
    b.ops.import_scene.gltf(
        filepath=os.path.abspath(
            "sculpt/actions/p91/native/exports/hyper_" + name + ".glb"
        )
    )
    objs = list(b.context.selected_objects)
    s.frame_set(max(0, i - 6) * 3 * s.render.fps)
    b.context.view_layer.update()
    pitch, yaw, z, span = [
        (57, 12, 0.134, 1.16),
        (73, -17, 0.226, 1.18),
        (51, 42, 0.064, 1.16),
        (69, 11, 0.401, 1.31),
        (62, 31, 0.181, 1.19),
        (51, -8, 0.119, 1.16),
        (50, 14, 0.053, 1.37),
        (55, 14, 0.18, 1.54),
        (42, 14, 0.01, 1.58),
    ][i]
    c.rotation_euler = (math.radians(pitch), 0, math.radians(yaw))
    R = c.rotation_euler.to_matrix()
    c.location = Vector((0, [0, 0.02, 0.17][i - 6] if i >= 6 else 0, z)) + R @ Vector(
        (0, 0, 4)
    )
    c.data.ortho_scale = span
    s.render.filepath = os.path.abspath("batch6/panel%d.png" % i)
    b.ops.render.render(write_still=True)
    for o in objs:
        b.data.objects.remove(o, do_unlink=True)
    b.ops.outliner.orphans_purge(do_recursive=True)
