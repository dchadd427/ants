import os

import bpy
import numpy as np
from mathutils.bvhtree import BVHTree

bpy.ops.wm.read_factory_settings(use_empty=True)
s = bpy.context.scene
s.render.fps = 60
for i in [1, 2, 3]:
    s.frame_set(0)
    bpy.ops.import_scene.gltf(
        filepath=os.path.abspath(
            "sculpt/actions/p91/native/exports/hyper_jelo_s%d.glb" % i
        )
    )
    o = bpy.context.object
    faces = [
        [p.vertices[:] for p in o.data.polygons if p.material_index == m]
        for m in (0, 1)
    ]

    def points(t):
        s.frame_set(t)
        mesh = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
        v = np.empty(len(mesh.vertices) * 3, "f")
        mesh.vertices.foreach_get("co", v)
        return v.reshape(-1, 3)

    rest = points(0)
    left = np.linalg.pinv(rest.astype(float))
    errors = []
    volumes = []
    heights = []
    for frame in range(181):
        v = points(frame)
        transform = left @ v
        volumes.append(np.linalg.det(transform))
        errors.append(abs(rest @ transform - v).max())
        heights.append(v[:, 2].max())
        assert abs(v[:, 2].min()) < 1e-7
        if faces[1]:
            a, b = [BVHTree.FromPolygons(v, f, all_triangles=True) for f in faces]
            assert not a.overlap(b), (i, frame)
            if not frame:
                # Every fruit vertex is on the inward side of its nearest shell triangle.
                for idx in set(np.array(faces[1]).ravel()):
                    hit, n, _, dist = a.find_nearest(v[idx])
                    assert np.dot(v[idx] - np.array(hit), n) < 0, (i, idx, dist)
    assert np.max(abs(v - rest)) < 1e-6 and max(errors) < 1e-6
    assert np.argmin(heights) % 60 == 18
    assert min(volumes) > 0.9999 and max(volumes) < 1.0001
    print(
        "stage",
        i,
        "peak",
        np.argmin(heights),
        "residual",
        max(errors),
        "det",
        min(volumes),
        max(volumes),
        flush=True,
    )
    bpy.data.objects.remove(o, do_unlink=True)
