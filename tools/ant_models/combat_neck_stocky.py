#!/usr/bin/env python3
"""Resculpt both studio Combat Ant LODs from clean masters (#402, #424)."""

from __future__ import annotations

import argparse
import json
import shutil
import struct
import sys
from pathlib import Path

import numpy as np

try:
    from .build_game_pack import read_pack, refresh_ant_manifest, write_pack
    from .gltf_writer import validate_glb
except ImportError:  # pragma: no cover - script invocation
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from build_game_pack import read_pack, refresh_ant_manifest, write_pack  # type: ignore
    from gltf_writer import validate_glb  # type: ignore

SEAT_NAME = "Combat neck seat"
COLLAR_NAME = "Cervical collar"
MARKER = "combat_closeup_424"

# Original studio seat translation and the stocky target (meters, model space, +Y up, +Z forward).
SEAT_ORIGINAL = (0.0, 0.091, 0.012)
SEAT_STOCKY = (0.0, 0.001, 0.026)
_CT = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}
_NC = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def _split(blob: bytes) -> tuple[dict, bytearray, int]:
    if blob[:4] != b"glTF":
        raise ValueError("not a GLB")
    jlen = struct.unpack_from("<I", blob, 12)[0]
    gltf = json.loads(blob[20 : 20 + jlen])
    bin_hdr = 20 + jlen
    blen = struct.unpack_from("<I", blob, bin_hdr)[0]
    return gltf, bytearray(blob[bin_hdr + 8 : bin_hdr + 8 + blen]), blen


def _join(gltf: dict, binary: bytearray) -> bytes:
    js = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    binary = bytes(binary) + b"\x00" * (-len(binary) % 4)
    total = 12 + 8 + len(js) + 8 + len(binary)
    return (
        struct.pack("<4sII", b"glTF", 2, total)
        + struct.pack("<I4s", len(js), b"JSON")
        + js
        + struct.pack("<I4s", len(binary), b"BIN\x00")
        + binary
    )


def _view(gltf: dict, binary: bytearray, idx: int) -> np.ndarray:
    a = gltf["accessors"][idx]
    v = gltf["bufferViews"][a["bufferView"]]
    dt = np.dtype(_CT[a["componentType"]])
    nc = _NC[a["type"]]
    stride = v.get("byteStride") or dt.itemsize * nc
    if stride != dt.itemsize * nc:
        raise ValueError("interleaved collar attributes are not supported")
    off = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    return np.frombuffer(binary, dtype=dt, count=a["count"] * nc, offset=off).reshape(a["count"], nc)


BANDOLIER_NAME = "Body_gear_bandolier"
HEAD_NAME = "Combat continuous shell"
PIVOT_NAME = "Neck pivot"


def _local_matrix(nd: dict) -> np.ndarray:
    if "matrix" in nd:
        return np.asarray(nd["matrix"], dtype=np.float64).reshape(4, 4).T
    x, y, z, w = nd.get("rotation", (0.0, 0.0, 0.0, 1.0))
    m = np.eye(4)
    m[:3, :3] = _quat_matrix((x, y, z, w)) * np.asarray(nd.get("scale", (1.0, 1.0, 1.0)))
    m[:3, 3] = nd.get("translation", (0.0, 0.0, 0.0))
    return m


def _quat_matrix(q) -> np.ndarray:
    x, y, z, w = (float(c) for c in q)
    n = (x * x + y * y + z * z + w * w) ** 0.5 or 1.0
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array(
        [
            [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
        ]
    )


def _world_matrices(gltf: dict) -> dict[int, np.ndarray]:
    out: dict[int, np.ndarray] = {}

    def rec(i: int, parent: np.ndarray) -> None:
        out[i] = parent @ _local_matrix(gltf["nodes"][i])
        for c in gltf["nodes"][i].get("children", []):
            rec(c, out[i])

    for root in gltf["scenes"][gltf.get("scene", 0)]["nodes"]:
        rec(root, np.eye(4))
    return out


def _node_prim_views(gltf: dict, binary: bytearray, node_idx: int):
    return [
        _view(gltf, binary, p["attributes"]["POSITION"])
        for p in gltf["meshes"][gltf["nodes"][node_idx]["mesh"]]["primitives"]
    ]


def _apply(m: np.ndarray, pts: np.ndarray) -> np.ndarray:
    return pts @ m[:3, :3].T + m[:3, 3]


BODY = "Body_body"
EYES = (-0.1055, 0.1542)
EYE_Y = 0.8029
EYE_Z = 0.378
RADIUS = 0.075
MARGIN = 0.004


def _unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def _prims(g, name):
    node = next(n for n in g["nodes"] if n.get("name") == name)
    return g["meshes"][node["mesh"]]["primitives"]


def _surface(g, b, prim, center, radii, *, arc=np.pi, tilt=0.0, roll=0.0, segments=32, rings=16):
    """Latitude rings around +Z, with single poles. A partial arc makes a curved iris or pupil."""
    phi = np.arange(segments) * (2 * np.pi / segments)
    closed = arc == np.pi
    angles = np.linspace(0, arc, rings + 1)[1 : rings if closed else rings + 1]
    a, t = np.meshgrid(angles, phi, indexing="ij")
    xyz = np.stack((np.sin(a) * np.cos(t), np.sin(a) * np.sin(t), np.cos(a)), axis=-1)
    sphere = np.vstack(([0, 0, 1], xyz.reshape(-1, 3)))
    faces = []
    for j in range(segments):
        i, k = j + 1, (j + 1) % segments + 1
        faces.append((0, i, k))
        for _ in range(len(angles) - 1):
            faces.extend(((i, i + segments, k), (k, i + segments, k + segments)))
            i, k = i + segments, k + segments
        if closed:
            faces.append((i, len(sphere), k))
    if closed:
        sphere = np.vstack((sphere, [0, 0, -1]))
    rot = _quat_matrix((np.sin(tilt / 2), 0, 0, np.cos(tilt / 2)))
    rot = _quat_matrix((0, 0, np.sin(roll / 2), np.cos(roll / 2))) @ rot
    pos = (sphere * radii) @ rot.T + center
    normal = _unit(sphere / radii) @ rot.T
    tangent = _unit(np.cross([0, 1, 0], normal))
    tangent[np.linalg.norm(tangent, axis=1) < 0.99] = [1, 0, 0]
    uv = 0.5 + 0.5 * sphere[:, :2] / np.sin(min(arc, np.pi / 2))
    attrs = prim["attributes"]
    color = _view(g, b, attrs["COLOR_0"]).mean(0)
    data = {
        "POSITION": pos,
        "NORMAL": normal,
        "TEXCOORD_0": uv,
        "TANGENT": np.column_stack((tangent, np.ones(len(pos)))),
        "COLOR_0": np.tile(color, (len(pos), 1)),
    }
    # Reuse the studio material and accessor layout, replacing only the geometry streams.
    for key, idx in [*attrs.items(), ("indices", prim["indices"])]:
        acc = g["accessors"][idx]
        arr = np.asarray(np.ravel(faces) if key == "indices" else data[key], dtype=_CT[acc["componentType"]])
        b.extend(bytes(-len(b) % 4))
        g["bufferViews"][acc["bufferView"]].update(byteOffset=len(b), byteLength=arr.nbytes)
        acc.update(count=len(arr), byteOffset=0)
        if key == "POSITION":
            acc.update(min=arr.min(0).tolist(), max=arr.max(0).tolist())
        b.extend(arr.tobytes())
    g["buffers"][0]["byteLength"] = len(b)


def _deform(g, b, p, func):
    """Transport tangent frames with the local differential of the sculpt."""
    attrs = p["attributes"]
    pos = _view(g, b, attrs["POSITION"])
    x = pos.astype(float)
    pos[:] = func(x)
    g["accessors"][attrs["POSITION"]].update(min=pos.min(0).tolist(), max=pos.max(0).tolist())
    jac = np.stack([(func(x + d) - func(x - d)) / 0.0002 for d in np.eye(3) * 0.0001], axis=2)
    normal = _view(g, b, attrs["NORMAL"])
    normal[:] = _unit(np.einsum("nij,ni->nj", np.linalg.pinv(jac), normal))
    if "TANGENT" in attrs:
        tan = _view(g, b, attrs["TANGENT"])[:, :3]
        tan[:] = _unit(np.einsum("nij,nj->ni", jac, tan))


def _smooth(x):
    t = np.clip(x, 0, 1)
    return t * t * (3 - 2 * t)


def _sculpt(g, b, nodes):
    # Anchor the trapezius to the thorax. Only the skull turns on the pivot.
    collar = nodes.index(COLLAR_NAME)
    g["nodes"][nodes.index(PIVOT_NAME)]["children"].remove(collar)
    g["nodes"][nodes.index("Move_body")]["children"].append(collar)
    _surface(g, b, _prims(g, COLLAR_NAME)[0], [0.01, 0.688, 0.088], [0.183, 0.157, 0.217], tilt=-0.30)

    def shoulders(x):
        q = x.copy()
        q[:, 1] -= 0.078 * _smooth((x[:, 1] - 0.70) / 0.21)
        return q

    for p in _prims(g, BODY)[:2]:
        _deform(g, b, p, shoulders)

    def brow(x):
        q = x.copy()
        q[:, 1] -= 0.024 * _smooth((x[:, 1] - 0.914) / 0.064)
        for side, cx in zip((-1, 1), EYES):
            dx = side * (x[:, 0] - cx)
            dy = x[:, 1] - EYE_Y
            r = np.hypot(dx / 0.079, (dy - 0.23 * dx) / 0.057)
            # Recess the socket below a continuous sloping brow.
            q[:, 2] -= 0.026 * _smooth((1.35 - r) / 0.65) * _smooth((x[:, 2] - 0.29) / 0.12)
        return q

    for p in _prims(g, HEAD_NAME):
        _deform(g, b, p, brow)
    for i, cx in enumerate(EYES):
        suffix = ".001" if i else ""
        center = np.array([cx, EYE_Y, EYE_Z])
        _surface(g, b, _prims(g, "Ivory" + suffix)[0], center, RADIUS)
        _surface(g, b, _prims(g, "Socket" + suffix)[0], center, 0.081, arc=1.01, tilt=np.pi / 2)
        look = g["nodes"][nodes.index(("Move_lookR", "Move_lookL")[i])]
        look["translation"] = center.tolist()
        for name, lift, angle in (("Iris", 0.002, 0.53), ("Pupil", 0.003, 0.36)):
            _surface(g, b, _prims(g, name + suffix)[0], np.zeros(3), RADIUS + lift, arc=angle, rings=6)
        for j, (dx, dy, size) in enumerate(((-0.010, 0.014, 0.006), (0.009, 0.008, 0.003))):
            n = 2 * i + j
            glint = "glints" + (f".{n:03d}" if n else "")
            dz = np.sqrt((RADIUS + 0.003) ** 2 - dx * dx - dy * dy)
            _surface(g, b, _prims(g, glint)[0], [dx, dy, dz], size, segments=12, rings=6)
        # Use the renderer's local +X hinge for procedural blinks on top of gameplay poses.
        lid_name = f"Closing lid {i}"
        lid, crease = _prims(g, lid_name)
        roll = 0.34 if i else -0.34
        _surface(g, b, lid, [0, 0, 0], 0.084, arc=1.34, tilt=-1.46, roll=roll)
        _surface(g, b, crease, [0, 0.010, 0.083], [0.014, 0.001, 0.001], rings=6)
        upper = g["nodes"][nodes.index(lid_name)]
        upper.update(name=f"eyelid_combat_{i}", scale=[1, 1, 1], translation=center.tolist())
        _animate_eye(g, b, nodes, i, suffix, look)


def _animate_eye(g, b, names, side, suffix, look):
    """Use the original blink timing and gaze displacement to rotate concentric parts."""
    lid = names.index(f"Closing lid {side}")
    ivory = names.index("Ivory" + suffix)
    gaze = names.index(look["name"])
    driven = {lid, ivory, gaze, names.index("Socket" + suffix), *look["children"]}
    for clip in g["animations"]:
        keep = []
        for ch in clip["channels"]:
            node, path = ch["target"]["node"], ch["target"]["path"]
            if node not in driven:
                keep.append(ch)
                continue
            sampler = clip["samplers"][ch["sampler"]]
            keys = _view(g, b, sampler["output"]).astype(float)
            if node == ivory and path == "scale":
                target = lid
                # Idle receives independent per-ant blinks in the renderer.
                if clip["name"] == "Idle":
                    continue
                half = 0.66 * np.clip((1 - keys[:, 1]) / 0.997, 0, 1)
                q = np.column_stack((np.sin(half), np.zeros((len(keys), 2)), np.cos(half)))
            elif node == gaze and path == "translation":
                target = gaze
                # Shortest rotation taking +Z toward the original point of regard.
                q = _unit(
                    np.column_stack((-keys[:, 1], keys[:, 0], np.zeros(len(keys)), np.full(len(keys), 2 * RADIUS)))
                )
            else:
                continue
            data = np.asarray(q, dtype=np.float32).tobytes()
            b.extend(bytes(-len(b) % 4))
            g["bufferViews"].append({"buffer": 0, "byteOffset": len(b), "byteLength": len(data)})
            b.extend(data)
            g["buffers"][0]["byteLength"] = len(b)
            g["accessors"].append(
                {"bufferView": len(g["bufferViews"]) - 1, "componentType": 5126, "count": len(q), "type": "VEC4"}
            )
            clip["samplers"].append({"input": sampler["input"], "output": len(g["accessors"]) - 1})
            keep.append({"sampler": len(clip["samplers"]) - 1, "target": {"node": target, "path": "rotation"}})
        clip["channels"] = keep
        samplers = clip["samplers"]
        clip["samplers"] = [samplers[ch["sampler"]] for ch in keep]
        for index, channel in enumerate(keep):
            channel["sampler"] = index


def _hull(points):
    from scipy.spatial import ConvexHull

    return ConvexHull(points).equations


def _head_planes(g, b, names, world):
    """Bound all key poses and the circular arcs between keys in the common body frame."""
    from scipy.spatial import ConvexHull

    pivot = names.index(PIVOT_NAME)
    head = names.index(HEAD_NAME)
    node = g["nodes"][pivot]
    base = world[names.index(SEAT_NAME)].copy()
    base[:3, 3] = world[pivot][:3, 3]
    vertices = _apply(np.linalg.inv(world[pivot]) @ world[head], np.vstack(_node_prim_views(g, b, head)))
    vertices = vertices[ConvexHull(vertices).vertices] * node.get("scale", [1] * 3)
    keys = [node["rotation"]]
    sagitta = 0.0
    for anim in g["animations"]:
        for ch in anim["channels"]:
            i, path = ch["target"]["node"], ch["target"]["path"]
            if names[i] not in (
                PIVOT_NAME,
                "Move_face",
                HEAD_NAME,
                SEAT_NAME,
                BODY,
                COLLAR_NAME,
                BANDOLIER_NAME,
                "Move_gear_bandolier",
            ) and not names[i].startswith("Body_Deltoid"):
                continue
            sampler = anim["samplers"][ch["sampler"]]
            values = _view(g, b, sampler["output"]).astype(float)
            if i == pivot and path == "rotation":
                if sampler.get("interpolation", "LINEAR") != "LINEAR":
                    raise ValueError("Expected linear quaternion tracks")
                keys.extend(values)
                q = _unit(values)
                # Adjacent unit quaternion dot = cos(half the spatial rotation angle).
                sagitta = max(sagitta, 1 - abs((q[1:] * q[:-1]).sum(1)).min(initial=1.0))
            elif not np.allclose(values, g["nodes"][i][path], atol=1e-6, rtol=0):
                raise ValueError(f"Unexpected moving part {names[i]} {path}")
    rotations = np.array([_quat_matrix(q) for q in np.unique(keys, axis=0)])
    swept = (vertices @ rotations.transpose(0, 2, 1)).reshape(-1, 3)
    planes = _hull(_apply(base, swept))
    planes[:, 3] -= np.linalg.norm(vertices, axis=1).max() * sagitta + 0.00001
    # A subset of supporting planes is conservative and speeds up triangle tests.
    return planes[np.unique(planes[:, :3].round(1), axis=0, return_index=True)[1]]


def _clearances(g, b, names):
    world = _world_matrices(g)

    def mesh(name):
        i = names.index(name)
        return _apply(world[i], np.vstack(_node_prim_views(g, b, i)))

    head = _head_planes(g, b, names, world)
    shoulders = [mesh(n) for n in names if n.startswith("Body_Deltoid")]
    obstacles = {"head": head, "thorax": _hull(mesh(BODY)), "collar": _hull(mesh(COLLAR_NAME))}
    obstacles.update({f"shoulder{i}": _hull(v) for i, v in enumerate(shoulders)})
    return world[names.index(BANDOLIER_NAME)], obstacles


def _separation(verts, faces, planes):
    """Find one separating plane for all three corners, bounding the full triangle."""
    # Chunk the plane matrix to limit working memory.
    best = np.full(len(faces), -np.inf)
    normals = np.empty((len(faces), 3))
    for start in range(0, len(planes), 256):
        p = planes[start : start + 256]
        d = verts @ p[:, :3].T + p[:, 3]
        s = np.minimum(np.minimum(d[faces[:, 0]], d[faces[:, 1]]), d[faces[:, 2]])
        idx = s.argmax(1)
        gap = s[np.arange(len(s)), idx]
        update = gap > best
        best[update] = gap[update]
        normals[update] = p[idx[update], :3]
    return best, normals


def _geometry(g, b, matrix, name=BANDOLIER_NAME):
    parts, faces = [], []
    for p in _prims(g, name):
        faces.append(_view(g, b, p["indices"]).reshape(-1, 3).astype(int) + sum(map(len, parts)))
        parts.append(_view(g, b, p["attributes"]["POSITION"]))
    return _apply(matrix, np.vstack(parts)), np.vstack(faces)


def _shoulder_pouches(g, b, original):
    """Group disconnected flap, brass stud, seams and canvas by the nearest shoulder pocket."""
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components

    # Shoulder crown, front and rear pockets on each loop in studio rest space.
    anchors = np.array([[0.20, 0.845, 0], [0.18, 0.725, 0.10], [0.19, 0.79, -0.14]])
    anchors = np.vstack((anchors, anchors * [-1, 1, 1]))
    groups = [[] for _ in anchors]
    offset = 0
    for p in _prims(g, BANDOLIER_NAME):
        count = g["accessors"][p["attributes"]["POSITION"]]["count"]
        if g.get("materials") and g["materials"][p["material"]]["name"] != "cloth_felt":
            f = _view(g, b, p["indices"]).reshape(-1, 3)
            graph = coo_matrix((np.ones(2 * len(f)), (f[:, :2].ravel(), f[:, 1:].ravel())), shape=(count, count))
            n, labels = connected_components(graph, directed=False)
            for k in range(n):
                ids = np.flatnonzero(labels == k) + offset
                distance = np.linalg.norm(anchors - original[ids].mean(0), axis=1)
                if distance.min() < 0.074:
                    groups[distance.argmin()].extend(ids)
        offset += count
    return [np.array(group) for group in groups if group]


def _fit(g, b, names):
    matrix, obstacles = _clearances(g, b, names)
    original, faces = _geometry(g, b, matrix)
    v = original.copy()
    # Drape the shoulder loops over the lowered thorax before fitting individual contacts.
    shoulder = _smooth((original[:, 1] - 0.58) / 0.20)
    v[:, 0] += 0.025 * shoulder * np.tanh(original[:, 0] / 0.08)
    v[:, 1] -= 0.047 * shoulder
    v[:, 2] += 0.033 * shoulder * np.tanh(original[:, 2] / 0.075)
    pockets = _shoulder_pouches(g, b, original)
    for ids in pockets:
        center = original[ids].mean(0)
        lift = [0, 0.013, 0] if abs(center[2]) < 0.06 else [0, 0, np.sign(center[2]) * 0.023]
        v[ids] = original[ids] + (v[ids] - original[ids]).mean(0) + lift
    _resolve_contacts(g, b, matrix, obstacles, original, faces, v, pockets)


def _fit_contacts(matrix, obstacles, original, faces, v, pockets, margin):
    from scipy.spatial import cKDTree

    tree = cKDTree(original)
    # Spread contact offsets through adjacent leather, cloth and hardware as a single field.
    for _ in range(24):
        worst = 1.0
        for planes in obstacles.values():
            gap, normals = _separation(v, faces, planes)
            worst = min(worst, gap.min())
            if gap.min() >= margin:
                continue
            move = np.zeros_like(v)
            weights = np.zeros(len(v))
            for j in np.where(gap < margin)[0]:
                ids = faces[j]
                move[ids] += normals[j] * (margin + 0.001 - gap[j])
                weights[ids] += 1
            move /= np.maximum(1, weights[:, None])
            active = np.flatnonzero(weights)
            spread = tree.sparse_distance_matrix(cKDTree(original[active]), 0.046, output_type="coo_matrix")
            spread.data = (1 - spread.data / 0.046) ** 2
            smooth = spread @ move[active] / np.maximum(0.5, spread @ np.ones((len(active), 1)))
            delta = 0.75 * smooth + 0.25 * move
            for ids in pockets:
                # Translate the whole pocket by its deepest contact to keep the flap rigid.
                delta[ids] = move[ids[np.linalg.norm(move[ids], axis=1).argmax()]]
            v += delta

        if worst >= margin:
            break
    else:
        raise ValueError(f"Harness still intersects ({worst:.5f})")
    # Carry the original seam normals and woven tangent frames with each local patch.
    local = _apply(np.linalg.inv(matrix), v)
    before = _apply(np.linalg.inv(matrix), original)
    _, near = tree.query(original, k=min(12, len(original)))
    a = before[near] - before[:, None]
    z = local[near] - local[:, None]
    u, _, vt = np.linalg.svd(a.transpose(0, 2, 1) @ z + np.eye(3) * 1e-6)
    u[:, :, -1] *= np.linalg.det(u @ vt)[:, None]
    return local, u @ vt


def _resolve_contacts(g, b, matrix, obstacles, original, faces, v, pockets, *, margin=MARGIN,
                      seat_pockets=None):
    local, rotation = _fit_contacts(matrix, obstacles, original, faces, v, pockets, margin)
    if seat_pockets is not None:
        # A rigid translation preserves the fitted tangent frames. Validate
        # the final geometry against the same sweep after seating the bags.
        seat_pockets(v)
        for name, planes in obstacles.items():
            if _separation(v, faces, planes)[0].min() < margin:
                raise ValueError(f"Seated harness intersects {name}")
        local = _apply(np.linalg.inv(matrix), v)
    for p in _prims(g, BANDOLIER_NAME):
        idx = p["attributes"]["POSITION"]
        pos = _view(g, b, idx)
        for key in ("NORMAL", "TANGENT"):
            if key in p["attributes"]:
                frame = _view(g, b, p["attributes"][key])[:, :3]
                frame[:] = np.einsum("ni,nij->nj", frame, rotation[: len(pos)])
        rotation = rotation[len(pos) :]
        pos[:] = local[: len(pos)]
        local = local[len(pos) :]
        g["accessors"][idx].update(min=pos.min(0).tolist(), max=pos.max(0).tolist())


def verify_glb(blob: bytes) -> dict[str, float]:
    g, b, _ = _split(blob)
    names = [n["name"] for n in g["nodes"]]
    matrix, obstacles = _clearances(g, b, names)
    v, f = _geometry(g, b, matrix)
    out = {key: float(_separation(v, f, planes)[0].min()) for key, planes in obstacles.items()}
    head = obstacles["head"]
    world = _world_matrices(g)
    out["deltoids"] = min(
        float(_separation(*_geometry(g, b, world[i], n), head)[0].min())
        for i, n in enumerate(names)
        if n.startswith("Body_Deltoid")
    )
    return out


def patch_glb(blob: bytes) -> bytes:
    g, b, _ = _split(blob)
    names = [n["name"] for n in g["nodes"]]
    seat = g["nodes"][names.index(SEAT_NAME)]
    collar = g["nodes"][names.index(COLLAR_NAME)]
    extras = collar.setdefault("extras", {})
    if extras.get(MARKER):
        return blob
    if extras.get("stocky_neck_402") or not np.allclose(seat["translation"], SEAT_ORIGINAL):
        raise ValueError("Use the clean studio master, never the #402 patch")
    seat["translation"] = list(SEAT_STOCKY)
    _sculpt(g, b, names)
    _fit(g, b, names)
    extras[MARKER] = True
    return _join(g, b)


def repack(src_dir: Path, out_dir: Path) -> dict[str, dict]:
    """Patch both Combat GLBs of `src_dir/ants_3d.pack` and write a refreshed pack + manifest to `out_dir`."""
    if src_dir.resolve() == out_dir.resolve():
        raise ValueError("Use a separate output directory")
    out_dir.mkdir(parents=True, exist_ok=True)
    entries = read_pack(src_dir / "ants_3d.pack")
    manifest = json.loads((src_dir / "manifest_3d.json").read_bytes())
    for lod in ("lod0", "lod1"):
        key = f"ant_combat_{lod}.glb"
        entries[key] = patch_glb(entries[key])
    manifest["packs"]["ants_3d"] = write_pack(out_dir / "ants_3d.pack", entries)
    refresh_ant_manifest(manifest, entries)
    (out_dir / "manifest_3d.json").write_bytes((json.dumps(manifest, indent=2) + "\n").encode("utf-8"))
    for name in ("items_3d.pack", "terrain_3d.pack", "textures_3d.pack"):
        for filename in (name, name + ".gz"):
            shutil.copyfile(src_dir / filename, out_dir / filename)
    return manifest["ants"]["combat"]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--src-pack", type=Path, help="directory holding ants_3d.pack + manifest_3d.json")
    ap.add_argument("--glb", type=Path, help="single Combat GLB to patch")
    ap.add_argument("--out", type=Path)
    ap.add_argument("--verify", action="store_true", help="print strap/shoulder clearance from the head hull and exit")
    args = ap.parse_args(argv)
    if args.verify:
        blobs = (
            {args.glb.name: args.glb.read_bytes()}
            if args.glb
            else {k: v for k, v in read_pack(args.src_pack / "ants_3d.pack").items() if "combat" in k}
        )
        for name, blob in sorted(blobs.items()):
            print(name, json.dumps(verify_glb(blob)))
        return 0
    if args.out is None:
        ap.error("--out required")
    if args.glb:
        args.out.write_bytes(patch_glb(args.glb.read_bytes()))
        return 0
    if not args.src_pack:
        ap.error("--src-pack or --glb required")
    print(json.dumps(repack(args.src_pack, args.out), indent=2)[:600])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
