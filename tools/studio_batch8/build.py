import io
import json
import random
import struct
import sys
from pathlib import Path

import numpy as np
from numpy import cos, pi, sin, sqrt
from PIL import Image
from scipy.ndimage import gaussian_filter
from scipy.spatial.transform import Rotation

src = Path(sys.argv[1])
out = Path("batch8/out")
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
                    "popular_everyday_items_concept_sheet"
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
        a = A(im.convert("L").resize((384, 384)), float)
        a -= gaussian_filter(a, 23)
        a /= max(2, a.std())
        a = np.block([[a, a[:, ::-1]], [a[::-1], a[::-1, ::-1]]])
        t = np.clip(0.89 + strength * a, 0.28, 1)
        p["baseColorTexture"] = tex(Image.fromarray(np.uint8(t * 255)).convert("RGB"))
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
    # Convert authoring Z-up to glTF Y-up. Keep all animated groups in the same coordinate system.
    allp = np.vstack(
        [d["POSITION"] for g in groups.values() for a in g.values() for d, f in a]
    )
    lo = allp.min(0)
    hi = allp.max(0)
    scale = span / max((hi - lo)[:2])
    center = (hi + lo) / 2
    center[2] = lo[2]

    def axis(a):
        return a[:, [0, 2, 1]] * [1, 1, -1]

    if anim:
        clip = dict(name="Idle", channels=[], samplers=[])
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
        for m, parts in g.items():
            off = np.cumsum([0] + [len(d["POSITION"]) for d, f in parts])
            prim = dict(
                material=int(m),
                indices=acc(
                    np.concatenate([f + o for (d, f), o in zip(parts, off)]), "i"
                ),
                attributes={},
            )
            mesh["primitives"].append(prim)
            for k in parts[0][0]:
                a = np.vstack(
                    [d[k] if k in d else np.ones_like(d["POSITION"]) for d, f in parts]
                )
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
        if "targets" in prim:
            count = len(prim["targets"])
            mesh["weights"] = [0] * count
            weights = np.eye(count + 1)[:, 1:]
            channel(
                "weights",
                np.linspace(0, 2.5, count + 2),
                np.vstack([weights, weights[:1]]).ravel(),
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


def solid(m, p, size, M=None, e=0.17, n=24, h=14, c=None):
    if e > 0.22:
        ball(m, p, A(size) / 2, n, h, e, M, c)
        return
    half = A(size) / 2
    radius = min(half) * 0.19
    if M is None:
        M = np.eye(3)
    for i in range(3):
        a, b = (i + 1) % 3, (i + 2) % 3

        def edge(k):
            x = half[k]
            l = x - radius
            return [-x, -x + radius * 0.48, -l, 0, l, x - radius * 0.48, x]

        u, v = np.meshgrid(edge(a), edge(b))
        for sign in [-1, 1]:
            q = (
                u[..., None] * np.eye(3)[a]
                + v[..., None] * np.eye(3)[b]
                + sign * half[i] * np.eye(3)[i]
            )
            core = np.clip(q, -half + radius, half - radius)
            q = core + unit(q - core) * radius
            grid(m, q @ M + p, wrap=False, flip=sign < 0, st=vec(u, v) * 4)


def turn(m, p, profile, M=np.eye(3), n=64, e=1, ratio=1, rib=0, c=None):
    a = np.linspace(0, tau, n + 1)
    h, r = A(profile).T[:, :, None]
    r = r * (1 + rib * cos(a * int(n / 4)))
    grid(m, vec(r * sp(cos(a), e), ratio * r * sp(sin(a), e), h) @ M + p, c)


def disk(m, p, r, h, M=np.eye(3), n=40):
    d = min(r, h) * 0.12
    turn(
        m,
        p,
        [
            (-h / 2, 0.00001),
            (-h / 2, r - d),
            (-h / 2 + d, r),
            (h / 2 - d, r),
            (h / 2, r - d),
            (h / 2, 0.00001),
        ],
        M,
        n,
    )


def ring(m, p, r, w, M=np.eye(3), ratio=1, e=1, n=56):
    a = np.linspace(0, tau, n)
    tube(m, vec(r * sp(cos(a), e), ratio * r * sp(sin(a), e), 0) @ M + p, w, 10)


def emit(m, col, strength):
    d = j["materials"][m]
    d["emissiveFactor"] = col
    d.setdefault("extensions", {})["KHR_materials_emissive_strength"] = dict(
        emissiveStrength=strength
    )
    j.setdefault("extensionsUsed", []).append(
        "KHR_materials_emissive_strength"
    ) if "KHR_materials_emissive_strength" not in j.get("extensionsUsed", []) else None


def alpha(m, a):
    j["materials"][m]["alphaMode"] = "BLEND"
    j["materials"][m]["pbrMetallicRoughness"]["baseColorFactor"][3] = a


def hardware(name, color, rough=0.39, metal=0.84):
    return mat(
        name,
        color,
        rough,
        "backyard_hardware",
        (0.05, 0.05, 0.46, 0.46),
        0.155,
        0.21,
        metal,
    )


def rubber(name="Graphite rubber", color="27282b"):
    return mat(name, color, 0.63, "rubber_toys", (0.06, 0.06, 0.41, 0.42), 0.09, 0.32)


def start(name):
    global group
    init(name)
    group = "Prop"


def earbuds():
    start("earbuds")
    shell = mat(
        "Dusty basalt",
        "424349",
        0.54,
        "plate",
        (0.053, 0.033, 0.195, 0.136),
        0.054,
        0.16,
    )
    # Break up the shell with a fine stippled finish over the photographic grain.
    gr = rng.normal(size=(768, 768))
    dy, dx = np.gradient(gaussian_filter(gr, 0.65))
    j["materials"][shell]["normalTexture"] = tex(
        Image.fromarray(np.uint8(127.5 + 127.5 * unit(vec(dx * 0.36, dy * 0.36, 1))))
    )
    soft = rubber()
    tip = mat("Silicone", "171719", 0.54)
    seam = mat("Inset", "0a0b0e", 0.56)
    trim = hardware("Gunmetal", "696869")
    led = mat("Amber", "ff9416")
    emit(led, [1, 0.28, 0.013], 4)
    turn(
        shell,
        [0, 0, 0],
        [
            (0, 0.01),
            (0, 0.31),
            (0.01, 0.365),
            (0.049, 0.401),
            (0.12, 0.42),
            (0.19, 0.42),
            (0.206, 0.41),
        ],
        n=96,
        e=0.69,
        ratio=0.51,
    )
    u, v = uv(100, 56)
    x, y = 2 * u - 1, 2 * v - 1
    r = np.maximum(abs(x), abs(y))
    scale = r / np.maximum(
        1e-10, (abs(x) ** (2 / 0.69) + abs(y) ** (2 / 0.69)) ** (0.69 / 2)
    )
    x = 0.41 * x * scale
    y = 0.2091 * y * scale
    dist = np.hypot(abs(x) - 0.19, y)
    grid(soft, vec(x, y, 0.206 - 0.063 * sat((0.131 - dist) / 0.04) ** 1.3), wrap=False)
    ring(soft, [0, 0, 0.205], 0.396, 0.009, ratio=0.50, e=0.69)
    solid(soft, [0, -0.209, 0.193], [0.27, 0.025, 0.036], e=0.5)
    disk(led, [0, -0.216, 0.123], 0.008, 0.007, rot("x", pi / 2))
    disk(trim, [0, 0.18, 0.217], 0.032, 0.49, rot("y", pi / 2))
    L = rot("x", 1.22)
    O = A([0, 0.18, 0.22]) + 0.196 * L[1]
    turn(
        shell,
        O,
        [
            (-0.122, 0.001),
            (-0.119, 0.24),
            (-0.09, 0.35),
            (-0.05, 0.397),
            (-0.004, 0.417),
            (0.001, 0.412),
            (0.001, 0.001),
        ],
        L,
        88,
        0.69,
        0.5,
    )
    ring(soft, O + 0.003 * L[2], 0.391, 0.009, L, 0.50, 0.69)
    for sign in (-1, 1):
        x = 0.19 * sign
        disk(soft, O + x * X + 0.003 * L[2], 0.131, 0.012, L)
        disk(seam, O + x * X + 0.009 * L[2], 0.112, 0.004, L)
        ring(shell, O + x * X + 0.012 * L[2], 0.118, 0.005, L)
        disk(seam, [x, 0, 0.147], 0.09, 0.009)
        ring(soft, [x, 0, 0.213], 0.132, 0.007)
        for t in [-1, 1]:
            disk(trim, [x + t * 0.032, 0.012, 0.156], 0.01, 0.008)
    for P, M in [
        (A([-0.19, 0, 0.243]), rot("x", 0.22)),
        (A([0.203, -0.415, 0.113]), rot("xy", 1.42, 0.54) @ rot("z", -1.36)),
    ]:
        turn(
            soft,
            P,
            [
                (-0.084, 0.028),
                (-0.07, 0.076),
                (-0.036, 0.105),
                (0.006, 0.112),
                (0.048, 0.103),
                (0.074, 0.081),
                (0.077, 0.001),
            ],
            M,
        )
        turn(
            tip,
            P,
            [
                (-0.18, 0.025),
                (-0.18, 0.035),
                (-0.17, 0.059),
                (-0.149, 0.072),
                (-0.118, 0.077),
                (-0.107, 0.072),
                (-0.12, 0.063),
                (-0.125, 0.04),
                (-0.081, 0.038),
            ],
            M,
        )
        disk(seam, P + 0.077 * M[2], 0.082, 0.011, M)
        disk(shell, P + 0.083 * M[2], 0.077, 0.009, M)
        ring(trim, P + 0.084 * M[2], 0.078, 0.002, M)
        for t in range(3):
            disk(
                seam,
                P + 0.089 * M[2] + 0.054 * M[0] + (t - 1) * 0.009 * M[1],
                0.0034,
                0.002,
                M,
                12,
            )
        for t in [-1, 1]:
            ball(seam, P + 0.106 * t * M[0], [0.009] * 3)
    save(0.77)


def bottle():
    start("water_bottle")
    teal = mat(
        "Powder coat",
        "37828a",
        0.44,
        "plate",
        (0.835, 0.69, 0.94, 0.79),
        0.049,
        0.103,
        0.38,
    )
    steel = hardware("Brushed rim", "ced0cc", 0.32)
    cap = rubber()
    seal = mat("Gasket", "131417")
    M = rot("y", pi / 2)
    P = A([0, 0, 0.185])
    turn(
        teal,
        P,
        [
            (-0.392, 0.001),
            (-0.392, 0.119),
            (-0.381, 0.142),
            (-0.36, 0.17),
            (-0.34, 0.181),
            (-0.31, 0.185),
            (0.39, 0.185),
            (0.409, 0.182),
            (0.42, 0.17),
            (0.42, 0.001),
        ],
        M,
        104,
    )
    turn(
        steel,
        P,
        [
            (0.369, 0.184),
            (0.371, 0.187),
            (0.411, 0.187),
            (0.424, 0.18),
            (0.428, 0.157),
            (0.422, 0.148),
            (0.422, 0.001),
        ],
        M,
        88,
    )
    for x, r, h, m in [
        (-0.393, 0.133, 0.045, steel),
        (-0.42, 0.135, 0.018, seal),
        (-0.464, 0.147, 0.083, cap),
        (-0.509, 0.134, 0.014, seal),
    ]:
        disk(m, P + x * X, r, h, M, 80)
    for a in np.linspace(0, tau, 66, endpoint=False):
        solid(
            cap,
            P - 0.463 * X + 0.147 * (cos(a) * Y + sin(a) * Z),
            [0.066, 0.005, 0.003],
            rot("x", a - pi / 2),
            0.5,
            8,
            6,
        )
    a = np.linspace(0, pi, 42)
    D = unit(Z + 0.46 * Y)
    loop = P - 0.51 * X + cos(a)[:, None] * 0.11 * D - sin(a)[:, None] * 0.161 * X
    t = np.linspace(0, tau, 17)[:, None]
    b = np.cross(X, D)
    grid(
        cap,
        A(
            [
                p
                + sp(cos(t), 0.43) * b * 0.035
                + sp(sin(t), 0.43) * 0.018 * unit(np.cross(d, b))
                for p, d in zip(loop, np.gradient(loop, axis=0))
            ]
        ),
    )
    for _ in range(94):
        a = R(0, tau)
        x = R(-0.31, 0.35)
        ball(
            steel,
            P + x * X + 0.1848 * (cos(a) * Y + sin(a) * Z),
            [R(0.002, 0.021), R(0.00025, 0.0016), 0.00042],
            8,
            5,
            0.76,
            rot("z", R(-1, 1)) @ rot("x", a - pi / 2),
        )
    save(1.06)


def keychain():
    import shapely as sh
    import mapbox_earcut as ear

    start("keychain")
    steel = hardware("Nickel", "cec6b6")
    brass = hardware("Aged brass", "ddb16d")
    dark = hardware("Oxide", "735434", 0.58, 0.58)
    fob = rubber("Moulded scarlet", "c63b32")
    wire = hardware("Spring steel", "999da2", 0.3)
    a = np.linspace(-0.6, 3.86 * pi, 193)
    tube(
        wire,
        vec(
            0.178 * cos(a), 0.178 * sin(a) + 0.216, 0.077 + 0.046 * sin(a) + 0.0036 * a
        ),
        0.011,
        14,
    )

    def extrude(poly, m, height, bevel):
        layers = [
            (-height / 2, -bevel),
            (-height / 2 + bevel, 0),
            (height / 2 - bevel, 0),
            (height / 2, -bevel),
        ]

        def curves(offset):
            q = poly.buffer(offset, join_style=2) if offset else poly
            return [A(r.coords)[:-1] for r in [q.exterior, *q.interiors]]

        contours = curves(-bevel)
        for z in [-height / 2, height / 2]:
            v = np.vstack(contours)
            f = ear.triangulate_float64(
                v, np.uint32(np.cumsum(list(map(len, contours))))
            )
            data = dict(
                POSITION=at(np.c_[v, np.full(len(v), z)]),
                NORMAL=np.tile(np.sign(z) * M[2], (len(v), 1)),
                TEXCOORD_0=v * 4,
                TANGENT=np.tile([*M[0], np.sign(z)], (len(v), 1)),
            )
            groups.setdefault(group, {}).setdefault(m, []).append(
                (data, f if z > 0 else f[::-1])
            )
        for i, r in enumerate(contours):
            rows = []
            for z, b in layers:
                line = curves(b)[i]
                d = np.linalg.norm(line[:, None] - r[None], axis=2)
                line = line[d.argmin(0)]
                rows.append(at(np.c_[line, np.full(len(r), z)]))
            Q = A(rows)
            grid(m, np.concatenate([Q, Q[:, :1]], axis=1))

    for i, (angle, m, h) in enumerate(
        [
            (-1.16, brass, 0.025),
            (-0.41, steel, 0.052),
            (0.29, brass, 0.078),
            (1.11, fob, 0.099),
        ]
    ):
        M = rot("x", np.arctan((h - 0.013) / (0.54 if i < 3 else 0.34))) @ rot(
            "z", angle
        )
        O = A([0.178 * sin(angle), 0.216 - 0.178 * cos(angle), h])

        def at(a):
            return A(a) @ M + O

        hole = sh.Point(0, 0).buffer(0.034, quad_segs=10)
        if i == 3:
            shape = sh.box(-0.004, -0.227, 0.004, -0.04).buffer(0.135)
            extrude(shape - hole, m, 0.049, 0.009)
            border = shape.buffer(-0.023)
            line = A(border.exterior.coords)
            tube(m, at(np.c_[line, np.full(len(line), 0.025)]), 0.007)
            ring(dark, at([0, 0, 0.025]), 0.038, 0.004, M)
            continue
        bow = sh.Polygon(
            [
                (-0.105, -0.086),
                (-0.105, 0.016),
                (-0.052, 0.071),
                (0.051, 0.071),
                (0.105, 0.016),
                (0.105, -0.086),
                (0.063, -0.146),
                (-0.063, -0.146),
            ]
        ).buffer(0.012)
        teeth = [(0.046, -0.196)]
        for n in range(7):
            y = -0.211 - 0.041 * n
            teeth.extend(
                [(0.046, y), (0.046 - R(0.009, 0.029), y - 0.018), (0.046, y - 0.034)]
            )
        blade = sh.Polygon(
            [
                (-0.048, -0.116),
                (0.048, -0.116),
                (0.048, -0.162),
                (0.065, -0.17),
                (0.065, -0.191),
                *teeth,
                (0.032, -0.502),
                (-0.011, -0.554),
                (-0.048, -0.531),
            ]
        )
        extrude((bow | blade) - hole, m, 0.024, 0.002)
        ring(m, at([0, 0, 0.013]), 0.04, 0.003, M)
        border = A(bow.buffer(-0.011).exterior.coords)
        tube(m, at(np.c_[border, np.full(len(border), 0.013)]), 0.003)
        for x, w, l in [
            (-0.028, 0.012, 0.365),
            (-0.006, 0.006, 0.349),
            (0.008, 0.005, 0.322),
        ]:
            solid(m, at([x, -0.154 - l / 2, 0.014]), [w, l, 0.009], M, 0.29, 12, 8)
        for t in range(16):
            solid(
                dark,
                at([R(-0.08, 0.08), R(-0.115, -0.052), 0.012]),
                [0.001, R(0.002, 0.018), 0.0003],
                rot("z", R(-1, 1)) @ M,
                0.7,
                8,
                5,
            )
    save(0.85)


def fries():
    global group
    start("french_fries")
    group = "NonEdible_Core"
    paper = mat(
        "Greaseproof paper",
        "fff5db",
        0.68,
        "crayon_wax",
        (0.1, 0.1, 0.35, 0.35),
        0.044,
        0.08,
    )
    plaid = mat("Two colour gingham", "ffffff", 0.65)
    u, v = uv(511, 511)
    d, s = (u + v) * 4, (u - v) * 4
    a, b = abs(d - np.round(d)), abs(s - np.round(s))
    f = (
        (a < 0.24) * 0.35
        + (b < 0.24) * 0.35
        + ((abs(a - 0.29) < 0.025) | (abs(b - 0.29) < 0.025)) * 0.65
    )
    j["materials"][plaid]["pbrMetallicRoughness"]["baseColorTexture"] = tex(
        Image.fromarray(
            np.uint8(mix([250, 240, 213], [174, 19, 24], sat(f)) * 255 / 255)
        )
    )

    def corners(t):
        x = 0.32 + 0.112 * t
        y = 0.172 + 0.088 * t
        z = 0.007 + 0.174 * t
        return A([[-x, -y, z], [x, -y, z], [x, y, z], [-x, y, z], [-x, -y, z]])

    solid(paper, [0, 0, 0.005], [0.644, 0.347, 0.01])
    for i in range(4):
        u, v = uv(32, 10)

        def edge(t):
            A0, B0 = corners(t)[i : i + 2]
            return mix(A0, B0, u[0])

        q = A([edge(t) for t in v[:, 0]])
        q[:, :, 2] += 0.039 * (2 * u - 1) ** 4 * v
        D = unit(np.cross(q[0, 1] - q[0, 0], q[-1, 0] - q[0, 0]))
        grid(
            plaid,
            q,
            st=vec((u - 0.5) * (1.27 if i % 2 == 0 else 0.78), v * 0.31),
            wrap=False,
        )
        grid(paper, q - 0.004 * D, wrap=False, flip=True)
        tube(paper, q[-1] - 0.002 * D, 0.003)
    group = "Edible_Body"
    potato = mat(
        "Fried potato",
        "ffce67",
        0.51,
        "golden_sponge",
        (0.03, 0.51, 0.47, 0.98),
        0.09,
        0.17,
    )
    salt = mat("Sea salt", "fff9e0", 0.44)

    def fry(P, l, M):
        u, v = uv(16, 22)
        a = tau * u
        w = R(0.018, 0.027)
        r = w * (1 + 0.07 * sin(v * 11 + a * 2) + 0.033 * cos(21 * v - a * 3))
        r *= np.interp(
            v, [0, 0.044, 0.09, 0.91, 0.956, 1], [0.001, 0.86, 1, 1, 0.86, 0.001]
        )
        q = vec(
            l * (v - 0.5),
            r * sp(cos(a), 0.36) + 0.009 * sin(v * 7),
            r * sp(sin(a), 0.36) + 0.013 * cos(v * 5),
        )
        heat = sat(
            0.09 + 0.56 * abs(2 * v - 1) ** 6 + 0.12 * sin(6 * a + 3 * v) + R(0, 0.26)
        )
        grid(potato, P + q @ M, mix([1, 1, 1], [0.76, 0.43, 0.21], heat))
        for k in range(5):
            p = q[rng.integers(2, 21), rng.integers(2, 7)]
            solid(
                salt,
                P + p @ M,
                [R(0.002, 0.0045)] * 3,
                rot("xz", R(0, 3), R(0, 3)),
                0.35,
                6,
                4,
            )

    for layer in range(5):
        for k in range(7 - layer // 2):
            x = (-1) ** k * R(0.043, 0.107)
            y = (k - 3 + layer // 4) * 0.042
            fry(
                A([x, y, 0.044 + layer * 0.052 + R(-0.008, 0.01)]),
                R(0.29, 0.421),
                rot(
                    "xyz",
                    R(-0.67, 0.67),
                    R(-0.14, 0.14),
                    R(-0.09, 0.09) if layer < 3 else R(-0.32, 0.32),
                ),
            )
    for i in range(8):
        fry(
            A([R(-0.16, 0.16), R(-0.116, 0.116), 0.286 + i * 0.005]),
            R(0.304, 0.425),
            rot("xyz", R(-0.54, 0.54), R(-0.36, 0.36), R(-1.14, 1.14)),
        )
    fry(A([0.181, -0.354, 0.035]), 0.312, rot("z", 0.25))
    for _ in range(23):
        solid(
            salt,
            [R(-0.11, 0.39), R(-0.406, -0.301), 0.002],
            [0.004] * 3,
            e=0.48,
            n=6,
            h=4,
        )
    save(0.88)


def coffee():
    global group
    start("iced_coffee")
    group = "NonEdible_Core"
    pet = mat("Clear PET", "e8f3fa", 0.18, trans=0.72)
    alpha(pet, 0.39)
    edge = mat("Rolled lip", "f6eee5", 0.1, trans=0.87)
    alpha(edge, 0.29)
    sleeve = mat(
        "Kraft", "c89965", 0.69, "crayon_wax", (0.04, 0.04, 0.43, 0.41), 0.018, 0.065
    )
    straw = mat("Pine straw", "075636", 0.34)
    P = A([0.084, 0.04, 0.213])
    M = rot("y", pi / 2 + 0.154)
    turn(
        pet,
        P,
        [(-0.293, 0.237), (-0.28, 0.234), (0.25, 0.151), (0.258, 0.145), (0.26, 0.001)],
        M,
        100,
    )
    turn(
        edge,
        P,
        [
            (-0.324, 0.001),
            (-0.324, 0.175),
            (-0.318, 0.183),
            (-0.318, 0.212),
            (-0.33, 0.219),
            (-0.327, 0.242),
            (-0.316, 0.247),
            (-0.289, 0.247),
            (-0.286, 0.235),
        ],
        M,
        96,
    )
    for d, r in [
        (-0.327, 0.223),
        (-0.312, 0.246),
        (-0.29, 0.245),
        (0.25, 0.15),
        (0.221, 0.156),
        (-0.249, 0.229),
        (-0.222, 0.225),
        (-0.19, 0.22),
        (-0.158, 0.215),
    ]:
        ring(edge, P + d * M[2], r, 0.004, M, n=92)
    turn(
        sleeve,
        P,
        [
            (-0.131, 0.213),
            (-0.132, 0.221),
            (-0.13, 0.223),
            (0.147, 0.179),
            (0.15, 0.177),
            (0.15, 0.169),
        ],
        M,
        448,
        rib=0.009,
    )
    turn(
        straw,
        P,
        [
            (-0.635, 0.015),
            (-0.635, 0.021),
            (0.094, 0.021),
            (0.094, 0.015),
            (-0.635, 0.015),
        ],
        rot("x", 0.13) @ M,
        40,
    )
    group = "Edible_Body"
    brew = mat(
        "Iced roast",
        "ae6231",
        0.23,
        "spilled_cola",
        (0.02, 0.04, 0.38, 0.46),
        0.14,
        0.09,
        trans=0.12,
    )
    ice = mat("Meltwater", "e9ddc6", 0.12, trans=0.89)
    alpha(ice, 0.78)
    u, v = uv(80, 34)
    d = -0.299 + 0.539 * v
    r = 0.18 - 0.158 * d
    a = pi * (u - 0.5) * 0.94
    q = vec(r * cos(a), r * sin(a), d) @ M + P
    col = mix(
        [0.58, 0.42, 0.34],
        [1, 1, 1],
        sat(
            0.52
            + 0.29 * sin(13 * u - 8 * v + 2 * cos(7 * v))
            + 0.24 * cos(22 * u + 7 * v)
        ),
    )
    grid(brew, q, col, wrap=False)
    grid(
        brew,
        np.stack([q[:, 0], q[:, -1]]),
        np.stack([col[:, 0], col[:, -1]]),
        wrap=False,
    )
    for k in (0, -1):
        center = (q[k, 0] + q[k, -1]) / 2
        grid(
            brew,
            np.stack([q[k], mix(q[k], center, 0.999)]),
            np.stack([col[k], col[k]]),
            wrap=False,
        )
    for i in range(9):
        solid(
            ice,
            P
            + [-0.196 + 0.092 * (i // 3), 0.102 * (i % 3 - 1), 0.034 + R(-0.02, 0.029)],
            [0.104] * 3,
            rot("xyz", R(0, 1), R(0, 1), R(0, 1)),
            0.37,
        )
    u, v = uv(140, 30)
    a = tau * u
    r = (
        1 + 0.092 * sin(7 * a) + 0.099 * sin(5 * a + 2) + 0.063 * cos(13 * a)
    ) * np.maximum(v, 0.0001)
    swirl = (
        0.56
        + 0.19 * sin(7 * a + 19 * r + sin(8 * a + 3 * r) * 1.76)
        + 0.18 * sin(5 * a + 23 * r)
    )
    q = vec(
        -0.21 + 0.342 * r * cos(a),
        -0.085 + 0.31 * r * sin(a),
        0.004 + 0.018 * sqrt(1 - v**18),
    )
    grid(brew, q, mix([0.59, 0.38, 0.24], [1, 1, 1], swirl), flip=True)
    for k in range(17):
        a = R(0, tau)
        ball(
            brew,
            [-0.21 + 0.363 * cos(a), -0.085 + 0.332 * sin(a), 0.005],
            [R(0.012, 0.045), R(0.01, 0.035), 0.007],
            18,
            9,
            noise=0.063,
        )
    for x, y in [(-0.391, -0.151), (-0.292, -0.252), (0.024, -0.281), (-0.462, 0.077)]:
        solid(
            ice,
            [x, y, 0.066],
            [0.101, 0.104, 0.107],
            rot("xyz", 0.11, 0.14, R(0, 3)),
            0.41,
            36,
            20,
        )
    save(0.963)


def truck():
    start("dump_truck")
    yellow = mat(
        "Ochre enamel",
        "ffb925",
        0.48,
        "backyard_hardware",
        (0.06, 0.06, 0.48, 0.46),
        0.106,
        0.18,
        0.18,
    )
    bare = hardware("Exposed steel", "b4aca0")
    iron = hardware("Cast iron", "494544", 0.49)
    tire = rubber("Sandground tread", "383431")
    glass = mat("Smoked glazing", "233137", 0.2, metal=0.46)
    lamp = mat("Headlamps", "ffdfa5", 0.24, metal=0.36)
    rust = mat("Oxidation", "714226", 0.68)

    def panel(p, size, M=np.eye(3), m=yellow, chips=10):
        solid(m, p, size, M, 0.105, 32, 16)
        for _ in range(chips):
            a, b, c = rng.permutation(3)
            if size[c] > size[b]:
                c, b = b, c
            x = np.zeros(3)
            x[a] = R(-0.388, 0.388)
            x[b] = rng.choice([-1, 1]) * R(0.354, 0.47)
            x[c] = rng.choice([-1, 1]) * 0.5
            d = np.ones(3) * 0.0008
            d[a] = R(0.002, 0.013)
            d[b] = R(0.001, 0.004)
            ball(
                bare if R(0, 1) < 0.71 else rust,
                x * size @ M + p,
                d,
                8,
                5,
                0.64,
                M,
                noise=0.19,
            )

    panel([0, 0, 0.219], [0.925, 0.337, 0.113], m=iron)
    panel([-0.294, 0, 0.357], [0.376, 0.41, 0.186], chips=62)
    panel([-0.218, 0, 0.507], [0.215, 0.379, 0.187], chips=27)
    panel([-0.22, 0, 0.609], [0.26, 0.411, 0.029], chips=27)
    panel([-0.331, 0, 0.52], [0.015, 0.332, 0.126], m=glass, chips=0)
    panel([-0.343, 0, 0.52], [0.018, 0.013, 0.13], chips=0)
    panel([-0.486, 0, 0.36], [0.019, 0.365, 0.158], m=iron)
    for z in np.linspace(0.303, 0.419, 7):
        solid(tire, [-0.501, 0, z], [0.018, 0.34, 0.012])
    panel([-0.486, 0, 0.242], [0.098, 0.495, 0.055], m=iron)
    for side in (-1, 1):

        def at(x, y, z):
            return A([x, side * y, z])

        for x, w in [(-0.255, 0.095), (-0.161, 0.059)]:
            panel(at(x, 0.192, 0.52), [w, 0.012, 0.119], m=glass, chips=0)
        panel(at(-0.183, 0.208, 0.417), [0.047, 0.008, 0.009], m=iron, chips=0)
        disk(lamp, at(-0.502, 0.188, 0.302), 0.024, 0.019, rot("y", pi / 2))
        panel(at(0.011, 0.18, 0.205), [0.143, 0.087, 0.136], m=iron)
        for x in [-0.031, 0.053]:
            panel(at(x, 0.18, 0.205), [0.016, 0.097, 0.146], m=bare, chips=0)
        for x in [-0.31, 0.315]:
            M = rot("x", -side * pi / 2)
            C = at(x, 0.208, 0.153)
            turn(
                tire,
                C,
                [
                    (-0.066, 0.069),
                    (-0.067, 0.118),
                    (-0.052, 0.14),
                    (0.053, 0.14),
                    (0.068, 0.121),
                    (0.068, 0.085),
                    (0.057, 0.071),
                    (-0.066, 0.069),
                ],
                M,
                56,
            )
            for a in np.linspace(0, tau, 26, endpoint=False):
                for half in [-1, 1]:
                    D = rot("y", a)
                    solid(
                        tire,
                        C + 0.144 * D[2] + half * 0.031 * Y,
                        [0.026, 0.068, 0.019],
                        rot("z", half * 0.32) @ D,
                        0.29,
                        12,
                        8,
                    )
            disk(iron, C, 0.088, 0.118, M)
            ring(yellow, C + 0.065 * M[2], 0.077, 0.009, M)
            disk(yellow, C + 0.062 * M[2], 0.069, 0.009, M)
            disk(iron, C + 0.071 * M[2], 0.039, 0.023, M)
            disk(bare, C + 0.084 * M[2], 0.018, 0.009, M, 8)
            for a in np.linspace(0, tau, 6, endpoint=False):
                disk(
                    bare,
                    C + 0.071 * M[2] + 0.052 * (X * sin(a) + Z * cos(a)),
                    0.007,
                    0.011,
                    M,
                    6,
                )
    B = rot("y", 0.265)
    C = A([0.209, 0, 0.422])

    def bed(x, y, z, size, chips=14):
        panel(C + A([x, y, z]) @ B, size, B, chips=chips)

    bed(0, 0, 0, [0.612, 0.446, 0.035])
    bed(-0.293, 0, 0.134, [0.034, 0.462, 0.284])
    bed(-0.385, 0, 0.266, [0.215, 0.495, 0.029], 39)
    bed(0.297, 0, 0.118, [0.026, 0.451, 0.242])
    for side in [-1, 1]:
        bed(0, side * 0.223, 0.126, [0.61, 0.028, 0.247], 64)
        bed(0, side * 0.239, 0.235, [0.633, 0.032, 0.029], 34)
        bed(0, side * 0.239, 0.033, [0.614, 0.028, 0.03], 24)
        for x in [-0.284, -0.096, 0.096, 0.284]:
            bed(x, side * 0.239, 0.133, [0.027, 0.026, 0.201], 11)
        disk(
            iron,
            C + A([0.214, 0.247 * side, 0.026]) @ B,
            0.022,
            0.026,
            rot("x", pi / 2),
        )
        tube(
            iron,
            A([[0.22, side * 0.113, 0.29], [0.015, side * 0.113, 0.457]]),
            0.022,
            14,
        )
    save(1.02)


def fire():
    global group
    start("wallup04")
    group = "Scorched earth"
    char = mat(
        "Charcoal", "40322e", 0.89, "spilled_cola", (0.02, 0.51, 0.44, 0.95), 0.24, 0.63
    )
    coal = mat(
        "Anthracite",
        "211e20",
        0.84,
        "backyard_hardware",
        (0.05, 0.05, 0.48, 0.48),
        0.23,
        0.61,
    )
    ember = mat("Clinker", "fb3b02", 0.72)
    emit(ember, [1, 0.061, 0.001], 1.28)
    spark = mat("Sparks", "ffae30")
    emit(spark, [1, 0.258, 0.009], 8)
    u, v = uv(140, 42)
    a = tau * u
    r = (0.0001 + v) * (
        0.924 + 0.039 * sin(5 * a) + 0.018 * sin(19 * a) + 0.017 * cos(41 * a)
    )
    x, y = 0.37 * r * sp(cos(a), 0.68), 0.2715 * r * sp(sin(a), 0.68)
    h = (
        0.043
        + 0.005 * cos(62 * x + 32 * y)
        + 0.003 * sin(116 * y + cos(50 * x))
        + 0.003 * sin(176 * x - 111 * y)
    ) * sat((1 - v) * 4)
    grid(char, vec(x, y, h), flip=True)
    for _ in range(185):
        a = R(0, tau)
        r = R(0.78, 0.94)
        w = R(0.005, 0.018)
        ball(
            coal if R(0, 1) < 0.3 else char,
            [0.37 * r * sp(cos(a), 0.68), 0.267 * r * sp(sin(a), 0.68), w * 0.86],
            [w, w * 0.92, w * 0.68],
            8,
            5,
            0.7,
            noise=0.21,
        )
    ball(ember, [0, 0, 0.043], [0.324, 0.169, 0.012], 64, 12, 0.63, noise=0.045)
    for i in range(260):
        x = R(-0.307, 0.307)
        y = R(-0.187, 0.187) * sqrt(1 - (x / 0.375) ** 4)
        w = R(0.009, 0.035)
        ball(
            rng.choice([char, coal, coal]) if i % 19 else ember,
            [x, y, 0.041],
            [w, w * R(0.53, 1.32), R(0.009, 0.032)],
            10,
            7,
            0.65,
            rot("z", R(0, 6)),
            noise=0.16,
        )
    for i in range(90):
        x, y = R(-0.309, 0.309), R(-0.19, 0.19)
        ball(
            ember if i % 4 else spark,
            [x, y, 0.061],
            [R(0.002, 0.012), 0.004, 0.003],
            7,
            4,
            0.61,
        )

    def veil(name, smoke=False, core=False):
        m = mat(name, "ffffff", 1)
        alpha(m, 1)
        u, v = uv(255, 511)
        d = j["materials"][m]
        noise = 0
        for r in [3, 7, 14, 32]:
            a = gaussian_filter(rng.normal(size=u.shape), (r * 1.7, r))
            noise += a / a.std() * 0.081
        x = abs(2 * u - 1)
        if smoke:
            opacity = (
                0.54
                * sat((1 - x**2) ** 2 * (1 - v**1.5) * (0.74 + noise * 2.6))
                * sat(6 * v)
            )
            col = mix([48, 44, 46], [102, 104, 112], sat(0.29 + noise + v * 0.36))
        else:
            f = sat(0.8 * v + 0.39 * x**2 + 0.26 * noise)
            opacity = (
                sat((1 - x**3) * 1.65)
                * sat(1.54 - 1.6 * v + noise)
                * (0.87 if core else 0.52)
            )
            col = mix(
                [255, 239, 104] if core else [255, 224, 21],
                [255, 179, 4] if core else [255, 107, 0],
                sat(f * 1.41),
            )
            col = mix(col, [204, 14, 0], sat((f - 0.64) * 2))
        buf = io.BytesIO()
        Image.fromarray(np.uint8(np.dstack([col, opacity * 255]))).save(buf, "PNG")
        idx = len(j["images"])
        j["images"].append(dict(bufferView=blob(buf.getvalue()), mimeType="image/png"))
        j["textures"].append(dict(source=idx))
        d["pbrMetallicRoughness"]["baseColorTexture"] = dict(index=idx)
        if not smoke:
            d["emissiveTexture"] = dict(index=idx)
            emit(m, [1, 1, 0.75] if core else [1, 0.95, 0.33], 3.8 if core else 1.65)
        return m

    orange = veil("Flame envelope")
    white = veil("Incandescent core", core=True)
    smoke = veil("Woodsmoke", True)

    def animate(m, fn, count):
        shapes = [fn(tau * i / count) for i in range(count)]
        grid(m, shapes[0], targets=shapes[1:], wrap=False)

    group = "Flame fronts"
    u, v = uv(8, 18)
    a = 2 * u - 1
    for layer in range(3):
        for i in range(11):
            x = (i - 5) * 0.055 + R(-0.013, 0.013)
            y = (layer - 1) * 0.086 + R(-0.019, 0.019)
            h = R(0.207, 0.479) * [0.76, 1.14, 0.91][layer] * (1 - 0.25 * abs(x / 0.32))
            w = R(0.032, 0.068)
            phase = R(0, tau)
            freq = int(rng.integers(2, 5))
            lean = R(-0.051, 0.051)
            turning = R(-1.13, 1.13)
            for core in [False, True]:

                def flame(t):
                    k = v * (0.48 if core else 1)
                    f = phase + freq * t - k * 9
                    r = w * (1 - v**1.09) ** 0.96 + 0.0003
                    r *= 1 + 0.26 * sin(f + 3 * v) + 0.09 * cos(2 * f)
                    if core:
                        r *= 0.73
                    twist = turning + 1.5 * k + 0.43 * sin(f + 2 * a)
                    return vec(
                        x + lean * k + 0.037 * k * sin(f) + a * r * cos(twist),
                        y
                        - 0.015 * core
                        + 0.024 * k * cos(f * 0.5 + freq * t * 0.5 - phase * 0.5)
                        + a * r * sin(twist)
                        + r * 0.29 * a * a,
                        0.049
                        + h
                        * k
                        * (
                            1
                            + 0.135 * sin(freq * t + phase)
                            + 0.07 * cos(2 * t + phase + 5 * a)
                        )
                        + 0.016 * sin(f + 4 * a) * k,
                    )

                animate(white if core else orange, flame, 16)
    group = "Convection"
    u, v = uv(12, 22)
    a = 2 * u - 1
    for i in range(13):
        x = R(-0.245, 0.245)
        y = R(-0.066, 0.124)
        z = R(0.16, 0.29)
        h = R(0.316, 0.525)
        phase = R(0, tau)

        def plume(t):
            f = 8 * v - t + phase
            w = (0.05 + 0.082 * v) * (0.85 + 0.21 * cos(f + 3 * a))
            return vec(
                x + 0.071 * v + 0.048 * sin(f) + a * w,
                y + 0.046 * cos(f) + a * w * sin(f * 0.71 + 0.71 * t + sin(t)),
                z + h * v + 0.031 * cos(f + 4 * a),
            )

        animate(smoke, plume, 10)
    group = "Flying embers"
    u, v = uv(6, 5)
    for i in range(66):
        x = R(-0.288, 0.288)
        y = R(-0.15, 0.13)
        h = R(0.19, 0.63)
        phase = int(rng.integers(0, 24))
        w = R(0.0009, 0.003)

        def fleck(t):
            age = ((round(24 * t / tau) + phase) % 24) / 23
            r = w * (0.001 + sin(pi * age) ** 0.52)
            b = (v - 0.5) * 3.12
            return vec(
                x + 0.041 * age * sin(7 * age + phase) + r * cos(b) * cos(tau * u),
                y + 0.028 * age + r * cos(b) * sin(tau * u),
                0.06 + h * age + r * 2.51 * sin(b),
            )

        animate(spark, fleck, 24)
    save(0.74, True)


if __name__ == "__main__":
    for fn in [fire, truck, coffee, earbuds, bottle, keychain, fries]:
        if len(sys.argv) == 2 or fn.__name__ in sys.argv[2:]:
            fn()
