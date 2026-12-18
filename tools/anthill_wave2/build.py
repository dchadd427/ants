"""Build Wave 2 from the supplied Wave 2 macro plate and original Greenhill."""

import io
import json
import random
import struct
import sys
from collections import defaultdict
from math import cos, exp, hypot, pi, sin, tau
from pathlib import Path

import manifold3d as md
import numpy as np
import trimesh as tr
from PIL import Image
from scipy.interpolate import CubicSpline
from scipy.ndimage import gaussian_filter as blur
from scipy.ndimage import map_coordinates

A = np.array
plate = A(Image.open(sys.argv[1]).convert("RGB"), float)
assert plate.shape == (756, 1344, 3)
scene = tr.load(sys.argv[2])
v = max(scene.geometry.values(), key=lambda m: m.extents[0]).vertices
edge = np.unique(v[(v[:, 1] == 0) & (np.linalg.norm(v, axis=1) > 0.2)], axis=0)
edge = edge[np.argsort(np.arctan2(edge[:, 2] - 0.05, edge[:, 0]))]
assert len(edge) == 168
out = Path(sys.argv[3])
out.mkdir(exist_ok=True, parents=True)

names = "sodacan tennisball masonjar igloo pumpkin sandcastle".split()
crops = [
    [(143, 138, 181, 192), (221, 148, 294, 194)],
    [(635, 146, 691, 204), (715, 151, 770, 187)],
    [(1046, 94, 1158, 114), (1076, 153, 1157, 180)],
    [(158, 530, 222, 582), (246, 509, 289, 548)],
    [(623, 532, 699, 601), (689, 540, 748, 579)],
    [(1087, 499, 1145, 542), (1031, 602, 1067, 637)],
]
dirt = [[(169, 282, 236, 314), (556, 304, 639, 340), (926, 258, 1000, 301)]] * 6


def maps(k):
    rgb, rough, strength, boxes = recipes[k]
    s = 512 if k in ["body", "earth"] else 256

    pic = np.zeros((s, s, 3))
    w = np.zeros((s, s))
    for j in range(0, s, 32):
        for i in range(0, s, 32):
            a, b, c, d = R.choice(boxes)
            p = plate[b:d, a:c]
            yy, xx = np.mgrid[-30:31, -30:31]
            angle = R.uniform(-0.22, 0.22) if k == "body" else R.random() * tau
            u, vv = cos(angle), sin(angle)
            uv = [
                (d - b) * R.random() + (0.43 * yy * u + 0.43 * xx * vv),
                (c - a) * R.random() + (0.43 * xx * u - 0.43 * yy * vv),
            ]
            tile = np.stack(
                [
                    map_coordinates(ch, uv, mode="reflect", order=1)
                    for ch in p.transpose(2, 0, 1)
                ],
                2,
            )
            weight = np.exp(-(xx**2 + yy**2) / 245.0)
            loc = ((j + yy) % s, (i + xx) % s)
            pic[loc] += (tile - p.mean((0, 1))) * weight[:, :, None]
            w[loc] += weight
    pic /= w[:, :, None]
    l = pic.mean(2)
    l /= max(l.std(), 3)

    def noise(r):
        t = blur(rng.standard_normal(l.shape), r, mode="wrap")
        return t / t.std()

    micro = noise(0.52)
    pits = np.maximum(0, -noise(1.65) - 1.2)
    h = (l * 0.46 + micro * 0.46 + noise(3) * 0.15 - pits * 0.79) * strength
    cracks = 0
    ao = np.clip(1 + np.minimum(h - blur(h, 5, mode="wrap"), 0) * 0.19, 0.42, 1)
    color = (rgb + pic * 0.29) * np.clip(
        1 + strength * (l * 0.048 + micro * 0.082 + noise(15) * 0.036 - pits * 0.135),
        0.34,
        1.7,
    )[:, :, None]
    color *= np.broadcast_to(1 - cracks, (s, s))[:, :, None]
    relief = blur(h, 0.61, mode="wrap")
    dy, dx = [(np.roll(relief, -1, i) - np.roll(relief, 1, i)) * 0.5 for i in (0, 1)]
    normal = np.stack([-dx, dy, np.ones_like(h)], 2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    orm = np.stack(
        [
            ao,
            np.clip(rough - 0.095 * h + 0.035 * micro, 0.14, 1),
            np.full_like(
                h, 0.85 if k in ("metal", "rust") or (k == "body" and q == 0) else 0
            ),
        ],
        2,
    )
    for data in [color, 127.5 * (1 + normal), 255 * orm]:
        buf = io.BytesIO()
        Image.fromarray(np.clip(data, 0, 255).astype("uint8")).save(buf, "PNG")
        yield buf.getvalue()


def unit(x):
    return x / np.linalg.norm(x, axis=-1, keepdims=True).clip(1e-12)


def export():
    from colony import animate, routes

    walks = routes(q, groups)
    D = dict(
        asset=dict(version="2.0", generator="Ants Wave 2"),
        scene=0,
        scenes=[dict(nodes=[])],
    )
    binary = bytearray()

    def add(k, data):
        a = D.setdefault(k, [])
        a.append(data)
        return len(a) - 1

    def view(b):
        pos = len(binary)
        binary.extend(b)
        binary.extend(bytes(-len(binary) % 4))
        return add("bufferViews", dict(buffer=0, byteOffset=pos, byteLength=len(b)))

    def acc(a, t):
        a = np.asarray(a, "<u4" if t == "SCALAR" else "<f4")
        d = dict(
            bufferView=view(a.tobytes()),
            componentType=5125 if t == "SCALAR" else 5126,
            count=len(a),
            type=t,
        )
        if t == "VEC3":
            d.update(min=a.min(0).tolist(), max=a.max(0).tolist())
        return add("accessors", d)

    mats = {}
    global height_global
    height_global = height = max(
        m.bounds[1, 1] for group in groups.values() for m in group
    )
    for (name, k), parts in groups.items():
        if k not in mats:
            tex = [
                dict(
                    index=add(
                        "textures",
                        dict(
                            source=add(
                                "images",
                                dict(
                                    name=k + "_" + suffix,
                                    mimeType="image/png",
                                    bufferView=view(data),
                                ),
                            )
                        ),
                    )
                )
                for suffix, data in zip(
                    ["color", "relief", "occlusion_roughness_metallic"],
                    maps(k),
                    strict=True,
                )
            ]
            mat = dict(
                name="Team_Accent" if k == "silk" else k,
                pbrMetallicRoughness=dict(
                    baseColorTexture=tex[0],
                    metallicRoughnessTexture=tex[2],
                    metallicFactor=1,
                ),
                normalTexture=tex[1],
                occlusionTexture=tex[2],
            )
            if k in ["glass", "ice"]:
                mat["alphaMode"] = "BLEND"
                mat["pbrMetallicRoughness"]["baseColorFactor"] = [
                    1,
                    1,
                    1,
                    0.105 if k == "glass" else 0.78,
                ]
            if k == "silk":
                mat["extras"] = {"team_slot": 0}
            if k == "amber":
                mat.update(
                    emissiveFactor=[1, 0.47, 0.065],
                    extensions=dict(
                        KHR_materials_emissive_strength=dict(emissiveStrength=1.25)
                    ),
                )
                D["extensionsUsed"] = ["KHR_materials_emissive_strength"]
            mats[k] = add("materials", mat)
        m = tr.util.concatenate(parts)
        m.vertices[:, 1] *= 0.467476874 / height
        assert m.is_watertight and m.is_winding_consistent and m.bounds[0, 1] >= 0, (
            name,
            m.bounds,
        )
        # Split only at projection and hard shading boundaries.
        m = tr.graph.smooth_shade(m, angle=0.83)
        if name == "Crown":
            pos, norm, uv, u, v, idx = cylindrical_wrap(m)
        else:
            axis = np.argmax(abs(m.face_normals), 1)
            key, idx = np.unique(
                (m.faces * 3 + axis[:, None]).flatten(), return_inverse=True
            )
            pos = m.vertices[key // 3]
            norm = m.vertex_normals[key // 3]
            u = np.eye(3)[A([2, 0, 0])[key % 3]]
            v = np.eye(3)[A([1, 2, 1])[key % 3]]
            uv = np.stack([(pos * u).sum(1), -(pos * v).sum(1)], 1) / dict(
                body=0.225, earth=0.096, wood=0.105
            ).get(k, 0.11)
        tangent = unit(u - norm * (norm * u).sum(1)[:, None])
        hand = np.where((np.cross(norm, tangent) * v).sum(1) > 0, -1, 1)
        shade = np.ones(len(pos))
        if k in ("body", "earth", "wood", "crumb", "stone"):
            x, y, z = pos.T
            shade *= 0.73 + 0.27 * np.clip(y / 0.07, 0, 1)
            inside = (abs(x) < 0.091) & (y < 0.177) & (z > 0)
            shade[inside] *= np.clip((z[inside] - 0.07) * 5.9, 0.035, 1)
            if k == "body":
                center, axis0 = opening
                delta = pos / [1, 0.467476874 / height, 1] - center
                depth = -(delta @ axis0)
                inside = np.linalg.norm(delta + depth[:, None] * axis0, axis=1) < 0.049
                shade[inside] *= np.clip(1 - depth[inside] * 23, 0.015, 1)
                shade *= 0.52 + 0.48 * np.clip((y - 0.03) * 10, 0, 1)
        if name.startswith(("Main Entry", "Steal Opening")):
            if name.startswith("Main"):
                depth = lip - pos[:, 2]
                fade = 0.134 if q == 0 else 0.195
            else:
                depth = -(
                    (pos / [1, 0.467476874 / height, 1] - opening[0]) @ opening[1]
                )
                fade = 0.109
            shade = 0.00015 + 0.99 * np.clip(1 - depth / fade, 0, 1) ** 2.2
        attrs = dict(
            POSITION=acc(pos, "VEC3"),
            NORMAL=acc(norm, "VEC3"),
            TEXCOORD_0=acc(uv, "VEC2"),
            TANGENT=acc(np.column_stack([tangent, hand]), "VEC4"),
            COLOR_0=acc(np.repeat(shade[:, None], 3, 1), "VEC3"),
        )
        prim = dict(
            attributes=attrs, indices=acc(idx.flatten(), "SCALAR"), material=mats[k]
        )
        mesh = add("meshes", dict(name=name, primitives=[prim]))
        node = dict(name=name, mesh=mesh)
        if name == "Team_Accent":
            from colony import cloth

            prim["targets"] = cloth(
                q, pos, norm, idx.reshape(-1, 3), acc, 0.467476874 / height
            )
            D["meshes"][mesh]["weights"] = [0.0] * 4
        D["scenes"][0]["nodes"].append(add("nodes", node))
    animate(D, add, view, acc, scene, walks, 0.467476874 / height)
    D["buffers"] = [dict(byteLength=len(binary))]
    j = json.dumps(D, separators=(",", ":")).encode()
    j += b" " * (-len(j) % 4)
    path = out / ("hyper_hill_" + names[q] + ".glb")
    path.write_bytes(
        struct.pack("<4s4I", b"glTF", 2, 28 + len(j) + len(binary), len(j), 0x4E4F534A)
        + j
        + struct.pack("<I4s", len(binary), b"BIN\0")
        + binary
    )
    print(path, len(binary), height, flush=True)


def put(k, m, name=None):
    groups[name or k, k].append(m)
    return m


def solid(loops):
    loops = A(loops)
    n, r, _ = loops.shape
    a = np.arange((n - 1) * r)
    b = a // r * r + (a + 1) % r
    faces = np.vstack([np.stack(t, 1) for t in [(a, b, b + r), (a, b + r, a + r)]])
    i = np.arange(r)
    f = np.stack([i, (i + 1) % r, i * 0 + n * r], 1)
    m = tr.Trimesh(
        np.vstack([loops.reshape(-1, 3), loops[[0, -1]].mean(1)]),
        np.vstack([faces, f[:, ::-1], f + [(n - 1) * r, (n - 1) * r, 1]]),
        process=False,
    )
    if m.volume < 0:
        m.invert()
    return m


def lathe(profile, n=96, warp=0):
    t = np.arange(n) * tau / n
    return solid(
        [
            np.stack(
                [
                    r * np.cos(t) * (1 + warp * np.sin(11 * t + y * 18)),
                    y + 0 * t,
                    r * np.sin(t) * (1 + warp * np.sin(11 * t + y * 18)),
                ],
                1,
            )
            for r, y in profile
        ]
    )


def ball(c, r, sub=2, j=0.0):
    m = tr.creation.icosphere(subdivisions=sub)
    m.vertices *= rng.uniform(1 - j, 1 + j, (len(m.vertices), 1)) * A(r)
    return m.apply_translation(c)


def tube(points, r, n=10, s=1):
    p = A(points, float)
    if s > 1:
        p = CubicSpline(np.arange(len(p)), p)(
            np.linspace(0, len(p) - 1, (len(p) - 1) * s + 1)
        )
    t = unit(np.gradient(p, axis=0))
    b = np.eye(3)[np.argmin(abs(t[0]))]
    loops = []
    for i, d in enumerate(t):
        a = unit(np.cross(d, b))
        b = np.cross(a, d)
        radius = r(i / (len(p) - 1)) if callable(r) else r
        loops.append(
            [
                p[i] + radius * (a * cos(k * tau / n) + b * sin(k * tau / n))
                for k in range(n)
            ]
        )
    return solid(loops)


def rot(m, a, axis, c=(0, 0, 0)):
    return m.apply_transform(tr.transformations.rotation_matrix(a, axis, c))


def cut(m, *tools):
    return tr.boolean.difference([m, *tools], engine="manifold")


def prism(poly, back, front):
    # concave outlines use triangulated caps
    cs = md.CrossSection([poly])
    if cs.is_empty():
        cs = md.CrossSection([poly[::-1]])
    mesh = cs.extrude(front - back).to_mesh()
    return tr.Trimesh(mesh.vert_properties[:, :3], mesh.tri_verts).apply_translation(
        [0, 0, back]
    )


X = [1, 0, 0]
Y = [0, 1, 0]
Z = [0, 0, 1]


def arch(w=0.08, h=0.095, chip=False):
    poly = [(-w, -0.02), (w, -0.02), (w, h)]
    for i in range(1, 33):
        t = i * pi / 32
        r = w * (R.uniform(0.91, 1.1) if chip else 1)
        poly.append((r * cos(t), h + r * sin(t)))
    return prism(poly, -0.062, 0.52)


def ground(x, z):
    r = hypot(x / 0.48, (z - 0.05) / 0.39)
    y = 0.008 + 0.115 * max(0, 1 - r**1.7) ** 1.6
    y += (
        0.009 * sin(48 * x + sin(51 * z)) * cos(31 * z)
        + 0.005 * sin(97 * z + 130 * x)
        + 0.003 * sin(273 * x - 192 * z)
    )
    # Continue the low floor behind the blind bend, beyond the last ring.
    if -0.145 < z < 0.035 and abs(x) < 0.125:
        mix = np.clip(
            min((0.125 - abs(x)) / 0.031, (z + 0.145) / 0.042, (0.035 - z) / 0.032),
            0,
            1,
        )
        y = y * (1 - mix) + 0.002 * mix
        if mix == 1:
            return 0.002
    if abs(x) < 0.095 and z > -0.09:
        mix = np.clip(min((0.095 - abs(x)) / 0.03, (z + 0.09) / 0.05), 0, 1)
        y0 = 0.003 + 0.026 * exp(-(((z - lip) / 0.087) ** 2))
        return mix * y0 + (1 - mix) * max(0.004, y)
    return max(0.004, y) * (
        1 - 0.87 * exp(-((x / 0.085) ** 4)) * min(1, max(0, z * 10))
    )


def base():
    loops = [edge]
    for f in np.linspace(0.992, 0.013, 55):
        ring = edge * f + [0, 0, 0.05 * (1 - f)]
        for p in ring:
            p[1] = ground(p[0], p[2]) * min(1, (1 - f) * 12)
        loops.append(ring)
    m = solid(loops)
    put("earth", m, "Forest floor")
    for i in range(2100):
        a = R.random() * tau
        r = R.uniform(0.4, 0.947)
        x = 0.474 * cos(a) * r
        z = 0.05 + 0.37 * sin(a) * r
        if abs(x) < 0.112 and z > -0.08:
            continue
        y = ground(x, z)
        s = min(y * 0.88, 0.0019 + R.random() ** 5 * 0.016)
        put(
            R.choice(
                ["earth", "earth", "crumb", "stone"]
                if i % 8 == 0
                else ["earth", "earth", "crumb"]
            ),
            ball(
                [x, y * 0.89, z], [s, s * 0.78, s * 0.89], 1 if s > 0.007 else 0, 0.23
            ),
        )
    for _ in range(0 if q in (3, 5) else 18):
        a = R.random() * tau
        x = 0.351 * cos(a)
        z = 0.054 + 0.266 * sin(a)
        if abs(x) < 0.13:
            continue
        twig = []
        for j in range(7):
            u = x + j * 0.008 * sin(a)
            v = z - j * 0.008 * cos(a)
            twig.append([u, ground(u, v) + 0.001, v])
        put("wood", tube(twig, 0.0022, 6))


def flag(x, y, z, leaf=False):
    sign = -1 if leaf else 1
    put(
        "wood",
        tube(
            [
                (x - sign * 0.022, ground(x - sign * 0.022, z) * 0.55, z),
                (x, y * 0.71, z + 0.008),
                (x + sign * 0.012, y, z),
            ],
            0.005,
            9,
            6,
        ),
    )
    loops = []
    for i in range(28):
        t = i / 27
        h = 0.04 * (0.06 + 0.94 * sin(pi * t) ** 0.75) if leaf else 0.032
        loops.append(
            [
                (
                    x
                    + sign * (0.01 + 0.125 * t)
                    - (0.012 * t**4 if j == 0 and not leaf else 0),
                    y - 0.048 + h * j - 0.024 * t + 0.005 * sin(t * 6),
                    z + 0.013 * sin(t * 8) + d,
                )
                for d, js in [(-0.002, [-1, 0, 1]), (0.002, [1, 0, -1])]
                for j in js
            ]
        )
    put("silk", solid(loops), "Team_Accent")
    if leaf:
        put(
            "silk",
            tube(
                [
                    (
                        x + sign * (0.01 + 0.123 * t),
                        y - 0.048 - 0.024 * t + 0.005 * sin(t * 6),
                        z + 0.013 * sin(t * 8) + 0.002,
                    )
                    for t in np.linspace(0, 1, 22)
                ],
                0.002,
                7,
            ),
            "Team_Accent",
        )


def hole(c, d, r):
    global opening
    c = A(c)
    d = unit(A(d, float))
    opening = c, d
    bore = tube([c - 0.167 * d, c + 0.11 * d], r, 48)
    global opening_radius
    opening_radius = r
    put(
        ["metal", "body", "rust", "icing", "body", "body"][q],
        tube(
            [c - 0.033 * d, c - 0.005 * d, c + 0.006 * d, c + 0.012 * d],
            lambda t: r * (0.89 + 0.11 * sin(t * pi)),
            36,
        ),
        "Steal_Lock_Cover",
    )
    return bore


def shaft(upper):
    # Follow the entry floor, then pinch the passage into an offset gallery.
    name = "Steal Opening" if upper else "Main Entry Tunnel"
    c, d = opening
    u = unit(np.cross(d, [0, 0, 1] if d[1] > 0.8 else [0, 1, 0]))
    v = np.cross(d, u)
    r = opening_radius

    def wall(t, a, outer=False):
        wave = (
            sin(7 * a + 12 * t) + 0.5 * cos(13 * a - 22 * t) + 0.6 * sin(54 * t + 2 * a)
        )
        if upper:
            bend = 0.36 * t**2 * sin(4 * t)
            center = c - (0.002 + 0.152 * t) * d + r * (bend * u + 0.41 * t**2 * v)
            width = 1.035 if outer else 0.977 - 0.66 * t**1.6 + 0.029 * wave
            return center + r * width * (u * cos(a) + v * sin(a))
        z = lip - (lip + 0.046) * t - (0.003 * exp(-((t / 0.05) ** 2)) if outer else 0)
        h = 0.029 * exp(-(((z - lip) / 0.087) ** 2)) + 0.003
        h -= 0.0048 * exp(-((t / 0.055) ** 2))
        if outer:
            h -= 0.0015 + 0.012 * exp(-((t / 0.06) ** 2))
        x = 0.032 * t**2 * sin(4.8 * t)
        w = (
            (0.096 + 0.012 * sin(pi * min(1, t * 4)) + 0.01 * t)
            if outer
            else 0.077 - 0.05 * t**1.65 + 0.0023 * wave
        )
        ceiling = (
            (0.19 + 0.024 * sin(pi * min(1, t * 4)) + 0.024 * t)
            if outer
            else 0.164 - 0.117 * t**1.8 + 0.003 * wave
        )
        return A(
            [
                x + w * cos(a),
                h
                + (ceiling - h)
                * (0.52 + 0.48 * sin(a) if sin(a) > 0 else 0.52 * (1 + sin(a)) ** 1.65),
                z,
            ]
        )

    rings = [
        [wall(t, a) for a in np.arange(64) * tau / 64] for t in np.linspace(1, 0, 56)
    ]
    rings.extend(
        [
            [wall(t, a, True) for a in np.arange(64) * tau / 64]
            for t in np.linspace(0, 1, 20)
        ]
    )
    # Offset outer back cap to leave a solid sump behind the blind bend.
    rings[-1] = A(rings[-1]) - 0.003 * (d if upper else A(Z))
    put("crumb", solid(rings), name)
    if not upper and q in (0, 1, 2, 4):
        # Pack rough loam around the reveal, leaving the walking lane clear.
        for i in range(136):
            angle = R.uniform(-1.02, pi + 1.02)
            pt = wall(R.uniform(0.002, 0.046), angle, True)
            pt[2] += R.uniform(0.001, 0.012)
            size = R.uniform(0.002, 0.010)
            put(
                "earth" if i % 4 else "crumb",
                ball(pt, [size, size, 0.82 * size], 1, 0.22),
                name + " lip",
            )
    size = 0.48 if upper else 1
    for i in range(12):
        t = 0.045 + 0.052 * i
        a = (i * 2.4 if upper else (pi - 0.47 if i % 2 else 0.47)) + 0.12 * sin(i)
        pts = [
            wall(t + 0.009 * sin(j * 5), a + j) for j in np.linspace(-0.34, 0.34, 15)
        ]
        put(
            "earth",
            tube(pts, lambda f: size * (0.001 + 0.004 * sin(pi * f)), 8),
            name + " shelves",
        )
        for j in range(4):
            pt = wall(t + 0.019 * j, a + 0.18 * cos(j))
            put(
                "stone" if j == 1 else "earth",
                ball(pt, min(0.77 * pt[1], size * R.uniform(0.003, 0.008)), 1, 0.18),
                name + " gravel",
            )
    for i in range(9):
        a = i * 2.42 if upper else (0.23 + i * 0.32)
        start = 0.025 + 0.047 * (i % 5)
        pts = []
        for f in np.linspace(0, 1, 17):
            t = start + 0.17 * f
            pt = wall(t, a + 0.19 * sin(6 * f + i))
            inward = -unit(pt - (wall(t, a + 0.19 * sin(6 * f + i) + pi)))
            pts.append(pt + size * (0.002 + 0.007 * sin(pi * f)) * inward)
        put(
            "wood",
            tube(pts, lambda f: size * (0.0024 - 0.0021 * f), 7),
            name + " roots",
        )
        put(
            "wood",
            tube(
                [
                    pts[7],
                    pts[8] + size * A([0.003, -0.004, 0]),
                    pts[10] + size * A([0.005, -0.011, 0.002]),
                ],
                lambda f: size * (0.0012 - 0.001 * f),
                6,
            ),
            name + " roots",
        )


def cylindrical_wrap(m):
    # Split only the back meridian, offsetting both sides by whole repeats.
    x, _y, z = m.vertices.T
    if q == 0:
        x = _y - 0.197 * 0.467476874 / height_global
    a = np.arctan2(x, z)
    face_a = a[m.faces]
    wrap = (np.ptp(face_a, axis=1) > pi)[:, None] & (face_a < 0)
    planar = (abs(m.face_normals[:, 0 if q == 0 else 1]) > 0.9999)[:, None] & (
        np.ptp(m.triangles[:, :, 0 if q == 0 else 1], axis=1)[:, None] < 1e-6
    )
    key, idx = np.unique(
        (3 * m.faces + np.where(planar, 2, wrap)).ravel(), return_inverse=True
    )
    ids = key // 3
    cap = key % 3 == 2
    pos = m.vertices[ids]
    norm = m.vertex_normals[ids]
    angle = a[ids]

    v = -pos[:, 0 if q == 0 else 1]
    uv = np.column_stack([6 * (angle / tau + (key % 3 == 1)), v / 0.225])
    u = np.column_stack([np.cos(angle), angle * 0, -np.sin(angle)])
    if q == 0:
        u = u[:, [1, 0, 2]]
    down = np.broadcast_to(X if q == 0 else Y, pos.shape).astype(float)
    uv[cap] = pos[cap][:, [1 if q == 0 else 0, 2]] * [1, -1] / 0.225
    u[cap] = Y if q == 0 else X
    down[cap] = Z
    return pos, norm, uv, u, down, idx


def ring(center, r, wire, k, axis=Y, ratio=1):
    m = tr.creation.torus(
        major_radius=r, minor_radius=wire, major_sections=80, minor_sections=10
    )
    m.vertices[:, 1] *= ratio
    return put(
        k,
        m.apply_transform(tr.geometry.align_vectors(Z, axis)).apply_translation(center),
    )


def can():
    # Crimped ends and diagonally buckled wall.
    bore = hole([0, 0.404, 0], Y, 0.048)
    gate = arch(0.093, 0.107, True)
    profile = [(0.17, -0.32), (0.18, -0.317), (0.181, -0.305), (0.202, -0.275)]
    profile += [(0.207, x) for x in np.linspace(-0.267, 0.267, 85)]
    profile += [(0.203, 0.278), (0.18, 0.313), (0.164, 0.319)]
    m = rot(lathe(profile, 144), -pi / 2, Z)
    x, y, z = m.vertices.T.copy()
    a = np.arctan2(y, z)
    fold = np.exp(-(((abs(x) - 0.203 - 0.036 * np.cos(3 * a)) / 0.026) ** 2))
    scale = (
        1
        - fold * (0.058 + 0.052 * np.sin(a * 5 + x * 18))
        + 0.009 * np.sin(a * 7 + x * 41)
    )
    m.vertices[:] = np.c_[x, 0.197 + y * scale, z * scale]
    m = cut(
        m, gate, bore, tr.creation.box([1, 0.3, 1]).apply_translation([0, -0.14, 0])
    )
    put("body", m, "Crown")
    for sign in [-1, 1]:
        ring([sign * 0.32, 0.197, 0], 0.174, 0.009, "metal", X)
        ring([sign * 0.321, 0.197, 0], 0.15, 0.003, "metal", X)
    for y, r, ratio, k in [
        (0.137, 0.042, 1.28, "dark"),
        (0.219, 0.03, 1.52, "metal"),
        (0.248, 0.021, 1.06, "rust"),
    ]:
        ring([-0.329, y, 0], r, 0.006, k, X, ratio)
    put("dark", ball([-0.322, 0.137, 0], [0.004, 0.054, 0.042], 3))
    put("metal", ball([-0.33, 0.208, 0], [0.01, 0.014, 0.014]))
    ring([0, 0.403, 0], 0.05, 0.004, "metal")
    ring([0, 0.428, -0.06], 0.027, 0.006, "metal", [0, 0.48, 0.88], 1.16)
    put("metal", ball([0, 0.402, -0.057], [0.016, 0.009, 0.019]))
    # Faded enamel medallion with a raised, unlettered starburst.
    for r, k, depth in [
        (0.076, "metal", 0.002),
        (0.071, "paint", 0.003),
        (0.047, "cream", 0.004),
    ]:

        def badge(t):
            a = np.arange(96) * tau / 96
            radius = r * t * (0.73 + 0.26 * np.cos(6 * a) if k == "cream" else 1)
            x = radius * np.cos(a) * 1.56
            b = 0.43 + radius * np.sin(a) / 0.207
            rad = 0.207 * (1 + 0.009 * np.sin(7 * b + 41 * x)) + depth
            return np.c_[x, 0.197 + rad * np.sin(b), rad * np.cos(b)]

        put(
            k,
            solid(
                [badge(t) for t in np.linspace(0.012, 1, 14)]
                + [badge(1) - [0, 0.014, 0.032], badge(0.013) - [0, 0.014, 0.032]]
            ),
        )
    for side in [-1, 1]:
        for i in range(7):
            y = 0.055 + i * 0.015
            put(
                "metal",
                prism(
                    [
                        (side * 0.089, y),
                        (side * 0.112, y + 0.012),
                        (side * 0.095, y + 0.018),
                    ],
                    0.158 + 0.006 * i,
                    0.175 + 0.006 * i,
                ),
            )


def tennis():
    bore = hole([0, 0.419, 0], Y, 0.052)
    gate = arch(0.094, 0.109, True)
    center = A([0, 0.178, 0])

    def path(a):
        lat = -0.84 * np.cos(2 * a)
        return np.array(
            [np.sin(a) * np.cos(lat), np.sin(lat), np.cos(a) * np.cos(lat)]
        ).T

    def skin(n):
        return center + n * [0.25, 0.241, 0.25]

    m = ball(center, [0.25, 0.241, 0.25], 6)
    from scipy.spatial import cKDTree

    tree = cKDTree(skin(path(np.arange(2000) * tau / 2000)))
    v = m.vertices
    v[:] = center + (v - center) * (
        1 - 0.033 * np.exp(-((tree.query(v)[0][:, None] / 0.014) ** 4))
    )
    floor = tr.creation.box([1, 0.3, 1]).apply_translation([0, -0.137, 0])
    put("body", cut(m, bore, gate, floor), "Crown")
    for lo, hi in [(0.485, pi - 0.485), (pi + 0.485, tau - 0.485)]:
        pts = skin(0.957 * path(np.linspace(lo, hi, 180)))
        put("cream", tube(pts, 0.010, 12))
    # Short bent felt fibres, with a clear annulus for the crown patrol.
    for n in unit(rng.normal(size=(7600, 3))):
        x, y, z = p = skin(n)
        if (
            y < 0.075
            or (y > 0.32 and hypot(x, z) < 0.183)
            or (abs(x) < 0.11 and z > 0 and y < 0.213)
            or tree.query(p)[0] < 0.013
        ):
            continue
        tip = p + n * R.uniform(0.001, 0.006) + rng.normal(size=3) * 0.002
        put("nap", tube([p - 0.002 * n, tip], lambda t: 0.00061 - 0.00045 * t, 3))
    ring([0, 0.414, 0], 0.053, 0.004, "cream")


def jar():
    gate = arch(0.09, 0.104, True)
    bore = hole([0, 0.412, 0], Y, 0.047)

    def tilt(m):
        m.vertices[:, 0] += 0.102 * (m.vertices[:, 1] - 0.372)
        return m

    prof = [
        (0.18, 0.021),
        (0.202, 0.036),
        (0.21, 0.063),
        (0.21, 0.282),
        (0.205, 0.302),
        (0.188, 0.322),
        (0.174, 0.337),
        (0.17, 0.377),
    ]
    jar = tilt(lathe(prof + [(r - 0.012, h + 0.004) for r, h in prof[::-1]], 128))
    put("glass", cut(jar, gate, bore))
    for i in range(36):
        a = i * tau / 36
        if cos(a) > 0.82:
            continue
        put(
            "glass",
            tilt(
                tube(
                    [
                        [0.208 * sin(a), h, 0.208 * cos(a)]
                        for h in [0.067, 0.087, 0.256, 0.279]
                    ],
                    lambda t: 0.003 + 0.005 * sin(pi * t),
                    8,
                )
            ),
        )
    # Layered galleries carved into the packed soil behind the glass.
    core = tilt(
        lathe(
            [
                (0.184, 0.032),
                (0.193, 0.08),
                (0.192, 0.27),
                (0.159, 0.312),
                (0.142, 0.364),
            ],
            128,
            0.013,
        )
    )
    tools = [gate, bore]
    for i in range(13):
        a = i * tau / 13
        h = 0.24 + 0.029 * sin(3 * a)
        tools.append(
            ball(
                [0.185 * sin(a) - 0.014, h, 0.185 * cos(a)],
                [0.043, 0.022, 0.043],
                2,
                0.09,
            )
        )
        if i not in (0, 1, 12):
            tools.append(
                ball(
                    [0.18 * sin(a) - 0.022, 0.137 + 0.02 * sin(i), 0.18 * cos(a)],
                    [0.047, 0.034, 0.047],
                    2,
                    0.1,
                )
            )
    put("earth", cut(core, *tools))
    for y in [0.224, 0.134]:
        pts = [
            (0.175 * sin(a) - 0.018, y + 0.021 * sin(3 * a), 0.175 * cos(a))
            for a in np.linspace(0.58 if y < 0.2 else 0, 5.68 if y < 0.2 else tau, 95)
        ]
        put("dark", tube(pts, 0.009, 8))
    put(
        "rust",
        cut(
            lathe(
                [(0.174, 0.345), (0.183, 0.357), (0.182, 0.403), (0.173, 0.412)], 128
            ),
            bore,
        ),
        "Crown",
    )
    for y in [0.347, 0.36, 0.399, 0.41]:
        ring([0, y, 0], 0.18, 0.005, "metal")
    ring([0, 0.412, 0], 0.151, 0.003, "metal")
    for i in range(124):
        a = i * tau / 124
        put(
            "metal",
            tube(
                [[0.182 * sin(a), h, 0.182 * cos(a)] for h in [0.371, 0.395]], 0.0026, 6
            ),
        )
    ring([0, 0.411, 0], 0.049, 0.004, "metal")


def igloo():
    bore = hole([0, 0.412, 0], Y, 0.05)
    gate = arch(0.089, 0.096)

    def radius(y):
        return 0.268 * (1 - ((y - 0.103) / 0.304) ** 2) ** 0.5

    def dome(y0, y1, inset):
        return lathe([(radius(y) - inset, y) for y in np.linspace(y0, y1, 43)], 120)

    put("body", cut(dome(0.024, 0.361, 0.014), gate, bore))
    put("body", cut(dome(0.354, 0.401, 0), bore), "Crown")
    for row, n in enumerate([15, 15, 14, 13, 12, 10]):
        low = 0.034 + row * 0.054
        for i in range(n):
            center = tau * (i + 0.5 * (row % 2)) / n
            loops = []
            for f, b in [
                (0, 0.004),
                (0.045, 0.001),
                (0.11, 0),
                (0.5, 0),
                (0.9, 0),
                (0.96, 0.001),
                (1, 0.004),
            ]:
                y = low + 0.053 * f
                r = radius(y)
                half = pi / n - (0.001 + b) / r
                line = [
                    (-half, r - 0.028),
                    (-half, r - b - 0.004),
                    (-half + 0.008, r - b - 0.001),
                ]
                line.extend(
                    (a, r - b) for a in np.linspace(-half + 0.02, half - 0.02, 8)
                )
                line.extend(
                    [
                        (half - 0.008, r - b - 0.001),
                        (half, r - b - 0.004),
                        (half, r - 0.028),
                    ]
                )
                loops.append(
                    [[rr * sin(a + center), y, rr * cos(a + center)] for a, rr in line]
                )
            m = solid(loops)
            if low < 0.192 and cos(center) > 0.67:
                m = cut(m, gate)
            if len(m.faces):
                put("ice" if (i + row) % 4 else "body", m)
    for i in range(11):
        a0 = i * pi / 11 + 0.006
        a1 = (i + 1) * pi / 11 - 0.006
        poly = [
            (r * cos(a), 0.096 + r * sin(a))
            for r, angles in [
                (0.089, np.linspace(a0, a1, 6)),
                (0.139, np.linspace(a1, a0, 6)),
            ]
            for a in angles
        ]
        put("ice", prism(poly, 0.189, 0.325 + R.uniform(-0.002, 0.004)))
    for sign in [-1, 1]:
        for y in [0.032, 0.064]:
            put(
                "body",
                tr.creation.box([0.05, 0.031, 0.135]).apply_translation(
                    [sign * 0.114, y + 0.016, 0.257]
                ),
            )
    for i in range(19):
        a = R.uniform(0.12, pi - 0.12)
        x = 0.125 * cos(a)
        y = 0.096 + 0.125 * sin(a)
        put(
            "ice",
            tube(
                [[x, y, 0.325], [x + 0.003, y - R.uniform(0.011, 0.048), 0.328]],
                lambda f: 0.0065 - 0.006 * f,
                8,
            ),
        )
    ring([0, 0.401, 0], 0.056, 0.009, "icing")
    for i in range(220):
        a = R.random() * tau
        r = R.uniform(0.25, 0.327)
        x, z = r * sin(a), r * cos(a)
        if abs(x) < 0.15:
            continue
        put(
            "icing",
            ball([x, max(0.018, ground(x, z)), z], [0.029, 0.013, 0.026], 1, 0.22),
        )


def pumpkin():
    gate = arch(0.091, 0.101, True)
    bore = hole([0, 0.392, 0], Y, 0.064)
    a = np.arange(224) * tau / 224
    loops = []
    for b in np.linspace(-1.16, 1.49, 78):
        t = a + 0.063 * sin(2 * b)
        groove = (0.5 + 0.5 * np.cos(14 * t + 0.24 * np.sin(5 * t))) ** 3
        r = 0.255 * cos(b) ** 0.79 * (
            1 - 0.117 * groove + 0.016 * np.cos(5 * t)
        ) + 0.002 * np.sin(27 * t)
        y = (
            0.197
            + 0.195 * sin(b)
            - 0.013 * groove * sin(b)
            - 0.018 * np.exp(-((r / 0.072) ** 2))
        )
        loops.append(np.c_[r * np.sin(a), y, r * np.cos(a)])
    put("body", cut(solid(loops), gate, bore), "Crown")
    for i in range(11):
        a = tau * i / 11
        x, z = 0.299 * sin(a), 0.292 * cos(a)
        if abs(x) < 0.149:
            continue
        loops = []
        for f in np.linspace(0, 1, 18):
            w = 0.039 * (0.05 + sin(pi * f) ** 0.66) * (0.75 + 0.23 * cos(f * 34))
            line = []
            for d, j in [(0, -1), (0, 0), (0, 1), (0.002, 1), (0.002, 0), (0.002, -1)]:
                u = x + 0.117 * (f - 0.5) * cos(a) + j * w * sin(a)
                v = z - 0.117 * (f - 0.5) * sin(a) + j * w * cos(a)
                line.append(
                    [u, ground(u, v) + 0.0003 + d + 0.007 * abs(j) + 0.012 * f**4, v]
                )
            loops.append(line)
        put("leaf" if i % 2 else "wood", solid(loops))
        put("wood", tube([p[4] for p in loops], 0.0016, 6))
    for i in range(9):
        a = i * tau / 9
        put(
            "wood",
            tube(
                [
                    [0.024 * cos(a), 0.37, -0.078 + 0.012 * sin(a)],
                    [0.013 * cos(a) + 0.003, 0.416, -0.083 + 0.012 * sin(a)],
                    [0.033 + 0.012 * cos(a), 0.45, -0.087 + 0.011 * sin(a)],
                ],
                lambda f: 0.011 - 0.005 * f,
                8,
                5,
            ),
        )
    for sign in [-1, 1]:
        put("amber", ball([sign * 0.047, 0.095, 0.087], [0.006, 0.015, 0.009]))


def castle():
    bore = hole([0, 0.407, -0.027], Y, 0.05)
    gate = arch(0.088, 0.098)

    def block(x, y, z, w, h, d):
        return tr.creation.box([w, h, d]).apply_translation([x, y, z])

    keep = block(0, 0.127, 0.025, 0.441, 0.205, 0.415)
    put("body", cut(keep, gate))
    for i in range(11):
        a = i * pi / 11 + 0.012
        b = (i + 1) * pi / 11 - 0.012
        put(
            "crumb",
            prism(
                [
                    (r * cos(t), 0.098 + r * sin(t))
                    for r, t in [(0.088, a), (0.088, b), (0.111, b), (0.111, a)]
                ],
                0.226,
                0.252,
            ),
        )
    for sign in [-1, 1]:
        put("crumb", block(sign * 0.1, 0.061, 0.238, 0.023, 0.08, 0.029))
        for i in range(4):
            put(
                "body",
                block(sign * 0.207, 0.24, -0.101 + i * 0.077, 0.031, 0.029, 0.042),
            )
    for x, z in [
        (0, -0.027),
        (-0.21, 0.164),
        (0.21, 0.164),
        (-0.21, -0.157),
        (0.21, -0.157),
    ]:
        main = x == 0
        r = 0.132 if main else 0.068
        h = 0.407 if main else 0.288
        m = lathe(
            [
                (r * 1.15, 0.196 if main else 0.028),
                (r * 0.93, h - 0.059),
                (r * 1.07, h - 0.043),
                (r * 1.07, h - 0.007),
                (r * 1.04, h),
            ],
            96,
            0.009,
        ).apply_translation([x, 0, z])
        tools = [bore] if main else []
        if main:
            m = cut(m, gate)
        for j in range(6):
            w = r * 0.154
            window = arch(w, 0.016)
            window.vertices[:, 1] = (
                np.maximum(-0.012, window.vertices[:, 1]) + h - 0.105
            )
            window.vertices[:, 2] += r * 0.83 + 0.062
            tools.append(rot(window, j * tau / 6, Y).apply_translation([x, 0, z]))
        put("body", cut(m, *tools), "Crown" if main else "Bastions")
        ring([x, h - 0.044, z], r * 1.048, 0.004, "crumb")
        n = 12 if main else 8
        for j in range(n):
            a = j * tau / n
            put(
                "body",
                rot(
                    block(0, h + 0.014, r * 0.96, r * 2.87 / n, 0.036, r * 0.215), a, Y
                ).apply_translation([x, 0, z]),
            )
    # Fluted cockle valves fan out from their hinges.
    for i, (x, y, z) in enumerate(
        [
            (-0.074, 0.23, 0.205),
            (0, 0.232, 0.202),
            (0.073, 0.23, 0.206),
            (0.285, 0.047, 0.263),
            (-0.316, 0.046, 0.176),
            (-0.202, 0.048, 0.308),
        ]
    ):
        for j in range(15):
            a = (j - 7) * 0.147
            p = A([x, ground(x, z) - 0.001 if i >= 3 else y, z])
            d = A([sin(a), cos(a), 0]) * 0.038
            if i >= 3:
                d = A([d[0], ground(x + d[0], z + d[1]) - p[1] + 0.002, d[1]])
            put(
                "shell",
                tube(
                    [
                        p
                        + d * f
                        + A([0, 0.009 if i >= 3 else 0, 0.009 if i < 3 else 0])
                        * sin(pi * f)
                        for f in np.linspace(0.05, 1, 7)
                    ],
                    lambda f: 0.001 + 0.0029 * f,
                    6,
                ),
            )


for q in map(int, sys.argv[4] or "012345"):
    R = random.Random(323 + q)
    rng = np.random.default_rng(323 + q)
    groups = defaultdict(list)
    lip = [0.216, 0.253, 0.215, 0.325, 0.245, 0.251][q]
    recipes = {}

    def recipe(k, rgb, rough=0.76, strength=0.6, boxes=None):
        recipes[k] = (rgb, rough, strength, boxes or crops[q])

    recipe(
        "body",
        [
            [177, 174, 165],
            [201, 202, 58],
            [126, 87, 63],
            [210, 234, 247],
            [224, 105, 28],
            [202, 161, 111],
        ][q],
        [0.39, 0.95, 0.5, 0.45, 0.49, 0.92][q],
        [0.37, 1.3, 0.42, 0.52, 0.66, 1.3][q],
    )
    recipe(
        "earth",
        [181, 206, 225] if q == 3 else [186, 144, 94] if q == 5 else [69, 46, 31],
        0.94,
        1.12,
        dirt[q],
    )
    recipe(
        "crumb",
        [211, 227, 238] if q == 3 else [171, 125, 81] if q == 5 else [97, 65, 43],
        0.88,
        0.98,
        dirt[q],
    )
    recipe("stone", [137, 122, 105], 0.83, 0.84, dirt[q])
    recipe("wood", [121, 83, 48], 0.8, 0.9, [(716, 103, 742, 124)])
    recipe("silk", [244, 239, 223], 0.72, 0.28, [(387, 179, 410, 197)])
    recipe("metal", [190, 183, 171] if q == 0 else [155, 124, 89], 0.31, 0.24)
    recipe("rust", [118, 75, 48], 0.62, 0.81)
    recipe("paint", [157, 46, 32], 0.49, 0.51)
    recipe("cream", [242, 228, 189], 0.68, 0.33)
    recipe("nap", [227, 223, 105])
    recipe("dark", [23, 13, 8])
    recipe("glass", [208, 223, 219], 0.14, 0.055)
    recipe("ice", [169, 214, 240], 0.26, 0.19)
    recipe("icing", [246, 251, 255], 0.68, 0.41)
    recipe("amber", [250, 118, 21])
    recipe("leaf", [183, 93, 28])
    recipe("shell", [248, 212, 174], 0.5, 0.41)
    base()
    globals()[["can", "tennis", "jar", "igloo", "pumpkin", "castle"][q]]()
    flag(-0.298 if q == 4 else 0.298, 0.461, 0.19, q == 4)
    shaft(False)
    shaft(True)
    export()
