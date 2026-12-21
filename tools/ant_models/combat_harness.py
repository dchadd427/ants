"""Append the crossed back straps without repacking the original belt or its atlas."""

import json
import struct

import numpy as np

from .gltf_writer import parse_glb
from .sculpted_powerups import _read_accessor


def finish_harness(glb: bytes) -> bytes:
    g, original = parse_glb(glb)
    data = bytearray(original)
    orig = g["meshes"][0]["primitives"]

    def read(index):
        return _read_accessor(g, data, index).copy()

    # Match the belt's material slots for leather, webbing, stitching and brass.
    slots = {mat["name"]: i for i, mat in enumerate(g["materials"])}
    leather, webbing, thread, brass = [
        slots["combat_" + name]
        for name in ("leather_goggle", "webbing", "saddle_stitch", "brushed_brass")
    ]

    def unit(v):
        return v / np.linalg.norm(v)

    groups = {i: [] for i in (leather, webbing, thread, brass)}

    def face(m, pts, uv, normal):
        if np.dot(np.cross(pts[1] - pts[0], pts[2] - pts[0]), normal) < 0:
            pts = pts[::-1]
            uv = uv[::-1]
        N = unit(np.cross(pts[1] - pts[0], pts[2] - pts[0]))
        for i in [0, 1, 2, 0, 2, 3] if len(pts) == 4 else [0, 1, 2]:
            groups[m].append([*pts[i], *N, *uv[i]])

    # Two depths keep the crossing clear. Stagger buried caps by layer.
    for side in [-1, 1]:
        R = np.array([0.348, 0, side * 0.301])
        U = np.array([0, 1, 0])
        W = unit(np.cross(R, U))
        depth = 0.341 + side * 0.026

        def frame(t, R=R, U=U, depth=depth):
            a = np.pi * t
            C = R * np.cos(a) + U * (0.041 - depth * np.sin(a))
            N = unit(R * np.cos(a) / np.dot(R, R) - U * np.sin(a) / depth)
            return C, N

        for m, x, w, h, d in [
            (leather, 0, 0.149, 0, 0.033),
            (webbing, 0, 0.141, 0.016, 0.006),
            (thread, -0.064, 0.004, 0.019, 0.003),
            (thread, 0.064, 0.004, 0.019, 0.003),
        ]:
            cap_offset = U * {leather: 0.0008, webbing: 0.002, thread: 0.0016}[m]
            for k in range(64):
                c, n = frame(k / 64)
                e, end_normal = frame((k + 1) / 64)

                def ring(C, N, W=W, x=x, w=w, h=h, d=d):
                    return [
                        C + W * (x + u * w / 2) + N * (h + v * d / 2)
                        for u, v in [(-1, -1), (1, -1), (1, 1), (-1, 1)]
                    ]

                A = ring(c, n)
                B = ring(e, end_normal)
                if k == 0:
                    A = [q + cap_offset for q in A]
                if k == 63:
                    B = [q + cap_offset for q in B]
                for j, norm in enumerate([-n, W, n, -W]):
                    a = (j + 1) % 4
                    uv = [
                        (
                            0.5 * (m == leather) + 0.07 + 0.36 * u,
                            0.5 * (m != leather) + 0.04 + 0.42 * ((k % 32 + v) / 32),
                        )
                        for u, v in [(0, 0), (1, 0), (1, 1), (0, 1)]
                    ]
                    face(m, [A[j], A[a], B[a], B[j]], uv, norm)
                if k in (0, 63):
                    face(
                        m,
                        A if k == 0 else B,
                        [(0.54, 0.06), (0.94, 0.06), (0.94, 0.1), (0.54, 0.1)],
                        c - e if k == 0 else e - c,
                    )
        for t in [0.066, 0.934] + ([0.5] if side == 1 else []):
            c, n = frame(t)
            V = np.cross(n, W)
            for x in [-0.039, 0.039] if t != 0.5 else [0]:
                C = c + x * W

                def pt(i, r, z, C=C, n=n, W=W, V=V):
                    return (
                        C
                        + n * z
                        + r * (W * np.cos(i * np.pi / 8) + V * np.sin(i * np.pi / 8))
                    )

                def uv(q, C=C, W=W, V=V):
                    return (0.75 + 10 * np.dot(q - C, W), 0.75 + 10 * np.dot(q - C, V))

                for i in range(16):
                    for r, z, s, y in [
                        (0.012, 0.014, 0.012, 0.021),
                        (0.012, 0.021, 0.009, 0.025),
                        (0.009, 0.025, 0, 0.027),
                    ]:
                        pts = [pt(i, r, z), pt(i + 1, r, z), pt(i + 1, s, y)]
                        if s:
                            pts.append(pt(i, s, y))
                        # Unwrap vertical brass rims separately to avoid zero-area UVs.
                        coords = [uv(q) for q in pts]
                        if r == s:
                            coords = [
                                (0.63 + 0.24 * (i + u) / 16, 0.63 + 0.04 * v)
                                for u, v in [(0, 0), (1, 0), (1, 1), (0, 1)]
                            ]
                        face(brass, pts, coords, pts[0] - C)

    def acc(a, typ):
        i = len(g["accessors"])
        v = len(g["bufferViews"])
        data.extend(bytes(-len(data) % 4))
        g["bufferViews"].append(
            {
                "buffer": 0,
                "byteOffset": len(data),
                "byteLength": a.nbytes,
                "target": 34963 if typ == "SCALAR" else 34962,
            }
        )
        data.extend(a.tobytes())
        o = {
            "bufferView": v,
            "componentType": {"f": 5126, "B": 5121, "H": 5123}[a.dtype.char],
            "type": typ,
            "count": len(a),
        }
        if typ == "VEC3":
            o.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        if typ == "VEC4":
            o.update(normalized=True)
        g["accessors"].append(o)
        return i

    pr = []
    for m, rows in groups.items():
        a, idx = np.unique(np.array(rows, dtype="f"), axis=0, return_inverse=True)
        color = read(
            next(q for q in orig if q["material"] == m)["attributes"]["COLOR_0"]
        ).max(0)
        pr.append(
            {
                "material": m,
                "attributes": {
                    "POSITION": acc(a[:, :3], "VEC3"),
                    "NORMAL": acc(a[:, 3:6], "VEC3"),
                    "TEXCOORD_0": acc(a[:, 6:], "VEC2"),
                    "COLOR_0": acc(np.tile(color, (len(a), 1)), "VEC4"),
                },
                "indices": acc(idx.flatten().astype("H"), "SCALAR"),
            }
        )
    g["meshes"].append({"name": "Rear straps", "primitives": pr})
    g["nodes"].append({"name": "Rear straps", "mesh": len(g["meshes"]) - 1})
    g["nodes"][0]["children"].append(len(g["nodes"]) - 1)
    # At 62 degrees the rear webbing extends below the original tips.
    points = np.vstack(
        [read(prim["attributes"]["POSITION"]) for prim in orig + pr]
    ).astype(float)
    angle = np.deg2rad(62)
    bottom = (points[:, 1] * np.cos(angle) - points[:, 2] * np.sin(angle)).min()
    g["nodes"][0].update(
        rotation=[np.sin(angle / 2), 0, 0, np.cos(angle / 2)],
        translation=[0, 0.018 - bottom, -0.17],
    )
    g["buffers"][0]["byteLength"] = len(data)
    j = json.dumps(g, separators=(",", ":")).encode()
    j += b" " * (-len(j) % 4)
    return (
        struct.pack("<4sIII4s", b"glTF", 2, 28 + len(j) + len(data), len(j), b"JSON")
        + j
        + struct.pack("<I4s", len(data), b"BIN\0")
        + data
    )
