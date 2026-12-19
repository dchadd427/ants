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


def init(name, old=False):
    global j, data, target, parts
    parts = defaultdict(list)
    target = "hyper_" + name + ".glb"
    if old:
        b = (Path(os.environ["ORIG"]) / target).read_bytes()
        end = 20 + struct.unpack_from("<I", b, 12)[0]
        j = json.loads(b[20:end])
        data = bytearray(b[end + 8 :])
    else:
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


def lunch():
    init("lunchbox", True)
    for i, m in enumerate(j["meshes"]):
        y = arr(m["primitives"][0]["attributes"]["POSITION"])[:, 1]
        y -= 0.15664 * (
            np.clip((y - 0.022) / 0.04, 0, 1) * 0.14
            + np.clip((y - 0.094) / 0.185, 0, 1) * 0.86
            if not i
            else 1
        )
    save()


def groom(p, count, length, m, im=None):
    a = p["attributes"]
    v = arr(a["POSITION"]).copy()
    n = arr(a["NORMAL"]).copy()
    tri = arr(p["indices"]).reshape(-1, 3)
    A, B, C = v[tri].transpose(1, 0, 2)
    area = np.linalg.norm(np.cross(B - A, C - A), axis=1)
    ids = tri[rng.choice(len(area), count, p=area / area.sum())]
    w = rng.dirichlet([1] * 3, count)[:, :, None]

    def interp(x):
        return (x[ids] * w).sum(1)

    root = interp(v)
    N = unit(interp(n))
    D = np.array([0.1, -0.55, 0.92]) + rng.normal(0, 0.34, N.shape)
    T = unit(D - N * (D * N).sum(1, keepdims=True))
    S = np.cross(N, T)
    L = length * U(0.45, 1.35, (count, 1))
    tip = root + L * (N * U(0.36, 0.92, (count, 1)) + T * 0.76)
    W = S * U(0.00022, 0.00105, (count, 1))
    root -= N * 0.00075
    V = np.stack([root - W, root + W, tip], 1)
    V = np.clip(V, lo, hi)
    F = np.arange(3 * count).reshape(-1, 3)[:, ::-1]
    shade = interp(arr(a["COLOR_0"])) * U(0.72, 1.33, (count, 1))
    if im is not None:
        uv = (interp(arr(a["TEXCOORD_0"])) % 1 * len(im)).astype(int)
        shade *= (im[uv[:, 1], uv[:, 0]] / 255) ** 2.2
    add(
        m,
        V,
        F,
        np.repeat(N, 3, 0),
        col=np.clip(
            (shade[:, None, :] * np.array([0.78, 0.78, 1.28])[None, :, None]), 0, 1
        ),
    )


def bear(head):
    global lo, hi
    init("bearhed" if head else "bearbod", True)
    P = j["meshes"][0]["primitives"]
    allv = np.vstack([arr(p["attributes"]["POSITION"]) for p in P])
    lo, hi = allv.min(0), allv.max(0)
    tile = np.asarray(plate("teddy").crop((524, 524, 1004, 1004))).astype(float)
    im = np.vstack([tile, tile[::-1]])
    im = np.hstack([im, im[:, ::-1]])
    gray = im.mean(2)
    fine = gray - gaussian_filter(gray, 4)
    im = np.clip(im + fine[:, :, None] * 0.5, 0, 255).astype("uint8")
    dy, dx = np.gradient(gray)
    normal = unit(np.stack([-dx, dy, np.full_like(dx, 23)], 2)) * 127 + 128
    orm = np.stack(
        [np.clip(237 + fine, 158, 255), np.clip(202 - fine, 155, 249), gray * 0], 2
    )
    for i, img in enumerate([im, normal, orm]):
        buf = io.BytesIO()
        Image.fromarray(img.astype("uint8")).save(buf, "PNG")
        j["images"][i] = {"bufferView": view(buf.getvalue()), "mimeType": "image/png"}
    j["materials"][0]["normalTexture"]["scale"] = 0.89
    j["materials"][1]["pbrMetallicRoughness"]["baseColorFactor"] = [0.76, 0.61, 0.44, 1]
    if head:
        p = P[3]
        pos = arr(p["attributes"]["POSITION"])
        idx = arr(p["indices"]).reshape(-1, 3)
        keep = idx[~((pos[idx, 0].mean(1) < -0.03) & (pos[idx, 1].mean(1) > 0.6))]
        q = keep.flatten().copy()
        del pos, idx, keep
        p["indices"] = acc(q)
        for i in [4, 5]:
            a = P[i]["attributes"]
            v = arr(a["POSITION"]).copy()
            idx = arr(P[i]["indices"]).reshape(-1, 3).copy()
            sel = idx[v[idx, 2].mean(1) < 0.13]
            ix, inv = np.unique(sel.flatten(), return_inverse=True)
            for k, id in a.items():
                x = arr(id).copy()
                y = x[ix].copy()
                if k == "POSITION":
                    y += [-0.242, -0.058, 0.061]
                a[k] = acc(np.vstack([x, y]))
            P[i]["indices"] = acc(np.r_[idx.flatten(), inv + len(x)])
        j["materials"][4]["pbrMetallicRoughness"]["baseColorFactor"] = [
            0.051,
            0.018,
            0.006,
            1,
        ]
        p = P[4]
        a = p["attributes"]
        v = arr(a["POSITION"]).copy()
        idx = arr(p["indices"]).reshape(-1, 3).copy()
        mask = v[idx, 2].mean(1) > 0.155
        p["indices"] = acc(idx[~mask].flatten())
        G = P[5]
        v = arr(G["attributes"]["POSITION"]).copy()
        faces = arr(G["indices"]).copy().reshape(-1, 3)
        G["indices"] = acc(faces[v[faces, 2].mean(1) < 0.15].flatten())
        # Follow the plush crown's actual triangle intersections with the median plane.
        A = P[0]["attributes"]
        V = arr(A["POSITION"]).copy()
        N = arr(A["NORMAL"]).copy()
        F = arr(P[0]["indices"]).copy().reshape(-1, 3)
        across = unit(np.array([0.591, 0.124, -0.164]))
        d = (V - [0.045, 0.761, 0.229]) @ across
        E = np.vstack([F[:, [i, (i + 1) % 3]] for i in range(3)])
        l, r = E[(d[E[:, 0]] < 0) & (d[E[:, 1]] >= 0)].T
        t = (d[l] / (d[l] - d[r]))[:, None]
        q = V[l] * (1 - t) + V[r] * t
        norm = unit(N[l] * (1 - t) + N[r] * t)
        good = (q[:, 1] > 0.4) & (q[:, 2] < 0.14)
        q = q[good]
        norm = norm[good]
        order = np.argsort(np.arctan2(q[:, 2], q[:, 1] - 0.38))
        q = q[order] + norm[order] * 0.005
        thread = mat("Crown saddle stitch", [0.099, 0.032, 0.009], 0.84)
        for i in range(0, len(q) - 1, 2):
            tube(thread, [q[i] - 0.004 * across, q[i + 1] + 0.004 * across], 0.00165)
        velvet = mat("Embroidered cocoa", [0.056, 0.019, 0.008], 0.79)
        V = arr(a["POSITION"]).copy()
        # Alternate thread and shadow along the embroidered nose
        phase = 2 * pi * (V @ across) / 0.004
        tone = 0.8 + 0.16 * cos(phase) + 0.035 * sin(phase * 3)
        yarn = np.clip(tone[:, None] * np.ones((1, 3)), 0, 1)
        P.insert(
            5,
            {
                "material": velvet,
                "attributes": {
                    "POSITION": a["POSITION"],
                    "NORMAL": a["NORMAL"],
                    "COLOR_0": acc(yarn),
                },
                "indices": acc(idx[mask].flatten()),
            },
        )
    groom(
        P[0],
        135000 if head else 106000,
        0.023 if head else 0.017,
        mat("Combed guard fibers", [1, 1, 1], 0.79),
        im,
    )
    groom(P[-1], 18500, 0.019, mat("Cotton flyaways", [0.94, 0.92, 0.86], 0.93))
    pack()
    save()


def grid(m, V, uv=None, col=None, flip=False):
    h, w, _ = V.shape
    i = np.arange(h * w).reshape(h, w)[:-1, :-1].flatten()
    f = i[:, None] + [0, 1, w, w, 1, w + 1]
    n = np.cross(np.gradient(V, axis=1), np.gradient(V, axis=0))
    if flip:
        f = f[:, ::-1]
        n = -n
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


def ball(m, p, r, k=10):
    a = np.linspace(0, 2 * pi, k + 1)
    b = np.linspace(-1.57, 1.57, k // 2 + 2)[:, None]
    grid(m, p + xyz(sin(a) * cos(b), sin(b), cos(a) * cos(b)) * r)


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


def brush(broken):
    init("hairbrush_broken" if broken else "hairbrush_worn")
    photo = plate("roadside")

    # Sample small patches of the grip and rubber between pins
    def patch(box):
        a = np.array(photo.crop(box))
        a = np.hstack([a, a[:, ::-1]])
        return Image.fromarray(np.vstack([a, a[::-1]]))

    case = mat(
        "Honey resin" if broken else "Petrol moulding",
        [1, 0.82, 0.59] if broken else [0.35, 0.62, 0.68],
        0.36 if broken else 0.53,
        patch((435, 718, 464, 739) if broken else (386, 136, 413, 156)),
    )
    if broken:
        j["extensionsUsed"] = ["KHR_materials_transmission"]
        j["materials"][case]["extensions"] = {
            "KHR_materials_transmission": {"transmissionFactor": 0.25}
        }
    pad = mat(
        "Dust rubbed rubber", [0.41, 0.4, 0.39], 0.82, patch((793, 707, 820, 733))
    )
    pin = mat("Nylon", [0.009, 0.008, 0.008], 0.39)
    bead = mat("Worn tips", [0.021, 0.019, 0.017], 0.32)
    dark = mat("Sockets", [0.002, 0.0016, 0.0015], 0.95)
    wear = mat(
        "Edge abrasion", [0.42, 0.21, 0.065] if broken else [0.095, 0.15, 0.155], 0.6
    )
    grit = [
        mat("Lint", [0.4, 0.32, 0.245]),
        mat("Road dust", [0.19, 0.143, 0.091]),
        mat("Soil", [0.066, 0.048, 0.036]),
    ]
    hair = [
        mat("Chestnut", [0.084, 0.041, 0.017], 0.43),
        mat("Flax", [0.32, 0.205, 0.106], 0.49),
        mat("Sable", [0.019, 0.012, 0.008], 0.4),
    ]

    def shell(V):
        x, y, z = V.transpose(2, 0, 1)
        uv = xyz((x + 0.46 * y) / 95, (z + 0.67 * y) / 74)
        shade = (
            0.76
            + 0.18 * sin(x * 0.067 + sin(z * 0.1) + sin(y * 0.15))
            + 0.06 * sin(z * 0.28 + x * 0.165)
            + rng.normal(0, 0.054, x.shape)
        )
        grid(case, V, uv, np.clip(shade[..., None] * [1, 0.97, 0.92], 0, 1))

    a = np.linspace(0, 2 * pi, 169)
    # Rolled lip, mould parting line and low domed back
    r, y = np.array(
        [
            (0.001, 0),
            (0.54, 0),
            (0.77, 4),
            (0.9, 10),
            (0.97, 18),
            (0.995, 26),
            (1, 33),
            (0.989, 34),
            (1, 36),
            (0.997, 45),
            (0.98, 51),
            (0.949, 56),
            (0.91, 58),
            (0.882, 57),
            (0.858, 52),
            (0.84, 43),
            (0.001, 42),
        ]
    ).T[:, :, None]
    shell(xyz(246 * r * cos(a), y, 164 * r * sin(a)))

    def lift(x, z):
        return (69 if broken else 0) * np.clip((-x + z * 0.77 - 176) / 64, 0, 1) ** 2

    def height(x, z):
        return 86 - 34 * ((x / 212) ** 2 + (z / 141) ** 2) + lift(x, z)

    r = np.linspace(0.001, 1, 65)[:, None]
    x = 212 * r * cos(a)
    z = 141 * r * sin(a)
    shellpad = xyz(x, height(x, z), z)
    grid(pad, shellpad, xyz(x / 52, z / 52), flip=True)
    grid(pin, np.stack([shellpad[-1] - [0, 9, 0], shellpad[-1]]))

    def grip(start, end, loose):
        t = np.linspace(0, 1, 85)[:, None]
        X = start + t * (end - start)
        w = spline(
            [160, 218, 275, 370, 482, 528, 551, 564, 569, 570],
            [98, 68, 45, 48, 65, 63, 51, 31, 14, 1],
        )(X)
        theta = np.linspace(0, 2 * pi, 65)

        def jag(a):
            return 7 * sin(5 * a) + 5 * cos(13 * a) + 3 * sin(21 * a)

        x = X + jag(theta) * ((1 - t) ** 18 if loose else t**18 if broken else 0)
        z = w * np.sign(cos(theta)) * abs(cos(theta)) ** 0.76
        y = (
            28
            + np.minimum(w * 0.51, 26) * np.sign(sin(theta)) * abs(sin(theta)) ** 0.76
        )
        if loose:
            x, z = x - 203 + z * 0.32, z + 267 - 0.32 * (x - 310)
            y -= 2
        V = xyz(x, y, z)
        shell(V)
        for endrow in [0, -1]:
            row = V[endrow]
            center = row.mean(0)
            shell(
                np.stack(
                    [
                        row,
                        center + (row - center) * 0.57,
                        center + (row - center) * 0.001,
                    ]
                )
            )
        if loose or not broken:
            t = np.linspace(0, 2 * pi, 37)
            x, z = (491, 0) if not loose else (288, 209.08)
            ball(dark, [x, 53.7 if not loose else 51.7, z], [16, 1.2, 16], 24)
            tube(
                wear,
                xyz(x + 17 * cos(t), 54 if not loose else 52, z + 17 * sin(t)),
                2.3,
            )
        for _ in range(195):
            i = rng.integers(2, 79)
            k = rng.integers(1, 32)
            tube(wear, V[i : i + rng.integers(2, 7), k], U(0.12, 0.51), 4)

    if broken:
        grip(166, 294, False)
        grip(294, 570, True)
        for angle in [2.55, 2.77, 4.1]:
            ang = angle + U(-0.019, 0.019, 8)
            tube(
                dark,
                xyz(
                    246 * np.array([0.87, 0.91, 0.95, 0.98, 1, 1, 1, 0.99]) * cos(ang),
                    [54, 58, 56, 51, 45, 36, 31, 26],
                    164 * np.array([0.87, 0.91, 0.95, 0.98, 1, 1, 1, 0.99]) * sin(ang),
                ),
                1.65,
            )
    else:
        grip(166, 570, False)
    for _ in range(260):
        a = U(0, 2 * pi)
        t = a + np.linspace(0, U(0.009, 0.104), 7)
        radius = U(0.905, 0.96)
        tube(
            rng.choice([wear, wear, grit[1]]),
            xyz(
                radius * 246 * cos(t),
                58 - 46 * abs(radius - 0.91),
                radius * 164 * sin(t),
            ),
            U(0.13, 0.6),
            4,
        )
    for i in range(-7, 8):
        for l in range(-5, 6):
            x = i * 26
            z = l * 24 + (i % 2) * 12
            if (x / 199) ** 2 + (z / 130) ** 2 > 1:
                continue
            h = height(x, z)
            p = np.array([x, h, z])
            ball(dark, p, [6, 1.4, 6], 8)
            if (x == z == 0) or (broken and (U() < 0.21 or lift(x, z) > 0)):
                continue
            d = np.array([x * 0.143 + U(-5, 5), U(89, 106), z * 0.22 + U(-6, 6)])
            bend = np.array([U(-5, 5), 0, U(-5, 5)])
            if broken and U() < 0.21:
                bend *= 9
                d[1] *= 0.72
            t = np.linspace(0, 1, 7)[:, None]
            path = p + t * d + t**3 * bend
            tube(pin, path, np.linspace(3.3, 2.38, 7), 8)
            ball(bead, path[-1], 5.25)
    for _ in range(1390):
        x, z = U(-208, 208), U(-138, 138)
        if (x / 208) ** 2 + (z / 138) ** 2 < 1:
            ball(
                rng.choice(grit),
                [x, height(x, z) + 0.21, z],
                U(0.38, 1.89) * np.array([1.3, 0.75, 0.88]),
                5,
            )
    for _ in range(35 if broken else 48):
        a = U(0, 6.28)
        t = np.linspace(0, U(3, 8), 85)
        rad = U(28, 120)
        x = U(-81, 81) + rad * cos(t + a) + 10 * sin(t * 3)
        z = U(-54, 54) + rad * 0.65 * sin(t + a) + 9 * cos(t * 4)
        y = (
            np.maximum(height(x, z), 53)
            + U(3, 16)
            + U(9, 59) * (1 + sin(t * 1.71 + a)) ** 2 * 0.45
        )
        y[:7] = np.linspace(height(x[0], z[0]) - 0.7, y[6], 7)
        tube(rng.choice(hair), xyz(x, y, z), U(0.33, 0.68), 4)
    finish()


def bust():
    init("elvished")
    photo = plate("elvished")
    skin = mat("Painted vinyl", [1, 0.96, 0.91], 0.54, photo)
    black = mat("Pomade", [0.008, 0.006, 0.0055], 0.35)
    ripple = mat("Brushed ridges", [0.013, 0.011, 0.01], 0.31)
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
            + 20 * G(0, 402, 25, 25)
            + 21 * G(22, 414, 12, 10)
            - 7 * G(19, 423, 7, 4)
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
    a = np.linspace(-pi, pi, 385)
    y = np.linspace(119, 554, 291)[:, None]
    grid(portrait, face(a, y), xyz((a + pi) / 2 / pi, (y - 119) / 435))

    # Rolled helix surrounding a recessed concha and forked antihelix.
    for sign in [-1, 1]:
        a = np.linspace(-pi, pi, 145)
        t = np.linspace(-1.569, 1.569, 105)[:, None]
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
    a = np.linspace(-pi, pi, 193)
    y = np.linspace(407, 666, 109)[:, None]
    r = curve([407, 501, 579, 666], [85, 91, 88, 101], y)
    band = exp(-(((abs(a) - (1.84 - 0.0054 * (y - 421))) / 0.205) ** 2))
    r = r + 6 * band * sin(pi * (y - 407) / 259)
    grid(
        skin,
        xyz(r * sin(a), y, 9 - 31 * np.clip((590 - y) / 163, 0, 1) + r * cos(a)),
        uv(55 * sin(a), np.clip(y, 563, 624)),
    )

    # The crown sweeps across the temples, then turns down into the nape.
    a = np.linspace(-pi, pi, 513)
    t = np.linspace(0.001, 1, 213)[:, None]
    q = abs(a)
    end = curve(
        [0, 0.48, 0.83, 0.98, 1.07, 1.26, 1.48, 1.76, 1.99, 2.19, 2.5, pi],
        [231, 221, 222, 233, 280, 307, 329, 317, 347, 425, 473, 479],
        q,
    )
    y = 91 + (end - 91) * t
    w = curve(
        [91, 108, 156, 194, 230, 272, 315, 412, 480],
        [2, 78, 127, 138, 144, 148, 139, 115, 89],
        y,
    )
    r = curve(
        [91, 118, 173, 202, 237, 280, 350, 415, 480],
        [2, 119, 174, 176, 146, 139, 131, 104, 92],
        y,
    )
    rear = np.clip(-cos(a) * 1.9, 0, 1)
    r += rear * curve([91, 160, 240, 311, 385, 480], [0, 1, 26, 36, 31, 8], y)
    phase = 34 * a + 4 * sin(y / 48 + 1.4) + 0.047 * y
    flow = (
        0.163 * y
        + 5 * sin(3.3 * q - 1.4 + 0.004 * y)
        - 17 * np.maximum(q - 1.85, 0) ** 1.55
    )
    mix = np.clip((q - 0.82) / 0.44, 0, 1) * np.clip((y - 135) / 61, 0, 1)
    mix = mix**2 * (3 - 2 * mix)
    mix *= np.clip((pi - q) / 0.34, 0, 1)

    def wave(p):
        return 3.4 * sin(p) + 1.15 * sin(2 * p) + 0.54 * sin(4 * p) + 0.25 * sin(7 * p)

    ridge = ((1 - mix) * wave(phase) + mix * wave(flow)) * np.clip(t * 7, 0, 1)
    edge = 9 * np.clip((t - 0.945) / 0.055, 0, 1) ** 2
    x = (w + ridge - edge) * sin(a) - 29 * (1 - t) ** 3
    Z = (r + ridge - edge) * cos(a) - 13 + 26 * np.maximum(cos(a), 0) ** 2
    Z -= 26 * np.maximum(cos(a), 0) ** 2 * t**8
    Z += 13 * exp(-(((y - 164) / 42) ** 2)) * np.maximum(cos(a), 0) ** 2
    y = y + 8 * sin(3 * a) * sin(t * pi) + 4 * sin(5 * a) * t**4
    cap = xyz(x, y, Z)
    grid(black, cap)
    lip = cap[-1]
    inside = lip * [0.68, 1, 0.65] + [0, -34, 0]
    grid(black, np.stack([lip, inside, inside * [0.002, 1, 0.002] + [0, -64, 0]]))
    for sign in [-1, 1]:
        a = np.linspace(-pi, pi, 97)
        t = np.linspace(0, 1, 110)[:, None]
        y = 274 + 139 * t + 4 * cos(a) * t
        z = 27 + 8 * t + 13 * t**5 + (25 - 7 * sin(pi * t)) * cos(a)
        w, front, back = shape(y)
        x = w * np.sqrt(1 - ((2 * z - front - back) / (front - back)) ** 2)
        bevel = np.clip((1 - t) * 20, 0.006, 1) ** 0.4
        x += (
            10 * sin(a) + 1.15 * sin(24 * t + z * 0.34) + 0.53 * sin(z * 0.94)
        ) * bevel - 2
        grid(black, xyz(sign * x, y, z), flip=sign < 0)

    # Rolled front wave, two tapered forelocks
    for i in range(2):
        t = np.linspace(0, 1, 46)
        p = xyz(
            11 + 32 * sin(t * 2.68 + 0.23) + i * 14,
            220 - 19 * sin(t * 4.28) + 42 * t - i * 10,
            143 + 16 * sin(t * 2.95) - 14 * t,
        )
        tube(black, p, (1 - t**1.8) * (10 - 3 * i) + 0.45, 16)
        tube(
            ripple,
            p + xyz(t * 0, t * 0, (1 - t**1.8) * (10 - 3 * i)),
            1.1 * (1 - t) + 0.1,
        )
    # Flared collar with a folded V opening and a level foot
    a = np.linspace(-pi, pi, 193)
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


if __name__ == "__main__":
    if Path(os.environ["ORIG"]).resolve() == Path(os.environ["OUT"]).resolve():
        raise ValueError("Keep original models separate from exports")
    brush(False)
    brush(True)
    bust()
    bear(True)
    bear(False)
    lunch()
