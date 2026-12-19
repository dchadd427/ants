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
s.view_settings.exposure = -1.23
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
    ((0.15, -2.1, 0.52), 2.1, 0.68, 44, (0.91, 0.95, 1)),
    ((-1.2, -0.7, 1.6), 1.04, 0.71, 114, (1, 0.88, 0.72)),
    ((-0.26, 1.6, 1.36), 2.2, 0.31, 61, (0.76, 0.88, 1)),
    ((1.6, -0.38, 0.95), 0.26, 1.4, 37, (1, 0.91, 0.8)),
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
for name in sys.argv[3:] or ["stump", "concrete", "metal", "sand"]:
    path = "sculpt/actions/p91/native/exports/hyper_biome_" + name + ".glb"
    b.ops.import_scene.gltf(filepath=os.path.abspath(path))
    objs = list(b.context.selected_objects)
    c.data.ortho_scale = 2.27 if name == "stump" else 3.01
    c.location = (1.55, -3.8, 3.68)
    c.rotation_euler = (
        (Vector((0, 0, 0.15 if name == "stump" else 0.09)) - c.location)
        .to_track_quat("-Z", "Y")
        .to_euler()
    )
    s.render.filepath = os.path.abspath("batch10/" + name + ".png")
    b.ops.render.render(write_still=True)
    for obj in objs:
        b.data.objects.remove(obj, do_unlink=True)
    b.data.orphans_purge(do_recursive=True)
