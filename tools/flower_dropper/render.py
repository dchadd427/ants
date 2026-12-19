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
    if d.use:
        print(d.name, d.type, flush=True)
assert any(d.use for d in p.devices)
s.cycles.device = "GPU"
s.cycles.samples = int(sys.argv[3])
s.cycles.use_denoising = True
s.cycles.transparent_max_bounces = 32
s.cycles.max_bounces = 2
s.render.resolution_percentage = 100
s.world = b.data.worlds.new("Studio")
s.world.color = (0.29, 0.34, 0.39)
s.view_settings.view_transform = "Khronos PBR Neutral"
s.render.fps = 100
b.ops.import_scene.gltf(filepath=os.path.abspath("hyper_flower_dropper.glb"))
print("frames", [(a.name, a.frame_range[:]) for a in b.data.actions], flush=True)
b.ops.mesh.primitive_plane_add(size=20, location=(0, 0, -0.0001))
ground = b.context.object
m = b.data.materials.new("Dirt")
m.use_nodes = True
ground.data.materials.append(m)
n = m.node_tree.nodes
link = m.node_tree.links.new
bs = n.get("Principled BSDF")
tex = n.new("ShaderNodeTexImage")
tex.image = b.data.images.load(os.path.abspath(sys.argv[1]))
mapping = n.new("ShaderNodeVectorMath")
mapping.operation = "SCALE"
mapping.inputs["Scale"].default_value = 18
link(n.new("ShaderNodeTexCoord").outputs["UV"], mapping.inputs[0])
link(mapping.outputs[0], tex.inputs[0])
link(tex.outputs[0], bs.inputs[0])
bs.inputs["Roughness"].default_value = 0.95
bump = n.new("ShaderNodeBump")
bump.inputs["Distance"].default_value = 0.026
link(tex.outputs[0], bump.inputs["Height"])
link(bump.outputs[0], bs.inputs["Normal"])
for loc, energy, size, color in [
    ((-1.6, -1.5, 2.9), 76, 1.6, (1, 0.93, 0.82)),
    ((1.1, 1.4, 2.1), 54, 1.2, (0.94, 1, 1)),
    ((1, -2, 1.4), 19, 0.85, (0.83, 0.9, 1)),
]:
    b.ops.object.light_add(type="AREA", location=loc)
    lamp = b.context.object
    lamp.rotation_euler = (
        (Vector((0, 0, 0.7)) - lamp.location).to_track_quat("-Z", "Y").to_euler()
    )
    lamp.data.energy = energy
    lamp.visible_glossy = loc[0] != 1.1
    lamp.data.size = size
    lamp.data.shape = "DISK"
    lamp.data.color = color
b.ops.object.camera_add()
cam = s.camera = b.context.object
cam.data.type = "ORTHO"
W = int(sys.argv[2])
for i, (az, el, span, frame) in enumerate(
    [(0, 60, 1.18, 0), (0, 56, 1.65, 0), (-33, 38, 1.12, 0), (8, 21, 1.95, 35)]
):
    if i == 3:
        for obj in s.objects:
            ad = obj.animation_data
            if ad:
                strip = ad.nla_tracks["Dance"].strips[0]
                ad.action = strip.action
                ad.action_slot = strip.action_slot
    s.frame_set(frame)
    head = b.data.objects["dflower_head"].matrix_world.translation.copy()
    print(i, head, flush=True)
    aim = head if i in (0, 2) else head * 0.5
    if i == 1:
        aim.z += 0.23
    if i == 3:
        aim.z += 0.13
    ground.hide_render = s.render.film_transparent = i == 0
    s.render.resolution_x = W // 2 if i == 0 else W
    s.render.resolution_y = int(W * 0.65)
    a, e = map(math.radians, (az, el))
    v = Vector((math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e)))
    for obj in s.objects:
        if obj.type == "MESH" and obj.name.startswith(
            ("dflower_leaves", "dflower_stem")
        ):
            obj.hide_render = i == 0
    if i == 0:
        v = b.data.objects["dflower_head"].matrix_world.to_quaternion() @ Vector(
            (0, 0, 1)
        )
        print("view", v)
    cam.location = aim + v * 4
    cam.rotation_euler = (-v).to_track_quat("-Z", "Y").to_euler()
    if i == 0:
        from mathutils import Quaternion

        cam.rotation_euler = (
            b.data.objects["dflower_head"].matrix_world.to_quaternion()
            @ Quaternion((0, 0, 1), -0.12)
        ).to_euler()
    cam.data.ortho_scale = span
    s.render.filepath = os.path.abspath(f"flower_{i}.png")
    b.ops.render.render(write_still=True)
