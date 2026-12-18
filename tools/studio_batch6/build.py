import io
import json
import random
import struct
import sys
from pathlib import Path

import numpy as np
from numpy import cos, exp, pi, sin, sqrt
from PIL import Image
from scipy.ndimage import gaussian_filter
from scipy.spatial.transform import Rotation

src = Path(sys.argv[1])
out = Path("sculpt/actions/p91/native/exports")
A = np.array
X, Y, Z = np.eye(3)
tau = 2 * pi


def unit(a):
    return a / np.maximum(1e-15, np.linalg.norm(a, axis=-1, keepdims=True))


def vec(*a):
    return np.stack(np.broadcast_arrays(*a), -1)


def sat(a):
    return np.clip(a, 0, 1)


def mix(a, b, t):
    return A(a) + (A(b) - a) * A(t)[..., None]


def sp(a, e):
    return np.sign(a) * abs(a) ** e


def rot(s, *a):
    return Rotation.from_euler(s, a if len(a) > 1 else a[0]).as_matrix().T


def uv(n, m):
    return np.meshgrid(np.linspace(0, 1, n + 1), np.linspace(0, 1, m + 1))


def init(name):
    global j, B, groups, materials, group, rng, R, filename
    filename = out / ("hyper_" + name + ".glb")
    rng = np.random.default_rng(322)
    R = random.Random(322).uniform
    groups = {}
    materials = {}
    group = "Edible_Body"
    B = bytearray()
    j = dict(
        asset=dict(version="2.0", generator="Ants Studio"),
        scene=0,
        scenes=[dict(nodes=[])],
        nodes=[],
        meshes=[],
        materials=[],
        textures=[],
        images=[],
        bufferViews=[],
        accessors=[],
    )


def blob(b, target=0):
    B.extend(bytes(-len(B) % 4))
    v = dict(buffer=0, byteOffset=len(B), byteLength=len(b))
    if target:
        v["target"] = target
    j["bufferViews"].append(v)
    B.extend(b)
    return len(j["bufferViews"]) - 1


def acc(a, kind=""):
    idx = kind == "i"
    a = np.asarray(a, dtype="<u4" if idx else "<f4")
    d = dict(
        bufferView=blob(
            a.tobytes(), 34963 if idx else 34962 if kind in ("p", "v") else 0
        ),
        count=len(a),
        type="SCALAR" if a.ndim == 1 else "VEC" + str(a.shape[1]),
        componentType=5125 if idx else 5126,
    )
    if kind in ("p", "time"):
        d.update(
            min=np.atleast_1d(a.min(0)).tolist(), max=np.atleast_1d(a.max(0)).tolist()
        )
    j["accessors"].append(d)
    return len(j["accessors"]) - 1


def tex(im):
    b = io.BytesIO()
    im.save(b, "JPEG", quality=94, subsampling=0)
    i = len(j["images"])
    j["images"].append(dict(bufferView=blob(b.getvalue()), mimeType="image/jpeg"))
    j["textures"].append(dict(source=i))
    return dict(index=i)


def photo(name):
    return Image.open(
        min(
            src.glob(
                (
                    "new_foods_wave1_concept_sheet"
                    if name == "plate"
                    else "photo_tex_" + name
                )
                + "*.jpg"
            )
        )
    ).convert("RGB")


def mat(
    name,
    color="ffffff",
    rough=0.42,
    source=None,
    box=None,
    strength=0.12,
    relief=0.12,
    metal=0,
    trans=0,
):
    c = (A(list(bytes.fromhex(color))) / 255) ** 2.2
    p = dict(baseColorFactor=[*c, 1], metallicFactor=metal, roughnessFactor=rough)
    d = dict(name=name, pbrMetallicRoughness=p, doubleSided=True)
    if source:
        im = photo(source)
        if box:
            im = im.crop(tuple(int(k * s) for k, s in zip(box, im.size * 2)))
        if source == "colony_crunch":
            p["baseColorTexture"] = tex(im)
        else:
            a = A(im.convert("L").resize((384, 384)), float)
            a -= gaussian_filter(a, 23)
            a /= max(2, a.std())
            a = np.block([[a, a[:, ::-1]], [a[::-1], a[::-1, ::-1]]])
            if name == "Honeycrisp":
                for _ in range(1300):
                    x, y = rng.integers(2, 765, 2)
                    a[x : x + 2, y : y + 2] += 3
            t = np.clip(0.89 + strength * a, 0.28, 1)
            p["baseColorTexture"] = tex(
                Image.fromarray(np.uint8(t * 255)).convert("RGB")
            )
            dy, dx = np.gradient(gaussian_filter(a, 0.85))
            d["normalTexture"] = tex(
                Image.fromarray(
                    np.uint8(127.5 + 127.5 * unit(vec(-dx * relief, dy * relief, 1)))
                )
            )
    if trans:
        j["extensionsUsed"] = ["KHR_materials_transmission"]
        d["extensions"] = {"KHR_materials_transmission": dict(transmissionFactor=trans)}
    i = len(j["materials"])
    j["materials"].append(d)
    return i


def normals(q, wrap):
    u = np.gradient(q, axis=1)
    v = np.gradient(q, axis=0)
    if wrap:
        u[:, 0] = u[:, -1] = q[:, 1] - q[:, -2]
    n = unit(np.cross(u, v))
    n[0] = np.where((np.linalg.norm(u[0], axis=-1) < 1e-10)[:, None], n[1], n[0])
    n[-1] = np.where((np.linalg.norm(u[-1], axis=-1) < 1e-10)[:, None], n[-2], n[-1])
    return n, u, v


def grid(m, q, c=None, st=None, wrap=True, targets=(), flip=False):
    h, w = q.shape[:2]
    n, u, v = normals(q, wrap)
    t = np.arange(w * h).reshape(h, w)[:-1, :-1].ravel()
    f = t[:, None] + [0, 1, w, 1, w + 1, w]
    if flip:
        n = -n
        f = f.reshape(-1, 3)[:, ::-1]
    data = {"POSITION": q, "NORMAL": n}
    if c is not None:
        data["COLOR_0"] = sat(np.broadcast_to(c, q.shape)) ** 2.2
    if "baseColorTexture" in j["materials"][m]["pbrMetallicRoughness"]:
        if st is None:
            st = vec(*uv(w - 1, h - 1))
        data["TEXCOORD_0"] = st
        if "normalTexture" in j["materials"][m]:
            s1, s2 = np.gradient(st, axis=1).transpose(2, 0, 1)
            t1, t2 = np.gradient(st, axis=0).transpose(2, 0, 1)
            sign = np.where(s1 * t2 - s2 * t1 < 0, -1, 1)
            tangent = unit((u * t2[..., None] - v * s2[..., None]) * sign[..., None])
            bad = np.linalg.norm(tangent, axis=-1) < 0.99
            tangent[bad] = unit(
                np.cross(n[bad], np.where((abs(n[bad, 0]) < 0.8)[:, None], X, Y))
            )
            data["TANGENT"] = np.concatenate(
                [tangent, sign[..., None] * (-1 if flip else 1)], -1
            )
    for k, r in enumerate(targets):
        data["p" + str(k)] = r - q
        data["n" + str(k)] = normals(r, wrap)[0] * (-1 if flip else 1) - n
    groups.setdefault(group, {}).setdefault(m, []).append(
        ({k: a.reshape(-1, a.shape[-1]) for k, a in data.items()}, f.ravel())
    )


def ball(m, pos, size, n=14, h=9, e=1, M=None, c=None, noise=0):
    u, v = uv(n, h)
    a = tau * u
    b = (v - 0.5) * (pi - 0.0001)
    q = vec(sp(cos(a) * cos(b), e), sp(sin(a) * cos(b), e), sp(sin(b), e))
    if noise:
        q *= (
            1
            + noise
            * (sin(7 * a + 4 * b) * cos(9 * b) + 0.55 * cos(13 * a - 6 * b))[..., None]
            * cos(b)[..., None]
        )
    q = q * size
    if M is not None:
        q = q @ M
    grid(m, q + pos, c)


def tube(m, path, r, n=9, c=None):
    p = A(path)
    t = unit(np.gradient(p, axis=0))
    x = unit(np.cross(t, np.eye(3)[np.argmin(abs(t).max(0))]))
    y = np.cross(t, x)
    a = np.linspace(0, tau, n + 1)[None, :, None]
    grid(
        m,
        p[:, None]
        + A(r).reshape(-1, 1, 1) * (cos(a) * x[:, None] + sin(a) * y[:, None]),
        c,
    )


def save(span, anim=False):
    # Convert authoring Z-up to glTF Y-up. Each bite scales about its own center.
    allp = np.vstack(
        [d["POSITION"] for g in groups.values() for a in g.values() for d, f in a]
    )
    lo = allp.min(0)
    hi = allp.max(0)
    scale = A(span) / (hi - lo) if anim else span / max((hi - lo)[:2])
    center = (hi + lo) / 2
    center[2] = lo[2]

    def axis(a):
        return a[:, [0, 2, 1]] * [1, 1, -1]

    if anim:
        clip = dict(name="Demo_Eat_Unwrap", channels=[], samplers=[])
        j["animations"] = [clip]

        def channel(path, t, a):
            clip["channels"].append(
                dict(target=dict(node=i, path=path), sampler=len(clip["samplers"]))
            )
            clip["samplers"].append(dict(input=acc(t, "time"), output=acc(a)))

    for i, (name, g) in enumerate(groups.items()):
        node = dict(mesh=i, name=name)
        mesh = dict(name=name, primitives=[])
        j["nodes"].append(node)
        j["meshes"].append(mesh)
        j["scenes"][0]["nodes"].append(i)
        origin = center
        if name.startswith("Chunk"):
            pts = np.vstack([d["POSITION"] for a in g.values() for d, f in a])
            origin = (pts.min(0) + pts.max(0)) / 2
            node["translation"] = axis(((origin - center) * scale)[None])[0].tolist()
            end = 0.48 * (i + 1)
            channel(
                "scale",
                [0, end - 0.145, end - 0.07, end - 0.02, end, 6],
                [[1] * 3, [1] * 3, [0.62] * 3, [0.08] * 3, [0] * 3, [0] * 3],
            )
        for m, parts in g.items():
            off = np.cumsum([0] + [len(d["POSITION"]) for d, f in parts])
            prim = dict(
                material=m,
                indices=acc(
                    np.concatenate([f + o for (d, f), o in zip(parts, off)]), "i"
                ),
                attributes={},
            )
            mesh["primitives"].append(prim)
            for k in parts[0][0]:
                a = np.vstack([d[k] for d, f in parts])
                if k == "POSITION":
                    a = axis((a - origin) * scale)
                if k == "NORMAL":
                    a = axis(unit(a / scale))
                if k == "TANGENT":
                    a = np.c_[axis(unit(a[:, :3] * scale)), a[:, 3]]
                if k[0] in "pn":
                    l = int(k[1:])
                    targets = prim.setdefault("targets", [])
                    if l == len(targets):
                        targets.append({})
                    if k[0] == "p":
                        targets[l]["POSITION"] = acc(axis(a * scale), "p")
                    else:
                        base = np.vstack([d["NORMAL"] for d, f in parts])
                        targets[l]["NORMAL"] = acc(
                            axis(unit((base + a) / scale) - unit(base / scale)), "v"
                        )
                else:
                    prim["attributes"][k] = acc(a, "p" if k == "POSITION" else "v")
        if name == "Wrapper_Shell":
            count = len(prim["targets"])
            mesh["weights"] = [0] * count
            channel(
                "weights",
                np.linspace(0, 6, count + 1),
                np.eye(count + 1)[:, 1:].ravel(),
            )
    B.extend(bytes(-len(B) % 4))
    j["buffers"] = [dict(byteLength=len(B))]
    h = json.dumps(j, separators=(",", ":"), allow_nan=False).encode()
    h += b" " * (-len(h) % 4)
    filename.write_bytes(
        struct.pack("<4s4I", b"glTF", 2, 28 + len(h) + len(B), len(h), 0x4E4F534A)
        + h
        + struct.pack("<II", len(B), 0x004E4942)
        + B
    )
    print(filename.name, len(B), flush=True)


cake = "golden_sponge"
crumb = (0.01, 0.51, 0.48, 0.99)
bread = (0.01, 0.01, 0.49, 0.49)


def donut():
    init("donut")
    dough = mat("Fried yeast", "ffffff", 0.59, cake, bread, 0.115, 0.54)
    glaze = mat(
        "Strawberry fondant",
        "ff83aa",
        0.215,
        "plate",
        (0.118, 0.178, 0.134, 0.195),
        0.028,
        0.065,
    )
    candy = mat("Sugar rods", rough=0.29)

    def ring(a, b, d=0):
        r = (
            0.272
            + 0.004 * sin(5 * a)
            + (0.147 + 0.004 * sin(7 * a + 2 * b) + d) * sp(cos(b), 0.86)
        )
        z = (
            0.126
            + (0.13 + 0.003 * sin(9 * a) + d) * sp(sin(b), 0.84)
            + 0.003 * sin(4 * a + 3 * b)
        )
        return vec(r * cos(a), r * sin(a), np.maximum(0.001, z))

    u, v = uv(160, 72)
    a = tau * u
    b = tau * v
    grid(
        dough,
        ring(a, b),
        mix(
            [0.79, 0.4, 0.13],
            [1, 0.82, 0.51],
            exp(-(((sin(b) + 0.14 + 0.05 * sin(7 * a)) / 0.22) ** 2)) * 0.84 + 0.15,
        ),
        vec(u * 3, v),
    )
    u, v = uv(240, 52)
    a = u * tau
    edge = 0.55 + 0.085 * sin(a * 13) + 0.06 * sin(21 * a)
    for i in range(18):
        x = tau * (i + 0.2) / 18
        edge -= (0.98 if i in (4, 14, 17) else R(0.18, 0.64)) * exp(
            -(((sin((a - x) / 2)) / R(0.028, 0.055)) ** 2)
        )
    b = edge + (2.85 + 0.12 * sin(11 * a) - edge) * v
    d = (
        0.009
        + 0.006 * np.minimum(1, sin(pi * v) * 15)
        - 0.014 * exp(-np.minimum(v, 1 - v) * 170)
    )
    grid(glaze, ring(a, b, d), st=vec(u * 3, v))
    colors = [
        [1, 0.93, 0.61],
        [0.96, 0.13, 0.24],
        [0.14, 0.7, 0.94],
        [1, 0.52, 0.04],
        [0.23, 0.82, 0.4],
        [1, 0.97, 0.95],
        [0.63, 0.29, 0.9],
    ]
    points = []
    for i in range(550):
        a = R(0, tau)
        b = R(0.77, 2.41)
        p = ring(a, b, 0.019)
        if any(np.dot(p - q, p - q) < 0.00038 for q in points):
            continue
        points.append(p)
        N = unit(np.cross(ring(a + 0.002, b, 0.019) - p, ring(a, b + 0.002, 0.019) - p))
        t = unit(np.cross(Z if abs(N[2]) < 0.95 else X, N))
        l = R(0, tau)
        t = t * cos(l) + np.cross(N, t) * sin(l)
        ball(
            candy,
            p,
            [R(0.011, 0.017), 0.0048, 0.0048],
            10,
            6,
            0.62,
            A([t, np.cross(N, t), N]),
            colors[i % 7],
        )
    for i in range(56):
        a = R(0, tau)
        r = R(0.413, 0.487)
        s = R(0.001, 0.011)
        ball(
            dough,
            [r * cos(a), r * sin(a), s * 0.7],
            s,
            9,
            6,
            0.8,
            c=[1, 0.73, 0.39],
            noise=0.28,
        )
    save(0.96)


def melon():
    global group
    init("watermelon")
    flesh = mat("Juicy flesh", "ffffff", 0.445, cake, crumb, 0.083, 0.31)
    rind = mat(
        "Striped rind", "ffffff", 0.27, "plate", (0.38, 0.28, 0.4, 0.32), 0.082, 0.18
    )
    seed = mat("Pips", "210f0d", 0.19)
    M = rot("y", -0.18)

    def tr(q):
        return q @ M

    seeds = [
        (-0.89, 0.259),
        (-0.67, 0.213),
        (-0.48, 0.254),
        (-0.26, 0.2),
        (-0.12, 0.299),
        (0.14, 0.219),
        (0.32, 0.278),
        (0.54, 0.207),
        (0.73, 0.258),
        (0.94, 0.238),
    ]
    for side in [-1, 1]:
        u, v = uv(146, 85)
        a = (u - 0.5) * 2.94
        r = 0.000001 + 0.446 * v
        x = r * sin(a)
        z = -r * cos(a)
        dep = 0
        for ang, rad in seeds:
            dep = dep + 0.008 * exp(
                -((x - rad * sin(ang)) ** 2 + (z + rad * cos(ang)) ** 2) / 0.00085
            )
            su, sv = uv(16, 12)
            sa = su * tau
            sb = (sv - 0.5) * (pi - 0.0001)
            w = cos(sb) * (1 - 0.32 * sin(sb))
            grid(
                seed,
                vec(0.014 * cos(sa) * w, 0.009 * sin(sa) * w, 0.024 * sin(sb))
                @ rot("y", -ang)
                @ M
                + tr(vec(rad * sin(ang), side * 0.103, -rad * cos(ang))),
            )
        y = side * (
            0.11 - dep - 0.006 * v**50 + 0.001 * sin(71 * x + sin(13 * z)) * cos(87 * z)
        )
        color = mix(
            [0.83, 0.065, 0.11],
            [1, 0.34, 0.28],
            0.42
            + 0.19 * sin(14 * a + sin(42 * r))
            + 0.17 * sin(40 * r)
            + 0.16 * cos(47 * a + 44 * r),
        )
        color = mix(
            color, [1, 0.96, 0.74], sat((r - 0.354 + 0.004 * sin(18 * a)) / 0.052)
        )
        color = mix(color, [0.54, 0.76, 0.21], sat((r - 0.414) / 0.032))
        grid(flesh, tr(vec(x, y, z)), color, vec(x * 2, z * 2), False, flip=side < 0)
    for side in [-1, 1]:
        u, v = uv(80, 26)
        r = 0.000001 + 0.446 * u
        a = 1.47 * side
        grid(
            flesh,
            tr(vec(r * sin(a), (v - 0.5) * 0.219, -r * cos(a))),
            mix([0.97, 0.23, 0.21], [1, 0.94, 0.72], sat((r - 0.35) / 0.06)),
            wrap=False,
            flip=side < 0,
        )
    group = "NonEdible_Core"
    u, v = uv(170, 40)
    a = (u - 0.5) * 2.94
    r = 0.449 - 0.006 * (2 * v - 1) ** 10
    color = mix(
        [0.065, 0.205, 0.071],
        [0.48, 0.68, 0.16],
        sat(
            0.3
            + 0.62 * sin(25 * v + 2 * sin(5 * a) + 0.46 * sin(19 * a + v * 32))
            + 0.16 * sin(88 * v + 17 * a)
        ),
    )
    grid(
        rind,
        tr(vec(r * sin(a), (v - 0.5) * 0.218, -r * cos(a))),
        color,
        vec(u * 4, v),
        False,
        flip=True,
    )
    save(0.93)


def pool(m, x, y, w, h):
    u, v = uv(144, 18)
    a = u * tau
    r = (0.001 + 0.999 * v) * (
        1 + 0.08 * sin(7 * a) + 0.05 * cos(11 * a + 1) + 0.024 * sin(17 * a)
    )
    grid(
        m,
        vec(
            x + w * r * cos(a),
            y + h * r * sin(a),
            0.001 + 0.015 * sqrt(1 - v**6) + 0.002 * sin(5 * a) * v,
        ),
        wrap=True,
        flip=True,
    )


def pop():
    global group
    init("popsicle")
    syrup = mat(
        "Cherry syrup",
        "ad1025",
        0.106,
        "gummy_worm",
        (0.7, 0.61, 0.83, 0.76),
        0.039,
        0.06,
        trans=0.31,
    )
    ice = mat(
        "Cherry ice",
        "e01933",
        0.17,
        "gummy_worm",
        (0.7, 0.61, 0.83, 0.76),
        0.075,
        0.24,
        trans=0.23,
    )
    wood = mat("Birch", "ffdb9f", 0.56, cake, bread, 0.062, 0.15)
    pool(syrup, -0.115, 0, 0.368, 0.304)
    for s in [-1, 1]:
        group = "Edible_Body"
        u, v = uv(76, 68)
        a = u * tau
        b = (v - 0.5) * (pi - 0.0001)
        x = 0.29 * sp(sin(b), 0.33) - 0.115
        y = 0.104 * s + 0.112 * sp(cos(a) * cos(b), 0.49)
        z = 0.087 + 0.081 * sp(sin(a) * cos(b), 0.49) + 0.001 * cos(34 * x + 9 * y)
        grid(
            ice,
            vec(x, y, z),
            mix([0.86, 0.63, 0.73], [1, 1, 1], 0.6 + 0.3 * sin(21 * x + 5 * y)),
            vec(u * 2, v * 2),
        )
        group = "NonEdible_Core"
        ball(
            wood,
            [0.27, 0.105 * s, 0.076],
            [0.197, 0.039, 0.009],
            40,
            32,
            0.35,
            rot("y", 0.09),
        )
    save(0.98)


def apple():
    global group
    init("apple")
    skin = mat(
        "Honeycrisp", "ffffff", 0.26, "plate", (0.154, 0.704, 0.185, 0.78), 0.089, 0.19
    )
    dew = mat("Dew", "fff7eb", 0.07, trans=0.91)
    stem = mat("Twig", "774425", 0.65, cake, bread, 0.15, 0.6)
    leaf = mat("Leaf", "ffffff", 0.37, "grass_blade", None, 0.114, 0.34)
    M = rot("y", 0.126)

    def fruit(a, b):
        h = sin(b)
        r = (
            0.347
            * sp(cos(b), 0.77)
            * (1 + 0.12 * h + 0.024 * sin(5 * a + 0.4) * h**2 + 0.009 * cos(3 * a))
        )
        z = (
            0.331 * h
            - 0.098 * exp(-(((b - pi / 2) / 0.315) ** 2))
            + 0.051 * exp(-(((b + pi / 2) / 0.283) ** 2))
            + 0.008 * sin(5 * a) * h**4 * cos(b) * 3
        )
        return vec(r * cos(a), r * sin(a), z) @ M

    u, v = uv(286, 134)
    a = tau * u
    b = (v - 0.5) * (pi - 0.0001)
    t = (
        0.28
        + 0.22 * sin(7 * a + sin(b * 3))
        + 0.095 * sin(28 * a + 2 * b)
        + 0.09 * cos(65 * a + sin(5 * b))
        + 0.05 * sin(a * 142 + 4 * b)
        + 0.95 * abs(sin(b)) ** 8
        + 0.12 * cos(4 * b + 2 * a)
    )
    c = mix([0.61, 0.024, 0.055], [0.98, 0.136, 0.075], sat(t + 0.16))
    c = mix(c, [1, 0.8, 0.23], sat((t - 0.49) * 1.18))
    grid(skin, fruit(a, b), c, vec(u * 3, v * 1.4))
    for i in range(175):
        a = R(0, tau)
        b = R(-0.45, 1.25)
        r = 0.0016 + 0.008 * R(0, 1) ** 4
        ball(dew, fruit(a, b), r, 10, 7)
    group = "NonEdible_Core"
    t = np.linspace(0, 1, 24)
    tube(
        stem,
        vec(0.066 * t * t, 0, 0.223 + 0.201 * t) @ M,
        0.014 + 0.005 * cos(5 * t),
        14,
    )
    ball(stem, vec(0.066, 0, 0.424) @ M, 0.016)
    u, v = uv(64, 22)
    w = (2 * v - 1) * (0.001 + sin(pi * u) ** 0.73)

    def blade(u, w):
        return (
            vec(
                0.019 - 0.34 * u,
                0.085 * w + 0.04 * sin(4 * u),
                0.319
                + 0.143 * u
                + 0.061 * sin(3.6 * u)
                - 0.037 * abs(w)
                + 0.053 * w
                + 0.003 * sin(33 * u - 5 * abs(w)),
            )
            @ M
        )

    grid(
        leaf,
        blade(u, w),
        mix(
            [0.13, 0.34, 0.042],
            [0.53, 0.72, 0.165],
            0.45 + 0.24 * cos(33 * u - 5 * abs(w)) + 0.19 * w,
        ),
        wrap=False,
        flip=True,
    )
    tube(leaf, blade(t, 0) + 0.002 * Z, 0.003 * (1.1 - t), 7, [0.7, 0.83, 0.32])
    save(0.75)


def cone():
    init("waffle_cone")
    wafer = mat("Waffle", "e69b49", 0.54, cake, bread, 0.125, 0.46)
    ridge = mat("Baked lattice", "ffc677", 0.5, cake, bread, 0.085, 0.24)
    scoop = mat(
        "Vanilla bean", "fff0ce", 0.455, cake, (0.52, 0.54, 0.99, 0.99), 0.085, 0.59
    )
    melt = mat("Melt", "ffe7be", 0.24, cake, bread, 0.039, 0.1)
    chip = mat(
        "Dark chocolate",
        "401e1a",
        0.38,
        "chocolate_bar",
        (0.55, 0.03, 0.99, 0.93),
        0.085,
        0.27,
    )
    M = rot("y", -0.317)

    def shell(a, t, d=0):
        r = 0.005 + t * 0.192 + d
        return vec(0.626 * t, r * cos(a), r * sin(a)) @ M + [-0.49, 0, 0.012]

    u, v = uv(156, 72)
    a = tau * u
    grid(wafer, shell(a, v), st=vec(u * 3, v * 2))
    for s in [-1, 1]:
        for i in range(21):
            t = np.linspace(0.044, 1, 69)
            a = tau * i / 21 + s * 4.6 * np.log(0.32 + t)
            tube(ridge, shell(a, t, 0.001), 0.0015 + 0.005 * t, 7)
    a = np.linspace(0, tau, 151)
    tube(ridge, shell(a, 1), 0.009, 9)
    pool(melt, 0.302, -0.018, 0.203, 0.234)
    center = A([0.248, 0, 0.204])

    def cream(a, b):
        p = vec(cos(a) * cos(b), sin(a) * cos(b), sin(b))
        x, y, z = p.transpose(-1, *range(p.ndim - 1))
        r = (
            0.207
            + 0.006 * sin(9 * x + 7 * y) * cos(13 * z)
            + 0.005 * sin(19 * y + 8 * z) * sin(15 * x)
            + 0.003 * cos(32 * x + 23 * z) * sin(28 * y)
            + 0.002 * sin(61 * x + 35 * y) * cos(46 * z)
        )
        return center + r[..., None] * p

    u, v = uv(192, 105)
    grid(scoop, cream(tau * u, (v - 0.5) * (pi - 0.0001)), st=vec(u * 2, v))
    for i in range(22):
        a = tau * i / 22
        ball(
            scoop,
            center + vec(0.172 * cos(a), 0.172 * sin(a), -0.067),
            R(0.031, 0.055),
            18,
            12,
            0.91,
            noise=0.12,
        )
    for i in range(265):
        a = R(0, tau)
        b = R(-1.05, 1.42)
        p = cream(a, b)
        s = R(0.012, 0.026) if i < 23 else R(0.0008, 0.0023)
        ball(
            chip,
            p - 0.32 * s * unit(p - center),
            A([1, 0.63, 0.81]) * s,
            10,
            7,
            0.43,
            rot("xyz", a, b, 4 * a),
            noise=0.09,
        )
    save(0.98)


def nachos():
    init("nachos")
    corn = mat("Toasted corn", "ffb538", 0.58, "cracker_surface", None, 0.178, 0.65)
    guac = mat("Avocado", "ffffff", 0.41, cake, crumb, 0.154, 0.58)
    tomato = mat("Tomato", "f14321", 0.29, cake, bread, 0.089, 0.24)
    onion = mat("Onion", "f3b2d1", 0.4)
    for i in range(9):
        ang = i * tau / 9 + R(-0.11, 0.11)
        M = rot("z", ang)
        u, v = uv(120, 31)
        a = u * tau
        r = 0.133 / cos(pi / 3 - sqrt(((a + pi / 3) % (tau / 3) - pi / 3) ** 2 + 0.002))
        x = r * cos(a) * v
        y = r * sin(a) * v
        z = (
            0.024
            + 0.012 * i
            + 0.043 * sin(13 * y + 2 * i) * v
            + 0.036 * cos(12 * x + i) * v
            + 0.018 * sin(a * 3) * v
        )
        z += 0.002 * sin(137 * x) * cos(154 * y)
        for k in range(24):
            px = R(-0.12, 0.18)
            py = R(-0.155, 0.155)
            z += R(0.003, 0.016) * exp(
                -((x - px) ** 2 + (y - py) ** 2) / R(0.00003, 0.00033)
            )
        z = np.maximum(0.007, z)
        q = vec(x + 0.207, y, z) @ M
        color = mix(
            [0.85, 0.58, 0.22],
            [1, 1, 1],
            0.63 + 0.28 * sin(35 * x + 4 * i) * cos(20 * y),
        )
        grid(corn, q, color, vec(x * 2, y * 2), flip=True)
        grid(corn, q - 0.007 * Z, color, vec(x * 2, y * 2))
        tube(corn, q[-1] - 0.0035 * Z, 0.0046, 6, [1, 0.83, 0.54])
    ball(
        guac,
        [0, 0, 0.144],
        [0.182, 0.17, 0.087],
        74,
        39,
        0.87,
        c=[0.57, 0.74, 0.19],
        noise=0.089,
    )
    for i in range(112):
        a = R(0, tau)
        r = 0.169 * sqrt(R(0, 1))
        s = R(0.019, 0.044)
        p = vec(
            r * cos(a),
            r * sin(a),
            0.143 + 0.075 * sqrt(1 - (r / 0.17) ** 2) + R(-0.012, 0.013),
        )
        ball(
            guac,
            p,
            s,
            14,
            9,
            0.78,
            c=mix([0.31, 0.56, 0.061], [0.78, 0.86, 0.28], R(0, 1)),
            noise=0.19,
        )
    for i in range(19):
        a = i * 2.4
        r = R(0.032, 0.158)
        s = R(0.014, 0.025)
        ball(
            tomato if i % 3 else onion,
            vec(r * cos(a), r * sin(a), 0.181 + 0.076 * sqrt(1 - (r / 0.17) ** 2)),
            [s, s * 0.82, s * 0.73],
            12,
            8,
            0.32,
            rot("xyz", a * 0.3, 0.4, a),
        )
    save(0.93)


def chocolate():
    global group
    init("choc_eatable")
    cocoa = mat(
        "Tempered chocolate",
        "753d2b",
        0.315,
        "chocolate_bar",
        (0.028, 0.04, 0.18, 0.18),
        0.035,
        0.105,
    )
    cut = mat(
        "Cocoa fracture",
        "8c5139",
        0.51,
        "chocolate_bar",
        (0.57, 0.07, 0.98, 0.98),
        0.15,
        0.55,
    )
    biscuit = mat("Wafer layers", "e6ac68", 0.61, cake, crumb, 0.146, 0.47)
    foil = mat(
        "Embossed foil", "e9e3d8", 0.34, "crumpled_foil", None, 0.072, 0.37, 0.91
    )
    printmat = mat("Colony Crunch", "ffffff", 0.38, "colony_crunch")
    for i in range(12):
        group = "Chunk_%02d" % (i + 1)
        x = (i % 4 - 1.5) * 0.226
        y = (i // 4 - 1) * 0.211
        a = np.linspace(0, tau, 65)
        dx = sp(cos(a), 0.24)
        dy = sp(sin(a), 0.24)

        def ring(r, z):
            grain = 0.001 * sin(17 * a + 3 * i) + 0.0007 * cos(23 * a + i)
            return vec(
                x + (0.111 * r + grain * r) * dx,
                y + (0.103 * r + grain * r) * dy,
                z + grain * 0.41 * r,
            )

        layers = [
            (0.0001, 0.009),
            (0.915, 0.009),
            (0.98, 0.013),
            (0.984, 0.022),
            (0.986, 0.029),
            (0.984, 0.035),
            (0.982, 0.042),
            (0.985, 0.049),
            (0.985, 0.056),
            (0.997, 0.06),
            (1, 0.067),
            (0.974, 0.072),
            (0.88, 0.091),
            (0.845, 0.095),
            (0.795, 0.096),
            (0.73, 0.096),
            (0.69, 0.094),
            (0.644, 0.09),
            (0.597, 0.089),
            (0.001, 0.089),
        ]
        for l, h, m in [
            (0, 3, cocoa),
            (3, 4, biscuit),
            (4, 5, cut),
            (5, 6, biscuit),
            (6, 7, cut),
            (7, 8, biscuit),
            (8, 19, cocoa),
        ]:
            q = A([ring(r, z) for r, z in layers[l : h + 1]])
            u, v = uv(64, h - l)
            grid(m, q, st=vec(u * 3, v * (0.22 if m != cocoa else 1)))
    group = "Wrapper_Shell"

    # Sample the folded sheet as deltas from its closed rest pose.
    def band(kind, n, k):
        u, v = uv(n, k)

        def shape(t):
            x = (u - 0.5) * 0.95
            if kind == "paper":
                x *= 0.944
            f = sat((t - 0.035) / 0.916)
            f = f * f * (3 - 2 * f)
            crinkle = (
                0.0021 * sin(65 * x + 4 * sin(5 * v + 9 * x) + 7 * t)
                + 0.0015 * cos(93 * x - 21 * v + 3 * t + sin(15 * x + 9 * v))
                + 0.0011 * sin(141 * x + 36 * v + sin(30 * x + 12 * v))
            )
            edge = abs(2 * u - 1) ** 10
            if kind == "base":
                crinkle = (
                    0.0021 * sin(83 * x + 7 * sin(8 * v))
                    + 0.0015 * cos(127 * x - 32 * v)
                    + 0.0011 * sin(171 * x + 55 * v)
                )
                y = -0.349 + 0.678 * v
                return vec(
                    x,
                    y,
                    0.003
                    + 0.26 * crinkle
                    + 0.0013 * cos(8 * x + 15 * v)
                    + edge * (0.001 + 0.002 * sin(215 * x)) ** 2,
                )
            if kind == "spine":
                return vec(
                    x,
                    0.329
                    + 0.02 * sin(pi * v) * (1 - 0.94 * f)
                    + 0.001 * sin(154 * x) * sin(pi * v),
                    0.003 + v * (0.104 - 0.094 * f) + crinkle * v * 0.35,
                )
            r = 0.41 * v
            if kind == "paper":
                r = 0.009 + 0.345 * v
            theta = (
                pi * f
                + 0.46 * sin(pi * f) * (v - 0.36)
                + 0.092 * sin(pi * f) * sin(9 * x + 5 * v)
            )
            wobble = crinkle * (0.7 + edge * 1.25) + 0.004 * edge * sin(42 * v + 39 * x)
            if kind == "paper":
                wobble = (
                    0.00068 * sin(48 * x + 4 * sin(5 * v + 9 * x) + 7 * t)
                    + 0.00041 * cos(93 * x - 21 * v + 3 * t)
                    + 0.007
                )
            if kind == "top":
                wobble *= 0.78
            fade = sat(8 * v) if kind != "paper" else 1
            y = 0.329 - r * cos(theta) + wobble * sin(theta) * fade
            z = (
                0.107
                - 0.098 * f
                + r * sin(theta)
                + wobble * cos(theta) * fade
                + 0.004 * f
            )
            return vec(x + 0.009 * sin(9 * v + 4 * t) * f * v, y, np.maximum(0.001, z))

        frames = [shape(t) for t in np.linspace(0, 1, 25)]
        m = printmat if kind == "paper" else foil
        grid(
            m,
            frames[0],
            st=vec(u, v) if kind == "paper" else vec(u * 2, v),
            wrap=False,
            targets=frames[1:],
            flip=kind in ("top", "paper"),
        )

    for kind, n, k in [
        ("base", 78, 34),
        ("spine", 78, 9),
        ("top", 86, 30),
        ("paper", 86, 30),
    ]:
        band(kind, n, k)
    save([0.95, 0.698, 0.116], True)


if __name__ == "__main__":
    for f in (donut, melon, pop, apple, cone, nachos, chocolate):
        f()
