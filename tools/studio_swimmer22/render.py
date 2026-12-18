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
from mathutils import Matrix

s.render.fps = 60
b.ops.import_scene.gltf(filepath=os.path.abspath(sys.argv[3]))
tracks = []
for o in [*b.data.objects, *b.data.shape_keys]:
    if o.animation_data:
        ad = o.animation_data
        if not tracks:
            print(
                "tracks",
                [(t.name, t.strips[0].action.name) for t in ad.nla_tracks],
                flush=True,
            )
        tracks.append(ad)
        ad.action = None
        for tr in ad.nla_tracks:
            tr.mute = True
for o in b.data.shape_keys:
    for k in o.key_blocks[1:]:
        k.value = 0
s.frame_set(0)
s.view_settings.exposure = 0.65
s.render.film_transparent = True
for loc, w, h, e, col in [
    ((-0.44, -0.61, -0.11), 0.45, 0.65, 14, (1, 0.86, 0.72)),
    ((0.53, -0.4, 0.34), 0.18, 0.55, 8, (0.76, 0.92, 1)),
    ((-0.29, 0.35, 0.74), 0.75, 0.25, 18, (0.7, 0.85, 1)),
    ((0.35, 0.19, -0.44), 0.5, 0.26, 10, (0.85, 0.95, 1)),
]:
    b.ops.object.light_add(type="AREA", location=Vector(loc) + Vector((0, 0, 0.41)))
    l = b.context.object
    l.rotation_euler = (-Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    l.data.shape = "RECTANGLE"
    l.data.size = w
    l.data.size_y = h
    l.data.energy = e
    l.data.color = col
b.ops.object.camera_add()
c = b.context.object
s.camera = c
c.data.type = "ORTHO"
for i, (az, alt, center, span) in enumerate(
    [
        (0, -19, (0.005, -0.074, 0.399), 0.268),
        (-33, -25, (0.005, -0.10, 0.401), 0.216),
        (-97, -9, (0.005, 0.074, 0.466), 0.544),
        (5, -33, (0.005, -0.062, 0.399), 0.305),
    ]
):
    b.data.objects["Body_shovel"].hide_render = i in (1, 2)
    if i == 3:
        for ad in tracks:
            for tr in ad.nla_tracks:
                if tr.name == "Walk":
                    ad.action = tr.strips[0].action
                    ad.action_slot = tr.strips[0].action_slot
        s.frame_set(12)
        print(
            "Walk",
            sum(ad.action is not None for ad in tracks),
            b.data.objects["Body_body"].matrix_world,
            flush=True,
        )
    R = Matrix.Rotation(math.radians(az), 3, "Z") @ Matrix.Rotation(
        math.radians(90 - alt), 3, "X"
    )
    c.rotation_euler = R.to_euler()
    c.location = Vector(center) + R @ Vector((0, 0, 3))
    c.data.ortho_scale = span
    s.render.filepath = os.path.abspath("swimmer22/view%d.png" % i)
    b.ops.render.render(write_still=True)
