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
import numpy as np
from mathutils import Matrix


w = int(sys.argv[2])
for i in map(int, sys.argv[3]):
    name = "hill_" + "sodacan tennisball masonjar igloo pumpkin sandcastle".split()[i]
    b.ops.import_scene.gltf(
        filepath=os.path.abspath(os.path.join(sys.argv[4], "hyper_" + name + ".glb"))
    )
    objs = list(b.context.selected_objects)
    color = [
        (0.03, 0.45, 1, 1),
        (0.85, 0.025, 0.09, 1),
        (0.06, 0.88, 0.39, 1),
        (1, 0.095, 0.024, 1),
        (0.45, 0.045, 1, 1),
        (0.015, 0.63, 0.88, 1),
    ][i]
    for o in objs:
        if o.name.startswith("Steal_Lock_Cover"):
            o.hide_render = True
        if o.type != "MESH":
            continue
        for mat in o.data.materials:
            if mat.name.startswith(("chitin_team", "chitin_gaster", "Team_Accent")):
                bs = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
                sock = bs.inputs["Base Color"]
                if sock.is_linked:
                    link = sock.links[0].from_socket
                    mix = mat.node_tree.nodes.new("ShaderNodeMixRGB")
                    mix.blend_type = "MULTIPLY"
                    mix.inputs[0].default_value = 1
                    mix.inputs[2].default_value = color
                    mat.node_tree.links.new(link, mix.inputs[1])
                    mat.node_tree.links.new(mix.outputs[0], sock)
                    mat.name = "Tinted cloth"
                else:
                    sock.default_value = tuple(
                        x * (0.68 if "gaster" in mat.name else 1) for x in color[:3]
                    ) + (1,)

    def points(o):
        v = np.empty(len(o.data.vertices) * 3, "f")
        o.data.vertices.foreach_get("co", v)
        return v.reshape(-1, 3) @ np.array(o.matrix_world.to_3x3()).T + np.array(
            o.matrix_world.translation
        )

    def render(label, az, alt, roll, width, height, frame=0, detail=False):
        s.frame_set(frame)
        b.context.view_layer.update()
        R = (
            Matrix.Rotation(math.radians(az), 3, "Z")
            @ Matrix.Rotation(math.radians(90 - alt), 3, "X")
            @ Matrix.Rotation(math.radians(roll), 3, "Z")
        )
        c.rotation_euler = R.to_euler()
        v = np.vstack(
            [
                points(o)
                for o in objs
                if o.type == "MESH" and (not detail or o.name.startswith("Team_Accent"))
            ]
        ) @ np.array(R)
        center = (v.min(0) + v.max(0)) / 2
        c.location = R @ Vector((center[0], center[1], 4))
        c.data.ortho_scale = (
            max(np.ptp(v[:, 0]), np.ptp(v[:, 1]) * width / height)
            * max(1, height / width)
            * (1.36 if detail else 1.115)
        )
        s.render.resolution_x = width
        s.render.resolution_y = height
        s.render.filepath = os.path.abspath(label + ".png")
        b.ops.render.render(write_still=True)

    b.ops.object.light_add(
        type="POINT",
        location=(0, -[0.188, 0.219, 0.177, 0.284, 0.191, 0.215][i], 0.097),
    )
    lamp = b.context.object
    lamp.data.energy = 0.43 if i != 4 else 0.68
    lamp.data.color = (1, 0.38, 0.065) if i == 4 else (1, 0.78, 0.55)
    lamp.data.shadow_soft_size = 0.033
    render(
        os.path.join(sys.argv[5], str(i)),
        [-31, -17, -14, -21, 18, -24][i],
        25,
        0,
        w,
        w * 3 // 4,
        13,
    )
    for o in objs + [lamp]:
        b.data.objects.remove(o, do_unlink=True)
