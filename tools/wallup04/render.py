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
s.world.color = (0.06, 0.06, 0.075)
s.view_settings.view_transform = "Khronos PBR Neutral"
s.render.fps = 24
b.ops.import_scene.gltf(filepath=os.path.abspath("hyper_wallup04.glb"))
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
tex.image = b.data.images.load(sys.argv[1])
mapping = n.new("ShaderNodeVectorMath")
mapping.operation = "SCALE"
mapping.inputs["Scale"].default_value = 5
link(n.new("ShaderNodeTexCoord").outputs["UV"], mapping.inputs[0])
link(mapping.outputs[0], tex.inputs[0])
link(tex.outputs[0], bs.inputs[0])
bs.inputs["Roughness"].default_value = 0.95
bump = n.new("ShaderNodeBump")
bump.inputs["Distance"].default_value = 0.026
link(tex.outputs[0], bump.inputs["Height"])
link(bump.outputs[0], bs.inputs["Normal"])
b.ops.object.light_add(type="AREA", location=(-1, -1, 2))
b.context.object.data.energy = 32
b.context.object.data.shape = "DISK"
b.context.object.data.size = 2
b.ops.object.camera_add()
cam = s.camera = b.context.object
cam.data.type = "ORTHO"
W = int(sys.argv[2])
for i, (angle, elevation, span, aim, frame) in enumerate(
    [
        (0, 0, 1.26, 0.515625, 0),
        (18, 56, 1.92, 0.36, 0),
        (-23, 12, 2.04, 0.49, 0),
        (-23, 12, 2.04, 0.49, 30),
    ]
):
    s.frame_set(frame)
    ground.hide_render = s.render.film_transparent = i == 0
    s.render.resolution_x = W // 2 if i == 0 else W
    s.render.resolution_y = int(W * 0.592)
    a, e = map(math.radians, (angle, elevation))
    v = Vector((math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e)))
    cam.location = Vector((0, 0, aim)) + v * 4
    cam.rotation_euler = (-v).to_track_quat("-Z", "Y").to_euler()
    cam.data.ortho_scale = span
    s.render.filepath = os.path.abspath(f"wallup04_{i}.png")
    b.ops.render.render(write_still=True)
