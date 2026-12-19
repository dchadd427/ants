import json
import math
import random
import struct
from math import cos, exp, hypot, pi, sin, sqrt, tau
from pathlib import Path

import bpy as b
from mathutils import Vector

R = random.Random(332)
U = R.uniform
out = Path("sculpt/actions/p91/native/exports")


def start():
    global mats, parts
    b.ops.wm.read_factory_settings(use_empty=True)
    mats = {}
    parts = {}


def mat(n, c=(1, 1, 1), tex=None, r=0.7, metal=0, tr=0):
    m = b.data.materials.new(n)
    m.diffuse_color = (*c, 1)
    mats[n] = (m, tex, r, metal, tr)
    return n


def add(n, v, f, uv=None):
    a, d, t = parts.setdefault(n, ([], [], []))
    k = len(a)
    a.extend(v)
    d.extend([tuple(i + k for i in face) for face in f])
    t.extend(uv if uv is not None else [((x + 1) / 2, (y + 1) / 2) for x, y, z in v])


def grid(n, w, h, fn, tex=None):
    uv = [(i / w, j / h) for j in range(h + 1) for i in range(w + 1)]
    add(
        n,
        [fn(u, v) for u, v in uv],
        [
            (i, i + 1, i + w + 2, i + w + 1)
            for i in range(h * (w + 1))
            if i % (w + 1) != w
        ],
        [tex(u, v) for u, v in uv] if tex else uv,
    )


def box(n, x, y, z, w, d, h, r):
    b.ops.mesh.primitive_cube_add(size=1, location=(x, y, z + h / 2))
    o = b.context.object
    o.dimensions = w, d, h
    b.ops.object.transform_apply(location=False, rotation=False, scale=True)
    mod = o.modifiers.new("Worn arris", "BEVEL")
    mod.width = r
    mod.segments = 5
    mod.harden_normals = True
    b.ops.object.modifier_apply(modifier=mod.name)
    me = o.data
    me.materials.append(mats[n][0])
    for f in me.polygons:
        for i in f.loop_indices:
            a, c, e = me.vertices[me.loops[i].vertex_index].co
            me.uv_layers.active.data[i].uv = (
                a * 0.49 + x * 0.45 + 0.5 + e * 0.26,
                c * 0.49 + y * 0.49 + 0.5 + e * 0.64,
            )
    o.name = n


def ball(n, x, y, z, a, d, h, rough=0, N=9):
    def fn(u, v):
        t = tau * u
        p = pi * (v - 0.5) * 0.997
        r = 1 + rough * (
            sin(3 * t + 2 * p) + 0.6 * sin(5 * t - 7 * p) + 0.4 * cos(9 * t + 10 * p)
        )
        return (
            x + a * r * cos(t) * cos(p),
            y + d * r * sin(t) * cos(p),
            z + h * r * sin(p),
        )

    grid(n, N, max(5, N // 2), fn, lambda u, v: (x + u * a * 2, y + v * d * 2))


def rod(n, A, B, r, t=0.4, k=6):
    a = Vector(A)
    b1 = Vector(B) - a
    d = b1.orthogonal().normalized()
    e = b1.normalized().cross(d)
    grid(
        n,
        k,
        1,
        lambda u, v: (
            a + b1 * v + r * (1 - v + t * v) * (d * cos(tau * u) + e * sin(tau * u))
        ),
    )


def export(name):
    for n, (a, f, uv) in parts.items():
        me = b.data.meshes.new(n)
        me.from_pydata(a, [], f)
        me.update()
        me.materials.append(mats[n][0])
        layer = me.uv_layers.new()
        for l in me.loops:
            layer.data[l.index].uv = uv[l.vertex_index]
        for p in me.polygons:
            p.use_smooth = True
        o = b.data.objects.new(n, me)
        b.context.collection.objects.link(o)
    path = out / ("hyper_biome_" + name + ".glb")
    b.ops.export_scene.gltf(
        filepath=str(path.resolve()),
        export_tangents=True,
        export_materials="EXPORT",
        export_yup=True,
    )
    raw = path.read_bytes()
    size = struct.unpack_from("<I", raw, 12)[0]
    g = json.loads(raw[20 : 20 + size])
    buf = bytearray(raw[28 + size :])
    g["images"] = []
    g["textures"] = []
    cache = {}

    def texture(key):
        if key not in cache:
            data = Path("batch11/" + key + ".jpg").read_bytes()
            cache[key] = i = len(g["images"])
            g["images"].append(
                dict(name=key, bufferView=len(g["bufferViews"]), mimeType="image/jpeg")
            )
            g["textures"].append(dict(source=i))
            g["bufferViews"].append(
                dict(buffer=0, byteOffset=len(buf), byteLength=len(data))
            )
            buf.extend(data)
            buf.extend(bytes(-len(buf) % 4))
        return dict(index=cache[key])

    for m in g["materials"]:
        obj, key, r, metal, tr = mats[m["name"]]
        p = m["pbrMetallicRoughness"] = dict(
            baseColorFactor=list(obj.diffuse_color),
            roughnessFactor=r,
            metallicFactor=metal,
        )
        m["doubleSided"] = True
        if key:
            p.update(
                baseColorTexture=texture(key + "base"),
                metallicRoughnessTexture=texture(key + "orm"),
            )
            m["normalTexture"] = texture(key + "normal")
            m["occlusionTexture"] = texture(key + "orm")
        if tr:
            g["extensionsUsed"] = ["KHR_materials_transmission"]
            m["extensions"] = {
                "KHR_materials_transmission": dict(transmissionFactor=tr)
            }
    g["buffers"][0]["byteLength"] = len(buf)
    js = json.dumps(g, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    path.write_bytes(
        struct.pack("<4sIII4s", b"glTF", 2, 28 + len(js) + len(buf), len(js), b"JSON")
        + js
        + struct.pack("<I4s", len(buf), b"BIN\0")
        + buf
    )


start()
box(mat("Shadow gaps", (0.039, 0.017, 0.008)), 0, 0, 0, 1.97, 1.96, 0.115, 0.02)
steel = mat("Zinc", (0.18, 0.22, 0.26), "glaze", 1, 0.83)
rust = mat("Oxide", (0.086, 0.036, 0.014))
for i in range(5):
    y = 0.4 * i - 0.8
    n = mat(
        "Western red cedar " + str(i),
        (U(0.78, 1), U(0.8, 1), U(0.74, 0.99)),
        "cedar",
        1,
    )
    box(n, 0, y, 0.012, 2, 0.386, 0.174, 0.012)
    for x in [-0.782, 0.782]:
        ball(rust, x, y, 0.185, 0.046, 0.046, 0.003, 0, 24)
        ball(steel, x, y, 0.185, 0.039, 0.039, 0.012, 0.015, 32)
        for j in range(13):
            t = U(0, tau)
            r = U(0.004, 0.034)
            ball(
                rust,
                x + r * cos(t),
                y + r * sin(t),
                0.185 + 0.012 * sqrt(1 - (r / 0.039) ** 2),
                0.0017,
                0.0014,
                0.0006,
                0,
                5,
            )
    for j in range(14):
        x = R.choice([-1, 1])
        l = U(0.045, 0.54)
        a = y + U(-0.16, 0.16)
        grid(
            rust,
            14,
            1,
            lambda u, v: (
                x * (0.999 - l * u),
                a + 0.003 * sin(11 * u) + 0.006 * (1 - u) * v,
                0.1862,
            ),
        )
cloth = mat("Gingham", tex="linen", r=1)


def drape(u, v):
    x = -0.41 + 1.36 * u
    y = 0.96 - (1.25 * u + 0.05) * (1 - v)
    z = (
        0.212
        + 0.013 * sin(14 * x + 6 * y)
        + 0.047 * exp(-(((x + 0.32 * y - 0.62) * 14) ** 2))
        + 0.019 * exp(-(((y - 0.08 * x - 0.53) * 24) ** 2))
        + 0.011 * exp(-v * 60)
    )
    if x > 0.89:
        z += 0.008 * sin(32 * y)
    return x, y, z


def weave(u, v):
    x, y, z = drape(u, v)
    return 0.5 + 0.45 * x + 0.19 * y, 0.5 + 0.45 * y - 0.19 * x


grid(cloth, 145, 128, drape, weave)
for edge in range(2):

    def hem(u, v):
        x, y, z = drape(u, 0) if not edge else drape(1, u)
        return (
            x + 0.006 * edge * sin(pi * v),
            y - 0.006 * (1 - edge) * sin(pi * v),
            z - 0.012 * v,
        )

    grid(cloth, 145, 8, hem, lambda u, v: weave(u, 0) if not edge else weave(1, u))
export("picnic")
start()
box(
    mat("Sand grout", (0.32, 0.31, 0.27), "snow", 1),
    0,
    0,
    0,
    1.996,
    1.996,
    0.145,
    0.016,
)
tiles = [
    mat("Almond", tex="glaze", r=0.82),
    mat("Graphite", (0.094, 0.114, 0.15), "glaze", 0.91),
]
for i in range(3):
    for j in range(3):
        box(
            tiles[(i + j) % 2],
            (i - 1) * 0.67,
            (j - 1) * 0.67,
            0.122,
            0.648,
            0.648,
            0.063,
            0.014,
        )
syrup = mat("Grade A amber", (0.76, 0.205, 0.021), None, 0.075, 0, 0.77)


def pool(u, v):
    t = u * tau
    r = (0.31 + 0.048 * sin(3 * t) + 0.036 * cos(5 * t + 0.7) + 0.018 * sin(8 * t)) * (
        1 - 0.999 * v**2.6
    )
    return (
        0.305 + r * cos(t),
        -0.195 + 0.78 * r * sin(t),
        0.184 + 0.027 * (1 - exp(-8 * v)) + 0.004 * sin(4 * t) * v * (1 - v),
    )


grid(syrup, 144, 32, pool)
for x, y, r in [
    (-0.144, -0.15, 0.048),
    (-0.235, -0.09, 0.019),
    (0.33, 0.164, 0.038),
    (0.59, -0.46, 0.061),
    (0.68, -0.52, 0.018),
    (0.69, -0.43, 0.011),
]:
    ball(syrup, x, y, 0.184, r, r * 0.93, r * 0.4, 0, 32)
crumbs = [
    mat("Toast " + str(i), c)
    for i, c in enumerate(
        [(0.55, 0.22, 0.043), (0.94, 0.61, 0.236), (0.255, 0.092, 0.024)]
    )
]
for j in range(42):
    x, y = U(-0.88, 0.88), U(-0.88, 0.88)
    for k in range(R.randint(2, 11)):
        a, d = x + U(-0.087, 0.087), y + U(-0.08, 0.08)
        if (
            hypot(a - 0.3, d + 0.2) < 0.39
            or min(abs(abs(a) - 0.335), abs(abs(d) - 0.335)) < 0.023
        ):
            continue
        r = 0.002 + 0.026 * R.random() ** 4
        ball(R.choice(crumbs), a, d, 0.185 + 0.42 * r, r, 0.73 * r, 0.69 * r, 0.19, 7)
export("kitchen")


def terrain(n, fn, N):
    def point(u, v):
        x, y = 2 * u - 1, 2 * v - 1
        # ease outside corners into the cut
        a = max(0, abs(x) - 0.953)
        c = max(0, abs(y) - 0.953)
        d = max(0, hypot(a, c) - 0.047) / 0.047
        x -= math.copysign(a * d, x)
        y -= math.copysign(c * d, y)
        return x, y, fn(x, y) - 0.014 * max(0, (max(abs(x), abs(y)) - 0.98) / 0.02) ** 2

    grid(n, N, N, point)
    for side in range(4):

        def wall(u, v):
            x, y, z = point(*[(u, 0), (1, u), (1 - u, 1), (0, 1 - u)][side])
            return x, y, 0.091 + v * (z - 0.091)

        grid(n, N, 3, wall, lambda u, v: (u, 0.15 * v))


def waves(x, y):
    return (
        sin(x * 14 + y * 7) * 0.006
        + cos(y * 24 - x * 9) * 0.004
        + sin(39 * x + 32 * y) * 0.002
        + cos(64 * x - 47 * y) * 0.002
    )


start()
box(
    mat("Permafrost", (0.37, 0.45, 0.55), "soil", 1),
    0,
    0,
    0,
    1.997,
    1.997,
    0.105,
    0.021,
)
ice = mat("Blue ice", (0.41, 0.67, 0.89), "ice", 1, 0, 0.57)
box(ice, 0, 0, 0.105, 1.985, 1.985, 0.067, 0.012)


def drift(x, y):
    d = (
        hypot((x - 0.132 + 0.19 * y) * 1.13, y * 1.28)
        - 0.74
        + 0.09 * sin(7 * y + 4 * x)
        + 0.044 * cos(x * 11 - 10 * y)
        + waves(y, x) * 3
    )
    return (
        0.124
        + 0.132 / (1 + exp(-18 * d))
        + 0.037 * sin(x * 5 + y * 3) * cos(y * 6)
        + waves(x, y)
        + 0.002 * sin(176 * x) * sin(150 * y)
    )


snow = mat("Hoarfrost", (0.72, 0.8, 0.94), "snow", 1)
terrain(snow, drift, 190)
glint = mat("Crystals", (0.8, 0.93, 1), None, 0.14, 0.32)
foam = mat("Trapped air", (0.54, 0.77, 0.91), None, 0.46)
for j in range(5600):
    x, y = U(-0.986, 0.986), U(-0.986, 0.986)
    z = drift(x, y)
    if z < 0.158:
        if R.random() < 0.18:
            a = 0.001 + U(0, 1) ** 4 * 0.012
            ball(foam, x, y, 0.171, a, a, 0.0015, 0, 5)
        continue
    r = U(0.002, 0.012) if z > 0.19 else U(0.005, 0.022)
    ball(glint if j % 4 == 0 else snow, x, y, max(0.168, z), r, r, r * 0.87, 0.18, 5)
for j in range(6):
    x, y = U(-0.43, 0.56), U(-0.45, 0.52)
    t = U(0, tau)
    for i in range(11):
        t += U(-0.42, 0.42)
        a = x + 0.034 * cos(t)
        d = y + 0.034 * sin(t)
        rod(foam, (x, y, 0.172), (a, d, 0.172), 0.0013 * (1 - i / 12), 0.8, 4)
        x, y = a, d
export("winter")
start()
soil = mat("Humus", (0.54, 0.53, 0.49), "soil", 1)
box(soil, 0, 0, 0, 1.998, 1.998, 0.11, 0.022)


def loam(x, y):
    return (
        0.174
        + 0.02 * sin(x * 6) * cos(y * 7)
        + waves(x, y) * 1.54
        + 0.004 * sin(140 * x + 99 * y)
    )


terrain(soil, loam, 150)
bark = mat("Oak bark", (0.19, 0.146, 0.117), "cedar", 1)


def root(ax, ay, bx, by, r, phase):
    def fn(u, v):
        t = tau * u
        w = (
            r
            * (1 - 0.88 * v)
            * (1 - 0.85 * exp(-35 * v))
            * (
                1
                + 0.14 * sin(13 * v)
                + 0.086 * cos(9 * t + 8 * v)
                + 0.06 * cos(17 * t - 3 * v)
            )
        )
        x = ax + (bx - ax) * v + 0.043 * sin(11 * v + phase) + 0.014 * sin(27 * v)
        y = ay + (by - ay) * v + 0.036 * cos(12 * v + phase)
        a = math.atan2(by - ay, bx - ax)
        return (
            x + w * cos(t) * sin(a),
            y - w * cos(t) * cos(a),
            0.168
            + 0.023 * sin(8 * v + phase)
            + w * sin(t)
            - 0.046 * v**6
            - 0.044 * exp(-34 * v),
        )

    grid(bark, 50, 110, fn, lambda u, v: (v, u * 0.67))


root(-0.88, 0.48, 0.82, -0.57, 0.142, 0)
root(-0.52, 0.33, 0.04, 0.94, 0.084, 1)
root(-0.3, 0.11, -0.38, -0.79, 0.073, 2)
root(0.19, -0.12, 0.85, 0.11, 0.052, 0)
moss = [
    mat("Cushion " + str(i), c, "litter", 1)
    for i, c in enumerate(
        [(0.105, 0.151, 0.012), (0.21, 0.236, 0.018), (0.053, 0.102, 0.018)]
    )
]
for j in range(44):
    x, y = U(-0.845, 0.845), U(-0.845, 0.845)
    for k in range(18):
        a = x + U(-0.106, 0.106)
        d = y + U(-0.085, 0.085)
        z = loam(a, d)
        r = U(0.014, 0.063)
        ball(R.choice(moss), a, d, z, r, r * 0.82, r * 0.64, 0.22, 9)
        for i in range(13):
            t = U(0, tau)
            s = U(0, 0.86)
            A = Vector(
                (
                    a + r * s * cos(t),
                    d + 0.8 * r * s * sin(t),
                    z + 0.61 * r * sqrt(1 - s * s),
                )
            )
            rod(
                R.choice(moss),
                A,
                A + Vector((0.006 * cos(t), 0.006 * sin(t), U(0.007, 0.023))),
                0.003,
                0.2,
                3,
            )
needle = mat("Pine litter", (0.38, 0.15, 0.032))
for j in range(144):
    x, y = U(-0.86, 0.86), U(-0.86, 0.86)
    t = U(0, tau)
    for k in range(2):
        l = U(0.071, 0.18)
        t += U(0.07, 0.37)
        A = (x, y, loam(x, y) + 0.009)
        for i in range(1, 7):
            a = x + l * i * cos(t + i * 0.018) / 6
            d = y + l * i * sin(t + i * 0.018) / 6
            B = (a, d, loam(a, d) + 0.009)
            rod(needle, A, B, 0.0028 * (1 - i / 8), 0.84, 4)
            A = B
leaves = [
    mat("Quercus " + str(i), c, "litter", 1)
    for i, c in enumerate(
        [(1, 0.35, 0.039), (0.55, 0.089, 0.012), (1, 0.71, 0.27), (0.43, 0.146, 0.045)]
    )
]
vein = mat("Midrib", (0.34, 0.107, 0.019))
for j, (x, y, t, l) in enumerate(
    [
        (-0.66, -0.63, 2.5, 0.58),
        (0.53, 0.63, -0.72, 0.59),
        (0.68, -0.68, 0.89, 0.54),
        (-0.63, 0.74, 0.4, 0.43),
        (0.09, -0.61, -1.9, 0.39),
        (-0.72, -0.04, -0.6, 0.41),
        (0.74, 0.19, 1.24, 0.32),
        (0.09, 0.51, 2.75, 0.29),
        (-0.15, 0.81, -0.3, 0.26),
        (0.33, -0.29, 2.66, 0.32),
    ]
):
    n = leaves[j % 4]
    base = loam(x, y) + 0.042 + (0.062 if j in [3, 5, 9] else 0)

    def leaf(u, v):
        q = 2 * v - 1
        w = (
            0.001
            + 0.265
            * sin(pi * u) ** 0.63
            * (0.73 + 0.27 * cos(8 * pi * u + 0.45 * q) + 0.051 * cos(23 * pi * u))
        ) * q
        a = (u - 0.5 + 0.27 * abs(w)) * l
        d = w * l
        z = base + l * (
            0.28 * (u - 0.44) ** 2
            + 0.052 * abs(q) * sin(pi * u)
            + 0.045 * q * sin(10 * u + j)
            + 0.008 * sin(40 * u) * q * q
        )
        return x + a * cos(t) - d * sin(t), y + a * sin(t) + d * cos(t), z

    grid(n, 80, 18, leaf, lambda u, v: (u * 0.63, v * 0.24 + 0.16 * j))
    A = Vector(leaf(0, 0.5))
    rod(vein, A, A - Vector((0.17 * l * cos(t), 0.17 * l * sin(t), 0.018)), 0.004, 0.61)

    def veins(a, d, c, e, r):
        A = Vector(leaf(a, d))
        A.z += 0.001
        for i in range(1, 17):
            B = Vector(leaf(a + (c - a) * i / 16, d + (e - d) * i / 16))
            B.z += 0.001
            rod(vein, A, B, r * (1 - i / 19), 0.91, 4)
            A = B

    veins(0, 0.5, 1, 0.5, 0.004)
    for u in [0.13, 0.37, 0.62, 0.83]:
        for v in [0.04, 0.96]:
            veins(u - 0.086, 0.5, u + 0.034, v, 0.0019)
export("autumn")
