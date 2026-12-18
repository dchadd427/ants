import glob
import io
import json
import os
import struct
from collections import defaultdict
from pathlib import Path

import numpy as np
from numpy import cos, exp, pi, sin
from PIL import Image
from scipy.interpolate import PchipInterpolator as spline
from scipy.ndimage import gaussian_filter

rng = np.random.default_rng(314)
U = rng.uniform


def plate(n):
    return Image.open(
        glob.glob(os.environ["PLATES"] + "/" + n + "*reference*jpg")[0]
    ).convert("RGB")


def unit(x):
    return x / np.maximum(1e-10, np.linalg.norm(x, axis=-1, keepdims=True))


def init(name):
    global j, data, target, parts
    parts = defaultdict(list)
    target = "hyper_" + name + ".glb"
    j = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"primitives": []}],
        "buffers": [{}],
        "bufferViews": [],
        "accessors": [],
        "materials": [],
        "images": [],
        "textures": [],
    }
    data = bytearray()


def view(b):
    data.extend(bytes(-len(data) % 4))
    j["bufferViews"].append(
        {"buffer": 0, "byteOffset": len(data), "byteLength": len(b)}
    )
    data.extend(b)
    return len(j["bufferViews"]) - 1


def arr(i):
    a = j["accessors"][i]
    v = j["bufferViews"][a["bufferView"]]
    return np.frombuffer(
        data,
        {5126: "f", 5123: "H", 5125: "I", 5121: "B"}[a["componentType"]],
        a["count"] * {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]],
        v.get("byteOffset", 0) + a.get("byteOffset", 0),
    ).reshape(a["count"], -1)


def acc(a):
    a = np.asarray(a)
    idx = a.ndim == 1
    j["accessors"].append(
        {
            "bufferView": view(a.astype("I" if idx else "f").tobytes()),
            "type": "SCALAR" if idx else "VEC" + str(a.shape[1]),
            "componentType": 5125 if idx else 5126,
            "count": len(a),
        }
    )
    return len(j["accessors"]) - 1


def tex(im):
    f = io.BytesIO()
    im.save(f, "PNG")
    j["images"].append({"bufferView": view(f.getvalue()), "mimeType": "image/png"})
    j["textures"].append({"source": len(j["images"]) - 1})
    return {"index": len(j["textures"]) - 1}


def mat(name, col, r=0.5, im=None):
    p = {"baseColorFactor": [*col, 1], "metallicFactor": 0, "roughnessFactor": r}
    if im is not None:
        p["baseColorTexture"] = tex(im)
    j["materials"].append(
        {"name": name, "pbrMetallicRoughness": p, "doubleSided": True}
    )
    return len(j["materials"]) - 1


def add(m, v, f, n, uv=None, col=None):
    parts[m].append(
        (
            v.reshape(-1, 3),
            np.asarray(f).reshape(-1),
            unit(n.reshape(-1, 3)),
            None if uv is None else uv.reshape(-1, 2),
            None if col is None else col.reshape(-1, 3),
        )
    )


def pack():
    for m, group in parts.items():
        v, f, n, u, c = zip(*group)
        at = {"POSITION": acc(np.vstack(v)), "NORMAL": acc(np.vstack(n))}
        if u[0] is not None:
            at["TEXCOORD_0"] = acc(np.vstack(u))
        if "normalTexture" in j["materials"][m]:
            tangents = []
            for pos, indices, N, st, _ in group:
                tri = indices.reshape(-1, 3)
                a, b, third = pos[tri].transpose(1, 0, 2)
                o, r, t = st[tri].transpose(1, 0, 2)
                r = r - o
                t = t - o
                sg = np.sign(r[:, 0] * t[:, 1] - t[:, 0] * r[:, 1])[:, None]
                T = np.zeros_like(N)
                B = np.zeros_like(N)
                for col in tri.T:
                    np.add.at(
                        T,
                        col,
                        unit(((b - a) * t[:, 1:2] - (third - a) * r[:, 1:2]) * sg),
                    )
                    np.add.at(
                        B, col, unit(((third - a) * r[:, :1] - (b - a) * t[:, :1]) * sg)
                    )
                T = unit(T - N * (N * T).sum(1)[:, None])
                bad = np.linalg.norm(T, axis=1) < 0.99
                T[bad] = unit(
                    np.cross(N[bad], np.eye(3)[np.argmin(abs(N[bad]), axis=1)])
                )
                tangents.append(
                    np.c_[T, np.where((np.cross(N, T) * B).sum(1) < 0, -1, 1)]
                )
            at["TANGENT"] = acc(np.vstack(tangents))
        if c[0] is not None:
            at["COLOR_0"] = acc(np.vstack(c))
        j["meshes"][0]["primitives"].append(
            {
                "material": int(m),
                "attributes": at,
                "indices": acc(
                    np.concatenate(
                        [a + i for a, i in zip(f, np.cumsum([0] + list(map(len, v))))]
                    )
                ),
            }
        )


def save():
    global data
    # Repack only live buffer views after changing embedded maps and geometry.
    old = data
    data = bytearray()
    refs = [(p, "indices") for mesh in j["meshes"] for p in mesh["primitives"]]
    refs.extend(
        (p["attributes"], k)
        for mesh in j["meshes"]
        for p in mesh["primitives"]
        for k in p["attributes"]
    )
    used = sorted({d[k] for d, k in refs})
    j["accessors"] = [j["accessors"][i] for i in used]
    for d, k in refs:
        d[k] = used.index(d[k])
    views = j["bufferViews"]
    j["bufferViews"] = []
    for a in j["accessors"] + j["images"]:
        v = views[a["bufferView"]]
        start = v.get("byteOffset", 0)
        a["bufferView"] = view(old[start : start + v["byteLength"]])
        if "target" in v:
            j["bufferViews"][-1]["target"] = v["target"]

    for mesh in j["meshes"]:
        for p in mesh["primitives"]:
            for i in p["attributes"].values():
                a = j["accessors"][i]
                if "min" in a or i == p["attributes"]["POSITION"]:
                    a.update(min=arr(i).min(0).tolist(), max=arr(i).max(0).tolist())
    data.extend(bytes(-len(data) % 4))
    j["buffers"][0]["byteLength"] = len(data)
    t = json.dumps(j, separators=(",", ":")).encode()
    t += b" " * (-len(t) % 4)
    (Path(os.environ["OUT"]) / target).write_bytes(
        struct.pack("<4s4I", b"glTF", 2, 28 + len(t) + len(data), len(t), 0x4E4F534A)
        + t
        + struct.pack("<II", len(data), 0x004E4942)
        + data
    )


def grid(m, V, uv=None, col=None, flip=False):
    h, w, _ = V.shape
    i = np.arange(h * w).reshape(h, w)[:-1, :-1].flatten()
    f = i[:, None] + [0, 1, w, w, 1, w + 1]
    n = np.cross(np.gradient(V, axis=1), np.gradient(V, axis=0))
    if flip:
        f = f[:, ::-1]
        n = -n
    if uv is None:
        uv = xyz(np.linspace(0, 1, w), np.linspace(0, 1, h)[:, None])
    add(m, V, f, n, uv, col)


def xyz(*a):
    return np.stack(np.broadcast_arrays(*a), -1)


def tube(m, p, r, k=7):
    p = np.array(p)
    D = unit(np.gradient(p, axis=0))
    v = np.eye(3)[np.argmin(abs(D[0]))]
    A = []
    for d in D:
        v = v - d * (d @ v)
        v /= max(np.linalg.norm(v), 1e-8)
        A.append(v)
    t = np.linspace(0, 2 * pi, k + 1)[:, None]
    N = np.array(A)[:, None] * cos(t) + np.cross(D, A)[:, None] * sin(t)
    V = p[:, None] + N * np.broadcast_to(r, (len(p),))[:, None, None]
    grid(m, V)


def finish(size=None):
    V = np.vstack([o[0] for g in parts.values() for o in g])
    low = V.min(0)
    high = V.max(0)
    center = (low + high) / 2
    center[1] = low[1]
    s = np.array(size) / (high - low) if size else 0.001
    for g in parts.values():
        for v, f, n, u, c in g:
            v[:] = (v - center) * s
            n[:] = unit(n / s)
    pack()
    save()


def bust():
    init("elvished")
    photo = plate("elvished")
    skin = mat("Painted vinyl", [1, 0.96, 0.91], 0.54, photo)
    black = mat("Pomade", [0.008, 0.006, 0.0055], 0.555)
    strand = gaussian_filter(rng.normal(size=(512, 512)), (15, 1.1), mode="wrap")
    strand /= strand.std()
    normal = unit(
        xyz(-0.19 * np.gradient(strand, axis=1), 0.1 * np.gradient(strand, axis=0), 1)
    )
    j["materials"][black]["normalTexture"] = tex(
        Image.fromarray(np.uint8(127.5 + 127.5 * normal))
    )
    white = mat("Ivory glaze", [0.9, 0.865, 0.78], 0.37)

    def curve(xs, ys, y):
        return spline(xs, ys)(np.clip(y, xs[0], xs[-1]))

    # Small abrasions in the painted finish
    gloss = rng.normal(191, 6, (photo.height, photo.width))
    for _ in range(215):
        i, k = rng.integers(118, 538), rng.integers(120, 350)
        gloss[i : i + 1, k : k + rng.integers(1, 9)] = 244
    j["materials"][skin]["pbrMetallicRoughness"].update(
        roughnessFactor=0.71,
        metallicRoughnessTexture=tex(
            Image.fromarray(xyz(gloss * 0 + 255, gloss, gloss * 0).astype("uint8"))
        ),
    )

    # Measurements in frontal plate pixels, positive depth towards viewer
    def shape(y):
        w = curve(
            [119, 194, 267, 331, 389, 431, 474, 497, 529, 545, 554],
            [2, 96, 120, 123, 121, 116, 109, 97, 62, 35, 1],
            y,
        )
        z = curve(
            [119, 220, 316, 402, 474, 518, 536, 548, 554],
            [5, 119, 141, 146, 147, 155, 151, 140, 117],
            y,
        )
        back = curve(
            [119, 206, 297, 389, 470, 510, 542, 554],
            [-7, -131, -163, -140, -54, 22, 76, 115],
            y,
        )
        return w, z, back

    def depth(x, y):
        X = abs(x)

        def G(a, b, u, v):
            return exp(-(((X - a) / u) ** 2) - ((y - b) / v) ** 2)

        return (
            26 * G(0, 382, 24, 62)
            + 22 * G(0, 402, 29, 26)
            + 12 * G(25, 416, 14, 12)
            - 4 * G(19, 423, 8, 6)
            - 13 * G(58, 343, 42, 24)
            + 8 * G(58, 344, 22, 10)
            + 9 * G(61, 314, 44, 12)
            + 12 * G(73, 387, 32, 25)
            - 5 * G(83, 440, 21, 33)
            + 8 * G(0, 452, 53, 34)
            + 5 * G(0, 459 - x * 0.045, 39, 6)
            + 7 * G(0, 472 - x * 0.045, 34, 8)
            - 5 * G(0, 465 - x * 0.045, 43, 3)
            - 6 * G(0, 491, 32, 8)
            + 6 * G(0, 518, 30, 18)
        )

    def uv(x, y):
        return xyz((235 + x) / photo.width, y / photo.height)

    # Bake a portrait atlas so the front never projects across the temples.
    from scipy.ndimage import map_coordinates

    def face(a, y):
        w, z, b = shape(y)
        x = w * sin(a)
        c = cos(a)
        Z = (z + b) / 2 + (z - b) / 2 * c + np.maximum(c, 0) ** 2 * depth(x, y)
        return xyz(x, y, Z)

    def sample(x, y):
        return np.stack(
            [
                map_coordinates(ch, [y, x], order=1, mode="nearest")
                for ch in np.asarray(photo, float).transpose(2, 0, 1)
            ],
            2,
        )

    V = face(np.linspace(-pi, pi, 2048), np.linspace(119, 554, 896)[:, None])
    x, y, z = V.transpose(2, 0, 1)
    # Use the side cheek and jaw paint beyond the outside of each eye.
    front = sample(235 + x, y)
    # Remove the printed curl under the separate sculpted forelock.
    patch = (
        np.clip((y - 209) / 12, 0, 1)
        * np.clip((292 - y) / 14, 0, 1)
        * np.clip((41 - abs(x - 40)) / 9, 0, 1)
    )
    front += patch[:, :, None] * (sample(235 - abs(x), y) - front)
    side = sample(
        870 + 151 - 36 * np.tanh((z - 94) / 68), 80 + 324 + 63 * np.tanh((y - 407) / 90)
    )
    blend = np.clip((abs(np.linspace(-pi, pi, 2048)) - 0.77) / 0.54, 0, 1)[
        None, :, None
    ]
    blend = blend * blend * (3 - 2 * blend)
    atlas = Image.fromarray(((1 - blend) * front + blend * side).astype("uint8"))
    portrait = mat("Portrait", [1, 0.96, 0.91], 0.62, atlas)
    a = np.linspace(-pi, pi, 145)
    y = np.linspace(119, 554, 129)[:, None]
    grid(portrait, face(a, y), xyz((a + pi) / 2 / pi, (y - 119) / 435))

    # Rolled helix surrounding a recessed concha and forked antihelix.
    for sign in [-1, 1]:
        a = np.linspace(-pi, pi, 53)
        t = np.linspace(-1.569, 1.569, 37)[:, None]
        r = cos(t)
        h = r * sin(a)
        d = r * cos(a)
        y = 375 + 53 * h
        z = -36 + 14 * h + 37 * d * (1 - 0.18 * h)

        def bump(u, v, w, k, d=d, h=h):
            return exp(-(((d - u) / w) ** 2) - ((h - v) / k) ** 2)

        relief = 12 * exp(-(((r - 0.80) / 0.16) ** 2)) * (1 - 0.45 * h)
        relief += 7.5 * exp(-(((r - 0.49) / 0.155) ** 2)) * np.clip(0.74 - d * 2, 0, 1)
        relief += 6 * bump(0.04, -0.28, 0.34, 0.11) + 5 * bump(0.12, -0.46, 0.13, 0.25)
        relief += 9 * bump(0.56, 0.1, 0.16, 0.22) + 6 * bump(0.13, 0.69, 0.39, 0.24)
        relief -= 10 * bump(0.13, 0.08, 0.31, 0.3)
        x = (
            114
            + 21 * sin(t)
            + np.maximum(sin(t), 0) ** 1.5 * 1.6 * relief
            - 5 * h
            - 7 * d
        )
        grid(
            skin,
            xyz(sign * x, y, z),
            uv(870 + 286 - 26 * d + 10 * h - 235, 80 + 294 + 39 * h),
            flip=sign > 0,
        )
    a = np.linspace(-pi, pi, 81)
    y = np.linspace(407, 666, 27)[:, None]
    r = curve([407, 501, 579, 666], [85, 91, 88, 101], y)
    band = exp(-(((abs(a) - (1.84 - 0.0054 * (y - 421))) / 0.205) ** 2))
    r = r + 6 * band * sin(pi * (y - 407) / 259)
    grid(
        skin,
        xyz(r * sin(a), y, 9 - 31 * np.clip((590 - y) / 163, 0, 1) + r * cos(a)),
        uv(55 * sin(a), np.clip(y, 563, 624)),
    )

    # Square quad lattice mapped to a disk, with matched boundary samples on the temples.
    U, V = np.meshgrid(np.linspace(-1, 1, 41), np.linspace(-1, 1, 41))
    X = U * np.sqrt(1 - V**2 / 2)
    Z = V * np.sqrt(1 - U**2 / 2)
    boundary = (abs(U) == 1) | (abs(V) == 1)
    a = np.sort(np.arctan2(X[boundary], Z[boundary]))
    a = np.r_[a[-1] - 2 * pi, a]
    q = abs(a)
    end = curve(
        [0, 0.48, 0.83, 0.98, 1.07, 1.26, 1.48, 1.76, 1.99, 2.19, 2.5, pi],
        [231, 221, 222, 233, 280, 307, 329, 317, 347, 425, 473, 479],
        q,
    )
    t = np.linspace(0, 1, 53)[:, None]
    y = 151 + (end - 151) * t
    w = curve(
        [151, 194, 230, 272, 315, 412, 480], [126, 138, 144, 148, 139, 115, 89], y
    )
    r = curve(
        [151, 173, 202, 237, 280, 350, 415, 480],
        [159, 174, 176, 146, 139, 131, 104, 92],
        y,
    )
    rear = np.clip(-cos(a) * 1.9, 0, 1)
    r += rear * curve([151, 240, 311, 385, 480], [0, 26, 36, 31, 8], y)
    edge = 13 * np.clip((t - 0.90) / 0.1, 0, 1) ** 2
    x = (w - edge) * sin(a) - 14 * (1 - t) ** 3
    z = (
        (r - edge) * cos(a)
        - 8
        + np.maximum(cos(a), 0) ** 2
        * (20 + 13 * exp(-(((y - 166) / 42) ** 2)) - 26 * t**8)
    )

    def comb(x, y, z):
        u = x + 21 * sin(z / 80 + 0.1) + 0.067 * z + 4 * sin(z / 35 + x / 33)
        side = np.clip((abs(x) - 82) / 52, 0, 1)
        side = side**2 * (3 - 2 * side)
        f = u * 0.175 + 1.3 * sin(u * 0.055)
        g = 0.158 * y + 0.091 * z + 1.7 * sin(z * 0.026)
        wave = (1 - side) * (sin(f) + 0.26 * sin(2 * f)) + side * sin(g)
        return wave, xyz((1 - side) * u / 98 + side * (y + 0.58 * z) / 98, z / 186)

    def shell(x, y, z, fade):
        wave, st = comb(x, y, z)
        D = unit(xyz(x / 125, (y - 237) / 89, z / 159))
        return xyz(x, y, z) + D * (wave * fade)[..., None], st

    cap, st = shell(x, y, z, 1.55 * (1 - 0.65 * t))
    grid(black, cap, st)
    lip = cap[-1]
    grid(
        black,
        np.stack([lip, lip * [0.65, 1, 0.62] + [0, -44, 0]]),
        np.stack([st[-1], st[-1] + [0, 0.2]]),
    )
    h = 1 - X * X - Z * Z
    top, st = shell(
        126 * X - 14 - 14 * h,
        151 - 61 * h - 13 * Z * h + 6 * X * h,
        159 * Z
        - 8
        + np.maximum(Z, 0) ** 2 * (20 + 13 * exp(-(((151 - 166) / 42) ** 2))),
        1.55,
    )
    # Copy the perimeter directly to prevent microscopic cracks.
    for row, col in zip(*np.where(boundary)):
        k = np.argmin(abs(a - np.arctan2(X[row, col], Z[row, col])))
        top[row, col] = cap[0, k]
    grid(black, top, st)
    # Smooth across the shared crown perimeter before splitting the UV islands.
    from scipy.sparse import coo_matrix

    rows = parts[black]
    pts = np.vstack([d[0] for d in rows])
    xyz0, mapping = np.unique(pts.round(6), axis=0, return_inverse=True)
    mapping = mapping.ravel()
    faces = mapping[
        np.concatenate(
            [r[1] + o for r, o in zip(rows, np.cumsum([0] + [len(r[0]) for r in rows]))]
        )
    ].reshape(-1, 3)
    adj = coo_matrix(
        (np.ones(faces.size), (faces.ravel(), np.roll(faces, 1, axis=1).ravel())),
        shape=(len(xyz0),) * 2,
    ).tocsr()
    adj = adj + adj.T
    weight = 0.56 * exp(-(((xyz0[:, 1:2] - 151) / 21) ** 2))
    for _ in range(12):
        xyz0 += weight * ((adj @ xyz0) / adj.sum(1).A - xyz0)
    n = np.zeros_like(xyz0)
    a0, a1, a2 = xyz0[faces].transpose(1, 0, 2)
    for idx in faces.T:
        np.add.at(n, idx, np.cross(a1 - a0, a2 - a0))
    offset = 0
    for pos, _, N, _, _ in rows:
        idx = mapping[offset : offset + len(pos)]
        pos[:] = xyz0[idx]
        N[:] = unit(n[idx])
        offset += len(pos)

    for sign in [-1, 1]:
        a = np.linspace(-pi, pi, 31)
        t = np.linspace(0, 1, 31)[:, None]
        y = 274 + 139 * t + 4 * cos(a) * t
        z = 27 + 8 * t + 13 * t**5 + (25 - 7 * sin(pi * t)) * cos(a)
        w, front, back = shape(y)
        x = w * np.sqrt(1 - ((2 * z - front - back) / (front - back)) ** 2)
        bevel = np.clip((1 - t) * 20, 0.006, 1) ** 0.4
        x += (
            10 * sin(a) + 1.15 * sin(24 * t + z * 0.34) + 0.53 * sin(z * 0.94)
        ) * bevel - 2
        grid(black, xyz(sign * x, y, z), flip=sign < 0)

    # A single rolled temple curl, rounded at both ends.
    t = np.linspace(0, 1, 39)
    p = xyz(
        -12 + 63 * sin(t * 2.85),
        207 + 53 * t - 16 * sin(t * 4.5),
        141 + 12 * sin(pi * t) - 14 * t,
    )
    tube(black, p, (5.5 + 7 * (1 - t)) * np.sqrt(np.maximum(0.0001, 1 - t**16)), 16)
    # Flared collar with a folded V opening and a level foot
    a = np.linspace(-pi, pi, 81)
    q = abs(a)
    v = np.array([0, 0.01, 0.09, 0.51, 0.74, 0.91, 0.97, 1, 1, 0.9, 0.5, 0.01, 0])[
        :, None
    ]
    ht = 142 * np.clip(q / 1.05, 0, 1) ** 0.77 + 7
    r = (
        np.array([115, 119, 119, 113, 128, 135, 132, 124, 110, 100, 97, 93, 115])[
            :, None
        ]
        + 76 * exp(-(((q - 1.16) / 0.36) ** 2)) * v**3
    )
    grid(
        white,
        xyz(
            r * sin(a),
            668 - v * ht + 72 * exp(-(((q - 1.16) / 0.33) ** 2)) * v**4,
            8 + r * cos(a),
        ),
    )
    grid(
        white,
        xyz(
            np.array([0.001, 115])[:, None] * sin(a),
            668,
            8 + np.array([0.001, 115])[:, None] * cos(a),
        ),
    )
    # Pose in the original reclined frame with slight yaw
    pitch = 0.39
    yaw = 0.08
    R = np.array(
        [[cos(yaw), 0, sin(yaw)], [0, 1, 0], [-sin(yaw), 0, cos(yaw)]]
    ) @ np.array([[1, 0, 0], [0, -cos(pitch), sin(pitch)], [0, sin(pitch), cos(pitch)]])
    for g in parts.values():
        for V, F, N, u, col in g:
            if g is not parts[white]:
                V[:, 0] *= 0.956 - 0.019 * np.clip((V[:, 1] - 398) / 118, 0, 1)
                N[:, 0] /= 0.956 - 0.019 * np.clip((V[:, 1] - 398) / 118, 0, 1)
            V[:] = V @ R.T
            N[:] = N @ R.T
            F[:] = F.reshape(-1, 3)[:, ::-1].flatten()
    finish([0.612, 0.812, 0.688])


bust()
