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
    a.data.energy = e
    a.data.color = col
b.ops.object.camera_add()
c = b.context.object
s.camera = c
c.data.type = "ORTHO"
for i, name in enumerate(["flowerpot", "coffeemug", "acorn", "gingerbread"]):
    if str(i) not in sys.argv[3]:
        continue
    b.ops.import_scene.gltf(
        filepath=os.path.abspath(
            os.path.join(sys.argv[4], "hyper_hill_" + name + ".glb")
        )
    )
    objs = list(b.context.selected_objects)
    for o in objs:
        if o.name == "Steal_Lock_Cover":
            o.hide_render = True
        if o.name == "Fairy lights":
            for v in list(o.data.vertices)[::162]:
                b.ops.object.light_add(type="POINT", location=o.matrix_world @ v.co)
                lamp = b.context.object
                lamp.data.energy = 0.026
                lamp.data.color = (1, 0.39, 0.044)
                lamp.data.shadow_soft_size = 0.012
    s.frame_set(1)
    b.ops.object.light_add(
        type="POINT", location=(0.01, -[0.202, 0.206, 0.214, 0.172][i], 0.097)
    )
    fill = b.context.object
    fill.data.energy = 0.83
    fill.data.color = (1, 0.76, 0.54)
    fill.data.shadow_soft_size = 0.037
    objs.append(fill)
    if i != 2:
        b.ops.object.light_add(
            type="POINT",
            location=[
                (0, 0, 0.424),
                (0.024, -0.086, 0.431),
                None,
                (0.123, 0.045, 0.437),
            ][i],
        )
        top = b.context.object
        top.data.energy = 0.095
        top.data.shadow_soft_size = 0.016
        top.data.color = (1, 0.81, 0.65)
        objs.append(top)
    if i == 2:
        b.ops.object.light_add(type="POINT", location=(0.008, -0.163, 0.233))
        small = b.context.object
        small.data.energy = 0.24
        small.data.color = (1, 0.77, 0.55)
        small.data.shadow_soft_size = 0.022
        objs.append(small)
    c.rotation_euler = (
        math.radians([65, 66, 74, 67][i]),
        0,
        math.radians([-11, 24, 10, 20][i]),
    )
    R = c.rotation_euler.to_matrix()
    c.location = R @ Vector((0, 0.169, 4))
    c.data.ortho_scale = 1.08
    s.use_nodes = True
    tree = s.node_tree
    tree.nodes.clear()
    rl = tree.nodes.new("CompositorNodeRLayers")
    glare = tree.nodes.new("CompositorNodeGlare")
    glare.glare_type = "FOG_GLOW"
    glare.quality = "HIGH"
    for inp in glare.inputs:
        if inp.name == "Threshold":
            inp.default_value = 2.4
        if inp.name == "Strength":
            inp.default_value = 0.48
        if inp.name == "Size":
            inp.default_value = 0.21
    tree.links.new(rl.outputs["Image"], glare.inputs["Image"])
    tree.links.new(
        glare.outputs["Image"],
        tree.nodes.new("CompositorNodeComposite").inputs["Image"],
    )
    s.render.filepath = os.path.abspath(os.path.join(sys.argv[5], "panel%d.png" % i))
    b.ops.render.render(write_still=True)
    for o in objs:
        b.data.objects.remove(o, do_unlink=True)
