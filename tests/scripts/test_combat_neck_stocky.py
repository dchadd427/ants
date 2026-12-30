"""Combat close-up regression checks (#402, #424)."""

from __future__ import annotations

import os
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("Combat sculpt tests need NumPy")

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
if REPO not in sys.path:
    sys.path.insert(0, REPO)
from tools.ant_models import combat_neck_stocky as cns

try:
    import scipy  # noqa: F401

    HAVE_SCIPY = True
except ImportError:  # pragma: no cover
    HAVE_SCIPY = False


def _box(cx, cy, cz, hx, hy, hz):
    v = np.array(
        [[cx + sx * hx, cy + sy * hy, cz + sz * hz] for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)],
        dtype=np.float32,
    )
    idx = np.array(
        [0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3],
        dtype=np.uint16,
    )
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
            acc["min"], acc["max"] = (
                np.atleast_1d(arr.min(axis=0)).astype(float).tolist(),
                np.atleast_1d(arr.max(axis=0)).astype(float).tolist(),
            )
        accessors.append(acc)
        return len(accessors) - 1

    meshes = []

    def mesh(v, idx, extra=True):
        attrs = {"POSITION": add(v, 5126, "VEC3", True)}
        if extra:
            attrs["COLOR_0"] = add(np.full((len(v), 4), 160, np.uint8), 5121, "VEC4")
            n = np.tile(np.array([[0.0, 0.0, 1.0]], dtype=np.float32), (len(v), 1))
            attrs["NORMAL"] = add(n, 5126, "VEC3")
            attrs["TANGENT"] = add(
                np.tile(np.array([[1.0, 0.0, 0.0, 1.0]], dtype=np.float32), (len(v), 1)), 5126, "VEC4"
            )
        meshes.append({"primitives": [{"attributes": attrs, "indices": add(idx, 5123, "SCALAR")}]})
        return len(meshes) - 1

    head = mesh(*_box(0.0, 0.0, 0.0, 0.20, 0.15, 0.20))
    collar = mesh(*_box(0.0, -0.05, 0.0, 0.05, 0.10, 0.05), extra=True)
    band = mesh(*_box(strap_x, 0.0, 0.0, 0.02, 0.05, 0.10))
    delt = mesh(*_box(0.45, 0.10, 0.0, 0.05, 0.05, 0.05))
    # Neck pivot yaw sweep (+-40 degrees about Y) as the only animated channel.
    half = np.radians(40.0) / 2.0
    keys = np.array(
        [[0, 0, 0, 1], [0, np.sin(half), 0, np.cos(half)], [0, -np.sin(half), 0, np.cos(half)]], dtype=np.float32
    )
    times = np.array([0.0, 0.5, 1.0], dtype=np.float32)
    t_acc, r_acc = add(times, 5126, "SCALAR", True), add(keys, 5126, "VEC4")
    nodes = [
        {"name": "Move_body", "children": [1, 5, 6, 8]},
        {"name": cns.SEAT_NAME, "translation": list(cns.SEAT_ORIGINAL), "children": [2]},
        {"name": cns.PIVOT_NAME, "translation": [0.0, 0.67, 0.17], "rotation": [0, 0, 0, 1], "children": [3, 4]},
        {"name": "Move_face", "translation": [0.0, 0.0, 0.0], "children": [7]},
        {"name": cns.COLLAR_NAME, "mesh": collar},
        {"name": cns.BANDOLIER_NAME, "translation": [0.0, 0.52, 0.0], "mesh": band},
        {"name": "Body_Deltoid_left", "translation": [0.0, 0.70, 0.17], "mesh": delt},
        {"name": cns.HEAD_NAME, "mesh": head},
    ]
    nodes.append({"name": cns.BODY, "mesh": mesh(*_box(0, 0.50, 0, 0.25, 0.13, 0.16))})
    scales = add(np.array([[1, 1, 1], [1, 0.003, 1], [1, 1, 1]], np.float32), 5126, "VEC3")
    channels = []
    for side in range(2):
        suffix = ".001" if side else ""

        def part(name, parent=3):
            i = len(nodes)
            nodes[parent]["children"].append(i)
            nodes.append({"name": name, "mesh": mesh(*_box(0, 0, 0, 0.01, 0.01, 0.01))})
            return i

        eye = part("Ivory" + suffix)
        channels.append({"sampler": 0, "target": {"node": eye, "path": "scale"}})
        part("Socket" + suffix)
        lid = part(f"Closing lid {side}")
        meshes[nodes[lid]["mesh"]]["primitives"].extend(meshes[mesh(*_box(0, 0, 0, 0.01, 0.01, 0.01))]["primitives"])
        look = len(nodes)
        nodes[3]["children"].append(look)
        nodes.append({"name": ("Move_lookR", "Move_lookL")[side], "children": []})
        for name in (
            "Iris" + suffix,
            "Pupil" + suffix,
            "glints.002" if side else "glints",
            "glints.003" if side else "glints.001",
        ):
            part(name, look)
    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": nodes,
        "meshes": meshes,
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(blobs)}],
        "animations": [
            {"name": "Blink", "samplers": [{"input": t_acc, "output": scales}], "channels": channels},
            {
                "name": "Idle",
                "samplers": [{"input": t_acc, "output": r_acc}],
                "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}],
            },
        ],
    }
    return cns._join(gltf, blobs)


def _parts(blob):
    gltf, binary, _ = cns._split(blob)
    names = [n["name"] for n in gltf["nodes"]]
    return gltf, binary, names


@unittest.skipUnless(HAVE_SCIPY, "scipy is required for convex hulls")
class CombatNeckStocky(unittest.TestCase):
    def check_nape(self, vertices, faces, bottom, top, min_width):
        # Slice triangles between the traps and occiput. A wide base alone
        # passed the old bounds check even when the neck ended in a point.
        triangles = vertices[faces.reshape(-1, 3)]
        a = triangles.reshape(-1, 3)
        b = np.roll(triangles, 1, axis=1).reshape(-1, 3)
        for y in np.linspace(bottom, top, 21):
            crossing = (a[:, 1] <= y) & (b[:, 1] > y)
            self.assertTrue(crossing.any(), f"Missing neck at {y:.3f}")
            start = a[crossing]
            delta = b[crossing] - start
            t = (y - start[:, 1]) / delta[:, 1]
            section = start + t[:, None] * delta
            self.assertGreaterEqual(np.ptp(section[:, 0]), min_width, f"Thin neck at {y:.3f}")
            self.assertGreaterEqual(np.ptp(section[:, 2]), 0.18, f"Flat neck at {y:.3f}")

    def test_rounded_nape(self):
        from tools.ant_models import ant_combat, studio_gear

        g, b, _ = _parts(_synthetic_glb(0.65))
        studio_gear._round_nape(g, b)
        self.check_nape(*cns._geometry(g, b, np.eye(4), cns.COLLAR_NAME), 0.73, 0.82, 0.32)
        for lod in ("lod0", "lod1", "web_ant"):
            with self.subTest(lod=lod):
                body = ant_combat.build_ant(lod=lod).get_node("body")
                neck = next(p for p in body if p.name == "neck_collar")
                self.check_nape(neck.positions, neck.indices, 0.63, 0.77, 0.24 if lod == "lod0" else 0.20)

    def check_sculpt(self, blob, expected_seat=cns.SEAT_STOCKY):
        g, b, names = _parts(blob)
        seat = g["nodes"][names.index(cns.SEAT_NAME)]
        self.assertEqual(seat["translation"], list(expected_seat))
        self.assertLess(seat["translation"][1], 0.005)
        i = names.index(cns.COLLAR_NAME)
        self.assertIn(i, g["nodes"][names.index("Move_body")]["children"])
        self.assertTrue(g["nodes"][i]["extras"][cns.MARKER])
        pos = cns._node_prim_views(g, b, i)[0]
        # Uniform latitude steps without an isolated spike.
        segments = 64 if expected_seat != cns.SEAT_STOCKY else 32
        ring = pos[1:-1].reshape(-1, segments, 3)
        self.assertGreater(np.ptp(pos[:, 0]), 0.34)
        self.assertLess(np.linalg.norm(np.diff(ring, n=2, axis=0), axis=2).max(), 0.009)
        for side, cx in enumerate(cns.EYES):
            suffix = ".001" if side else ""
            center = [cx, cns.EYE_Y, cns.EYE_Z]
            white = cns._node_prim_views(g, b, names.index("Ivory" + suffix))[0]
            np.testing.assert_allclose(np.linalg.norm(white - center, axis=1), 0.075, atol=1e-6)
            self.assertLess(white[:, 2].max(), 0.46)
            gaze = names.index(("Move_lookR", "Move_lookL")[side])
            np.testing.assert_allclose(g["nodes"][gaze]["translation"], center)
            lid = names.index(f"eyelid_combat_{side}")
            np.testing.assert_allclose(g["nodes"][lid]["translation"], center)
            for name, radius in (("Iris" + suffix, 0.077), ("Pupil" + suffix, 0.078), (names[lid], 0.084)):
                p = cns._node_prim_views(g, b, names.index(name))[0]
                np.testing.assert_allclose(np.linalg.norm(p, axis=1), radius, atol=1e-6)
            closed = False
            for clip in g["animations"]:
                for ch in clip["channels"]:
                    target = ch["target"]
                    if target["node"] not in (gaze, lid, names.index("Ivory" + suffix), *g["nodes"][gaze]["children"]):
                        continue
                    self.assertIn(target["node"], (gaze, lid))
                    self.assertEqual(target["path"], "rotation")
                    q = cns._view(g, b, clip["samplers"][ch["sampler"]]["output"])
                    np.testing.assert_allclose(np.linalg.norm(q, axis=1), 1, atol=1e-6)
                    if target["node"] == gaze:
                        self.assertGreater(q[:, 3].min(), 0.98)
                    elif clip["name"] == "Blink":
                        angle = 2 * np.arctan2(q[:, 0], q[:, 3])
                        self.assertAlmostEqual(angle[0], 0, places=4)
                        self.assertAlmostEqual(angle[-1], 0, places=4)
                        self.assertGreater(angle.max(), 1.3)
                        closed = True
            self.assertTrue(closed)
        for label, gap in cns.verify_glb(blob).items():
            self.assertGreaterEqual(gap, 0.004 - 1e-6, label)

    def test_patch_and_clearance(self):
        original = _synthetic_glb(0.24)
        after = cns.patch_glb(original)
        self.check_sculpt(after)
        self.assertEqual(cns.patch_glb(after), after)

    def test_reject_previous_patch_and_unknown_seat(self):
        g, b, names = _parts(_synthetic_glb(0.60))
        g["nodes"][names.index(cns.COLLAR_NAME)]["extras"] = {"stocky_neck_402": True}
        with self.assertRaises(ValueError):
            cns.patch_glb(cns._join(g, b))
        g["nodes"][names.index(cns.COLLAR_NAME)].pop("extras")
        g["nodes"][names.index(cns.SEAT_NAME)]["translation"] = [0, 0.5, 0]
        with self.assertRaises(ValueError):
            cns.patch_glb(cns._join(g, b))

    def test_triangle_crossing_with_all_corners_outside(self):
        planes = cns._hull(_box(0, 0, 0, 1, 1, 1)[0])
        tri = np.array([[-2, 0, 0], [2, 0, 0], [0, 2, 0]])
        gap, _ = cns._separation(tri, np.array([[0, 1, 2]]), planes)
        self.assertLess(gap[0], 0)

    def test_remote_gear_is_unchanged(self):
        before = _synthetic_glb(0.7)
        after = cns.patch_glb(before)

        def gear(blob):
            g, b, names = _parts(blob)
            return cns._node_prim_views(g, b, names.index(cns.BANDOLIER_NAME))[0]

        np.testing.assert_array_equal(gear(before), gear(after))

    @unittest.skipUnless(os.getenv("COMBAT_PACK_DIR"), "external studio pack")
    def test_playtest_pack(self):
        entries = cns.read_pack(Path(os.environ["COMBAT_PACK_DIR"]) / "ants_3d.pack")
        for lod in range(2):
            with self.subTest(lod=lod):
                blob = entries[f"ant_combat_lod{lod}.glb"]
                self.assertEqual(len(cns.validate_glb(blob)["animations"]), 19)
                from tools.ant_models.studio_gear import BRAWLER_SEAT
                self.check_sculpt(blob, BRAWLER_SEAT)
                g, b, _ = _parts(blob)
                self.check_nape(*cns._geometry(g, b, np.eye(4), cns.COLLAR_NAME), 0.73, 0.82, 0.32)


if __name__ == "__main__":
    unittest.main()
