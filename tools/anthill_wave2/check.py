import json
import struct
import sys
from pathlib import Path

import numpy as np
import trimesh as tr
from scipy.spatial.transform import Rotation


def edge(s):
    v = max(s.geometry.values(), key=lambda m: m.extents[0]).vertices
    return np.unique(v[(v[:, 1] == 0) & (np.linalg.norm(v, axis=1) > 0.2)], axis=0)


def check_motion(data, doc, ref):
    # The generator emits tightly packed float animation and position streams.
    start = 28 + struct.unpack_from("<I", data, 12)[0]

    def read(index):
        a = doc["accessors"][index]
        v = doc["bufferViews"][a["bufferView"]]
        assert a["componentType"] == 5126
        return np.frombuffer(
            data, "<f4", v["byteLength"] // 4, start + v["byteOffset"]
        ).reshape(a["count"], -1)

    clip = next(x for x in doc["animations"] if x["name"] == "Idle_Colony")
    tracks = {}
    for ch in clip["channels"]:
        sampler = clip["samplers"][ch["sampler"]]
        clock = read(sampler["input"]).ravel()
        assert clock[0] == 0 and clock[-1] == 12 and np.all(np.diff(clock) > 0)
        values = read(sampler["output"])
        target = ch["target"]
        if target["path"] == "weights":
            values = values.reshape(len(clock), 4)
        # Opposite quaternion signs encode the same orientation.
        if target["path"] == "rotation":
            assert np.isclose(abs(values[0] @ values[-1]), 1)
        else:
            assert np.array_equal(values[0], values[-1])
        tracks[target["node"], target["path"]] = values

    boxes = [[], []]
    upper = []
    lower = []

    def check_node(index, parent=None):
        node = doc["nodes"][index]
        pos = tracks[index, "translation"]
        rot = Rotation.from_quat(tracks[index, "rotation"]).as_matrix()
        matrix = (
            rot
            * tracks.get((index, "scale"), np.asarray([node.get("scale", [1] * 3)]))[
                :, None, :
            ]
        )
        if parent is not None:
            offset, base = parent
            pos = offset + np.einsum("ijk,ik->ij", base, pos)
            matrix = base @ matrix
        for prim in doc["meshes"][node["mesh"]]["primitives"]:
            points = read(prim["attributes"]["POSITION"])
            world = pos[:, None, :] + points @ matrix.transpose(0, 2, 1)
            boxes[int(node["name"][7:9]) > 4].append(
                np.stack([world.min(1), world.max(1)], 1)
            )
            if node["name"][7:9] in ("05", "06", "07", "08"):
                radius = np.hypot(
                    world[:, :, 0],
                    world[:, :, 2] + (0.027 if skin == "sandcastle" else 0),
                )
                upper.append((radius.min(), radius.max(), world[:, :, 1].min()))
            else:
                lower.append((abs(world[:, :, 0]).max(), world[:, :, 1].max()))
            assert (world >= ref.bounds[0]).all() and (world <= ref.bounds[1]).all(), (
                node["name"],
                world.min((0, 1)),
                world.max((0, 1)),
            )
            assert np.linalg.norm(world[:, :, [0, 2]], axis=2).max() <= 0.501539
        for child in node.get("children", []):
            check_node(child, (pos, matrix))

    workers = [
        i
        for i, n in enumerate(doc["nodes"])
        if n["name"].startswith("Worker_") and "children" in n
    ]
    assert len(workers) == 8
    for i in workers:
        assert len(doc["nodes"][i]["children"]) == 2
        assert np.ptp(tracks[i, "translation"], axis=0).max() > 0.04
        check_node(i)
    print(
        "Crown annulus and min height",
        np.min(upper, 0),
        np.max(upper, 0),
        "Entry lateral and vertical extent",
        np.max(lower, 0),
    )
    # Separate every articulated primitive from all decorative obstacles.
    # Ignore only the walking surfaces and worker instances themselves.
    from scipy.spatial import cKDTree

    for high, series in enumerate(boxes):
        bounds = np.concatenate(series)
        centers = bounds.mean(axis=1)
        half = (bounds[:, 1] - bounds[:, 0]) * 0.5
        tree = cKDTree(centers)
        for key, mesh in s.geometry.items():
            if key.startswith(("Worker", "LegTripod")) or key in (
                "Forest floor",
                "Main Entry Tunnel",
                "Crown",
            ):
                continue
            tri = mesh.triangles
            if high:
                # A supporting line gives a conservative radial lower bound
                # even for a rotated battlement or curved rim.
                xz = tri[:, :, [0, 2]] + [0, 0.027 if skin == "sandcastle" else 0]
                normal = xz.mean(1)
                normal /= np.maximum(
                    1e-12, np.linalg.norm(normal, axis=1, keepdims=True)
                )
                near = np.einsum("ijk,ik->ij", xz, normal).min(1)
                far = np.linalg.norm(xz, axis=2).max(1)
                tri = tri[(near <= np.max(upper, 0)[1]) & (far >= np.min(upper, 0)[0])]
            lo, hi = tri.min(1), tri.max(1)
            mask = ((hi >= bounds[:, 0].min(0)) & (lo <= bounds[:, 1].max(0))).all(1)
            lo, hi = lo[mask], hi[mask]
            center = (lo + hi) / 2
            rad = (hi - lo) / 2
            nearby = tree.query_ball_point(center, (rad + half.max(0)).max(1), p=np.inf)
            counts = np.array([len(v) for v in nearby], dtype=int)
            if not counts.sum():
                continue
            i = np.repeat(np.arange(len(counts)), counts)
            j = np.concatenate([v for v in nearby if v])
            overlap = ((hi[i] >= bounds[j, 0]) & (lo[i] <= bounds[j, 1])).all(1)
            assert not overlap.any(), (
                skin,
                high,
                key,
                overlap.sum(),
                centers[j[overlap]].mean(0),
            )
    materials = {m["name"]: m["pbrMetallicRoughness"] for m in doc["materials"]}
    assert "Team_Accent" in materials
    for key, rough in [("chitin_team", 0.22), ("chitin_gaster", 0.20)]:
        assert (
            materials[key]["metallicFactor"] == 0.1
            and materials[key]["roughnessFactor"] == rough
        )
    for i in workers[:4]:
        z = tracks[i, "translation"][:-1, 2]
        scale = tracks[i, "scale"][:-1, 0]
        assert z.min() < 0 and (scale[z < 0.021] == 0).all()
        # All inward-to-outward reversals take place while the entire worker is hidden.
        turns = (z < np.roll(z, 1)) & (z <= np.roll(z, -1))
        assert turns.sum() == 1 and (scale[turns] == 0).all()
    flag = next(i for i, n in enumerate(doc["nodes"]) if n["name"] == "Team_Accent")
    weights = tracks[flag, "weights"]
    prim = doc["meshes"][doc["nodes"][flag]["mesh"]]["primitives"][0]
    deltas = np.stack([read(t["POSITION"]) for t in prim["targets"]])
    assert len(deltas) == 4 and np.linalg.matrix_rank(weights) == 4
    shift = np.einsum("ij,jkl->ikl", weights, deltas)
    assert np.ptp(shift[:, :, 2], axis=0).max() > 0.01
    assert np.any(np.all(shift == 0, axis=(0, 2)))
    print(
        len(doc["animations"]),
        clip["name"],
        len(workers),
        "workers",
        len(clock),
        "keys",
    )


ref = tr.load(sys.argv[1])
rim = edge(ref)
ok = True
for skin in (
    sys.argv[3:] or "sodacan tennisball masonjar igloo pumpkin sandcastle".split()
):
    path = Path(sys.argv[2]) / ("hyper_hill_" + skin + ".glb")
    s = tr.load(path, process=False)
    v = s.to_geometry().vertices
    print(
        path.name,
        len(s.to_geometry().faces),
        s.bounds.tolist(),
        np.linalg.norm(v[:, [0, 2]], axis=1).max(),
    )
    data = path.read_bytes()
    d = json.loads(data[20 : 20 + struct.unpack_from("<I", data, 12)[0]])
    check_motion(data, d, ref)
    assert all(i["mimeType"] == "image/png" and "bufferView" in i for i in d["images"])
    assert all(
        {"normalTexture", "occlusionTexture"} <= set(m)
        and {"baseColorTexture", "metallicRoughnessTexture"}
        <= set(m["pbrMetallicRoughness"])
        for m in d["materials"]
        if m["name"] not in ("chitin_team", "Tarsi", "chitin_gaster", "Eyes")
    )
    assert {
        "Steal_Lock_Cover",
        "Team_Accent",
        "Main Entry Tunnel",
        "Steal Opening",
    } <= {n["name"] for n in d["nodes"]}
    assert np.array_equal(rim, edge(s)) and s.bounds[0, 1] == 0
    if (
        not np.allclose(s.bounds, ref.bounds, rtol=0, atol=1e-7)
        or np.linalg.norm(v[:, [0, 2]], axis=1).max()
        != np.linalg.norm(rim, axis=1).max()
    ):
        ok = False
    for k, m in s.geometry.items():
        m.merge_vertices(merge_tex=True, merge_norm=True, digits_vertex=9)
        if not m.is_volume or m.area_faces.min() < 1e-15:
            print(k, m.is_watertight, m.is_volume, m.area_faces.min(), m.bounds)
            ok = False
assert ok
