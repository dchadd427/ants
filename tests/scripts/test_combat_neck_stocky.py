"""Combat Ant stocky-neck GLB patch (Issue #402): seat drop, collar thickening, strap relief, idempotence."""
from __future__ import annotations

import json
import os
import struct
import sys
import unittest

import numpy as np

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)
from tools.ant_models import combat_neck_stocky as cns  # noqa: E402

try:
    import scipy  # noqa: F401
    HAVE_SCIPY = True
except ImportError:  # pragma: no cover
    HAVE_SCIPY = False


def _box(cx, cy, cz, hx, hy, hz):
    v = np.array([[cx + sx * hx, cy + sy * hy, cz + sz * hz] for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)], dtype=np.float32)
    idx = np.array([0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3], dtype=np.uint16)
    return v, idx


def _synthetic_glb(strap_x: float) -> bytes:
    """Minimal Combat-like rig: stance > seat > pivot > (face > head, collar); stance > bandolier, deltoid."""
    blobs, views, accessors = bytearray(), [], []

    def add(arr, ctype, atype, with_bounds=False):
        data = np.ascontiguousarray(arr).tobytes()
        off = len(blobs)
        blobs.extend(data + b"\x00" * (-len(data) % 4))
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(data)})
        acc = {"bufferView": len(views) - 1, "componentType": ctype, "count": len(arr), "type": atype}
        if with_bounds:
            acc["min"], acc["max"] = np.atleast_1d(arr.min(axis=0)).astype(float).tolist(), np.atleast_1d(arr.max(axis=0)).astype(float).tolist()
        accessors.append(acc)
        return len(accessors) - 1

    meshes = []

    def mesh(v, idx, extra=False):
        attrs = {"POSITION": add(v, 5126, "VEC3", True)}
        if extra:
            n = np.tile(np.array([[0.0, 0.0, 1.0]], dtype=np.float32), (len(v), 1))
            attrs["NORMAL"] = add(n, 5126, "VEC3")
            attrs["TANGENT"] = add(np.tile(np.array([[1.0, 0.0, 0.0, 1.0]], dtype=np.float32), (len(v), 1)), 5126, "VEC4")
        meshes.append({"primitives": [{"attributes": attrs, "indices": add(idx, 5123, "SCALAR")}]})
        return len(meshes) - 1

    head = mesh(*_box(0.0, 0.0, 0.0, 0.20, 0.15, 0.20))
    collar = mesh(*_box(0.0, -0.05, 0.0, 0.05, 0.10, 0.05), extra=True)
    band = mesh(*_box(strap_x, 0.0, 0.0, 0.02, 0.05, 0.10))
    delt = mesh(*_box(0.45, 0.10, 0.0, 0.05, 0.05, 0.05))
    # Neck pivot yaw sweep (+-40 degrees about Y) as the only animated channel.
    half = np.radians(40.0) / 2.0
    keys = np.array([[0, 0, 0, 1], [0, np.sin(half), 0, np.cos(half)], [0, -np.sin(half), 0, np.cos(half)]], dtype=np.float32)
    times = np.array([0.0, 0.5, 1.0], dtype=np.float32)
    t_acc, r_acc = add(times, 5126, "SCALAR", True), add(keys, 5126, "VEC4")
    nodes = [
        {"name": "stance", "children": [1, 5, 6]},
        {"name": cns.SEAT_NAME, "translation": list(cns.SEAT_ORIGINAL), "children": [2]},
        {"name": cns.PIVOT_NAME, "translation": [0.0, 0.67, 0.17], "children": [3, 4]},
        {"name": "Move_face", "translation": [0.0, 0.0, 0.0], "children": [7]},
        {"name": cns.COLLAR_NAME, "mesh": collar},
        {"name": cns.BANDOLIER_NAME, "translation": [0.0, 0.70, 0.17], "mesh": band},
        {"name": "Body_Deltoid_left", "translation": [0.0, 0.70, 0.17], "mesh": delt},
        {"name": cns.HEAD_NAME, "mesh": head},
    ]
    gltf = {
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": nodes, "meshes": meshes,
        "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(blobs)}],
        "animations": [{"name": "Idle", "samplers": [{"input": t_acc, "output": r_acc}],
                        "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}]}],
    }
    return cns._join(gltf, blobs)


def _parts(blob):
    gltf, binary, _ = cns._split(blob)
    names = [n["name"] for n in gltf["nodes"]]
    return gltf, binary, names


class CombatNeckStocky(unittest.TestCase):
    def test_seat_drop_collar_thickening_and_marker(self):
        before = _synthetic_glb(strap_x=0.60)
        after = cns.patch_glb(before)
        g0, b0, names = _parts(before)
        g1, b1, _ = _parts(after)
        seat0, seat1 = (g["nodes"][names.index(cns.SEAT_NAME)]["translation"] for g in (g0, g1))
        self.assertEqual(seat0, list(cns.SEAT_ORIGINAL))
        self.assertEqual(seat1, list(cns.SEAT_STOCKY))
        self.assertLess(seat1[1], seat0[1])
        collar_i = names.index(cns.COLLAR_NAME)
        p0 = cns._node_prim_views(g0, b0, collar_i)[0].astype(float)
        p1 = cns._node_prim_views(g1, b1, collar_i)[0].astype(float)
        self.assertEqual(p0.shape, p1.shape)
        # Width scales exactly; height also carries no shear. (Depth additionally carries the lower-end shear.)
        for axis in (0, 1):
            self.assertAlmostEqual(np.ptp(p1[:, axis]) / np.ptp(p0[:, axis]), cns.COLLAR_SCALE[axis], delta=0.02)
        self.assertLess(p1[:, 2].min(), p0[:, 2].min())
        self.assertGreater(np.ptp(p1[:, 0]), np.ptp(p0[:, 0]) * 1.9)
        self.assertTrue(g1["nodes"][collar_i]["extras"][cns.MARKER])
        # Indices, normals stay unit length, tangents stay unit length: no tearing or NaNs.
        attrs = g1["meshes"][g1["nodes"][collar_i]["mesh"]]["primitives"][0]["attributes"]
        for key in ("NORMAL",):
            self.assertTrue(np.allclose(np.linalg.norm(cns._view(g1, b1, attrs[key]), axis=1), 1.0, atol=1e-4))
        self.assertTrue(np.allclose(np.linalg.norm(cns._view(g1, b1, attrs["TANGENT"])[:, :3], axis=1), 1.0, atol=1e-4))
        self.assertTrue(np.isfinite(p1).all())
        # Collar POSITION accessor bounds follow the new vertices.
        acc = g1["accessors"][attrs["POSITION"]]
        self.assertTrue(np.allclose(acc["min"], p1.min(axis=0), atol=1e-6))

    def test_patch_is_idempotent_and_rejects_unknown_rigs(self):
        once = cns.patch_glb(_synthetic_glb(strap_x=0.60))
        self.assertEqual(cns.patch_glb(once), once)
        gltf, binary, names = _parts(_synthetic_glb(strap_x=0.60))
        gltf["nodes"][names.index(cns.SEAT_NAME)]["translation"] = [0.0, 0.5, 0.0]
        with self.assertRaises(ValueError):
            cns.patch_glb(cns._join(gltf, binary))

    @unittest.skipUnless(HAVE_SCIPY, "scipy is a tool-time dependency of the strap relief")
    def test_straps_are_eased_out_of_the_swept_head(self):
        # A strap hugging the head side stays clear before the drop only if it starts outside the swept hull.
        before = _synthetic_glb(strap_x=0.20)
        after = cns.patch_glb(before)
        self.assertLess(cns.verify_glb(before)["bandolier"], cns.RELIEF_MARGIN)
        clear = cns.verify_glb(after)
        self.assertGreaterEqual(clear["bandolier"], cns.RELIEF_MARGIN - 1e-3)
        self.assertGreater(clear["deltoids"], 0.0)
        gltf, binary, names = _parts(after)
        self.assertGreater(gltf["nodes"][names.index(cns.COLLAR_NAME)]["extras"]["strap_relief_m"], 0.0)

    @unittest.skipUnless(HAVE_SCIPY, "scipy is a tool-time dependency of the strap relief")
    def test_far_straps_are_untouched(self):
        before = _synthetic_glb(strap_x=0.60)
        after = cns.patch_glb(before)
        g0, b0, names = _parts(before)
        g1, b1, _ = _parts(after)
        i = names.index(cns.BANDOLIER_NAME)
        self.assertTrue(np.array_equal(cns._node_prim_views(g0, b0, i)[0], cns._node_prim_views(g1, b1, i)[0]))


if __name__ == "__main__":
    unittest.main()
