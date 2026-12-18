import sys, json, struct, numpy as np
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "studio_batch8"))
import glb as g

raw = open(sys.argv[1], "rb").read()
n = struct.unpack_from("<I", raw, 12)[0]
j = g.j = json.loads(raw[20 : 20 + n])
g.b = bytearray(raw[28 + n :])
import bpy
from mathutils.bvhtree import BVHTree
from mathutils import Vector


def geo(i, k):
    p = g.prim(i)[k]
    return g.pos(p), g.arr(p["indices"]).reshape(-1, 3).tolist()


body, faces = geo(4, 0)


def signed(tree, x):
    q, n, _, d = tree.find_nearest(x)
    return -d if n.dot(x - q) < 0 else d


def tree(x, f):
    return BVHTree.FromPolygons(x.tolist(), f, all_triangles=True)
