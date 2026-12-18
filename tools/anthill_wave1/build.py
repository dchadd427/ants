"""Build Wave 1 from the supplied 1024-square macro plate and original Greenhill."""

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
assert plate.shape == (1024, 1024, 3)
scene = tr.load(sys.argv[2])
v = max(scene.geometry.values(), key=lambda m: m.extents[0]).vertices
edge = np.unique(v[(v[:, 1] == 0) & (np.linalg.norm(v, axis=1) > 0.2)], axis=0)
edge = edge[np.argsort(np.arctan2(edge[:, 2] - 0.05, edge[:, 0]))]
assert len(edge) == 168
out = Path(sys.argv[3])
out.mkdir(exist_ok=True, parents=True)
names = ["flowerpot", "coffeemug", "acorn", "gingerbread"]
# Crop only homogeneous surfaces in each quadrant, then overlap at varying offsets.
crops = [
    [(176, 184, 244, 243), (223, 151, 306, 216), (226, 217, 302, 258)],
    [(797, 155, 867, 214), (765, 120, 844, 155), (818, 210, 889, 262)],
    [(193, 702, 255, 766), (228, 719, 305, 766), (196, 697, 230, 759)],
    [(666, 763, 711, 785), (704, 717, 750, 776), (754, 779, 807, 820)],
]
dirt = [
    [(105, 359, 170, 401), (247, 374, 325, 419)],
    [(673, 255, 752, 282), (778, 343, 830, 377)],
    [(120, 865, 187, 922), (202, 905, 301, 942)],
    [(563, 869, 641, 907), (727, 891, 810, 918)],
]


def maps(k):
    rgb, rough, strength, boxes = recipes[k]
    s = 512 if k in ["body", "earth"] else 256
    Y, X = np.mgrid[:s, :s]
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
    if k == "body" and q == 1:
        from scipy.spatial import cKDTree

        coords = np.stack(
            [X + noise(17) * 3 + noise(3) * 0.55, Y + noise(23) * 3 + noise(3) * 0.55],
            2,
        )
        for count, width, opacity in [(52, 1.5, 0.44), (355, 0.77, 0.21)]:
            d = cKDTree(rng.random((count, 2)) * s, boxsize=s).query(coords, k=2)[0]
            cracks = (
                cracks + np.exp(-(((d[:, :, 1] - d[:, :, 0]) / width) ** 2)) * opacity
            )
        h -= cracks
    if k == "body" and q == 2:
        grain = blur(rng.standard_normal((s, s)), (32, 1), mode="wrap")
        grain /= grain.std()
        h += grain * 0.15
        pic += grain[:, :, None] * 28
    ao = np.clip(1 + np.minimum(h - blur(h, 5, mode="wrap"), 0) * 0.19, 0.42, 1)
    color = (rgb + pic * 0.29) * np.clip(
        1 + strength * (l * 0.048 + micro * 0.082 + noise(15) * 0.036 - pits * 0.135),
        0.34,
        1.7,
    )[:, :, None]
    color *= np.broadcast_to(1 - cracks, (s, s))[:, :, None]
    relief = blur(h, 0.61, mode="wrap")
    dy, dx = np.gradient(relief)
    if q == 0 and k == "body":
        dy, dx = [
            (np.roll(relief, -1, i) - np.roll(relief, 1, i)) * 0.5 for i in (0, 1)
        ]
    normal = np.stack([-dx, dy, np.ones_like(h)], 2)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    orm = np.stack(
        [ao, np.clip(rough - 0.095 * h + 0.035 * micro, 0.14, 1), np.zeros_like(h)], 2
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
        asset=dict(version="2.0", generator="Ants Wave 1"),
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
    height = max(m.bounds[1, 1] for group in groups.values() for m in group)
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
                    metallicFactor=0,
                ),
                normalTexture=tex[1],
                occlusionTexture=tex[2],
            )
            if k == "silk":
                mat["extras"] = {"team_slot": 0}
            if k == "amber":
                mat.update(
                    emissiveFactor=[1, 0.47, 0.065],
                    extensions=dict(
                        KHR_materials_emissive_strength=dict(emissiveStrength=9)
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
        if name == "Fired clay":
            pos, norm, uv, u, v, idx = clay_wrap(m)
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
        if name == "Fired clay":
            groove = fracture(np.arctan2(x, z), y * height / 0.467476874)
            shade *= 1 - 0.94 * groove * (np.hypot(x, z) > 0.154)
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
    if q == 0 and -0.145 < z < 0.035 and abs(x) < 0.125:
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
        if abs(x) < 0.096 and z > 0.04:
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
    for _ in range(18):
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


def moss(c, size, count):
    for _i in range(count):
        d = rng.normal(0, 1, 3).clip(-1.65, 1.65)
        s = R.uniform(0.002, 0.006)
        put("moss", ball(c + d * A(size) * 0.48, s, 0, 0.23))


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
        "wood",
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
        z = lip - (lip + 0.046) * t
        h = 0.029 * exp(-(((z - lip) / 0.087) ** 2)) + 0.003
        if outer:
            h -= 0.0015
        if q == 0:
            z += 0.018 * (1 - t) ** 6
            # Bury the thin reveal under the approach, including both corners.
            h -= (0.006 + (0.017 if outer else 0.0)) * exp(-((t / 0.08) ** 2))
        x = 0.032 * t**2 * sin(4.8 * t)
        w = 0.087 if outer else 0.077 - 0.05 * t**1.65 + 0.0023 * wave
        ceiling = 0.174 if outer else 0.164 - 0.117 * t**1.8 + 0.003 * wave
        if q == 0:
            if outer:
                w += 0.013 * (1 - t**4) - 0.008 * exp(-((t / 0.042) ** 2))
                ceiling += 0.019 * (1 - t**4) - 0.012 * exp(-((t / 0.042) ** 2))
                z -= 0.009 * exp(-((t / 0.04) ** 2))
            w += 0.009 * (1 - t) ** 5
            ceiling += 0.013 * (1 - t) ** 5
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
    if not upper:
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
        a = (i * 2.4 if upper else (pi + 0.31 if i % 2 else -0.31)) + 0.12 * sin(i)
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


def fracture(a, y):
    # Branches share their endpoints with the primary stress line.
    groove = 0
    for ys, angles, width in [
        (
            [
                0.231,
                0.247,
                0.264,
                0.279,
                0.284,
                0.303,
                0.312,
                0.331,
                0.342,
                0.361,
                0.367,
                0.386,
                0.405,
                0.417,
                0.433,
            ],
            [
                -0.627,
                -0.656,
                -0.651,
                -0.704,
                -0.694,
                -0.742,
                -0.739,
                -0.794,
                -0.78,
                -0.832,
                -0.827,
                -0.875,
                -0.889,
                -0.913,
                -0.91,
            ],
            0.0058,
        ),
        (
            [0.277, 0.293, 0.298, 0.309, 0.315, 0.331],
            [-0.956, -0.912, -0.916, -0.856, -0.851, -0.794],
            0.0039,
        ),
        (
            [0.241, 0.25, 0.263, 0.267, 0.284],
            [-0.53, -0.55, -0.607, -0.609, -0.694],
            0.0034,
        ),
    ]:
        line = (
            np.interp(y, ys, angles)
            + 0.005 * np.sin(612 * y)
            + 0.003 * np.sin(1103 * y)
        )
        taper = np.clip((y - ys[0]) / 0.034, 0, 1) ** 0.6
        groove = np.maximum(
            groove, (y <= ys[-1]) * taper * np.exp(-(((a - line) / width) ** 2))
        )
    return groove


def clay_wrap(m):
    # Split only the back meridian, offsetting both sides by whole repeats.
    x, _y, z = m.vertices.T
    a = np.arctan2(x, z)
    face_a = a[m.faces]
    wrap = (np.ptp(face_a, axis=1) > pi)[:, None] & (face_a < 0)
    planar = (abs(m.face_normals[:, 1]) > 0.9999)[:, None] & (
        np.ptp(m.triangles[:, :, 1], axis=1)[:, None] < 1e-6
    )
    key, idx = np.unique(
        (3 * m.faces + np.where(planar, 2, wrap)).ravel(), return_inverse=True
    )
    ids = key // 3
    cap = key % 3 == 2
    pos = m.vertices[ids]
    norm = m.vertex_normals[ids]
    angle = a[ids]
    radial = np.hypot(pos[:, 0], pos[:, 2])
    # The rolled shoulder and inset rim continue along the vertical texture.
    shoulder = np.clip((pos[:, 1] - 0.13) / 0.017, 0, 1)
    v = -pos[:, 1] - 0.017 * shoulder
    inner = (pos[:, 1] > 0.43) & (radial < 0.162)
    v += np.where(pos[:, 1] > 0.43, np.minimum(radial - 0.175, 0), 0)
    v += np.where(inner, 2 * (pos[:, 1] - 0.467476874), 0)
    uv = np.column_stack([6 * (angle / tau + (key % 3 == 1)), v / 0.225])
    u = np.column_stack([np.cos(angle), angle * 0, -np.sin(angle)])
    down = np.broadcast_to([0.0, 1.0, 0.0], pos.shape).copy()
    down[inner] = -down[inner]
    uv[cap] = pos[cap][:, [0, 2]] * [1, -1] / 0.225
    u[cap] = X
    down[cap] = Z
    return pos, norm, uv, u, down, idx


def pot():
    profile = [
        (0.246, 0.022),
        (0.251, 0.026),
        (0.254, 0.035),
        (0.254, 0.122),
        (0.252, 0.13),
        (0.247, 0.134),
        (0.229, 0.135),
        (0.226, 0.14),
        (0.175, 0.418),
        (0.173, 0.426),
        (0.168, 0.43),
        (0.155, 0.43),
        (0.151, 0.425),
        (0.148, 0.42),
        (0.144, 0.408),
    ]
    bore = hole([0, 0.408, 0], Y, 0.045)
    # Concentrate fine angular samples around the fracture.
    angles = np.r_[
        np.linspace(-1.02, -0.49, 187, endpoint=False),
        np.linspace(-0.49, tau - 1.02, 180, endpoint=False),
    ]
    rings = []
    for r, y in (
        profile[:8]
        + [
            (0.226 - 0.051 * (y - 0.14) / 0.278, y)
            for y in np.linspace(0.14, 0.418, 133)[1:-1]
        ]
        + profile[8:]
    ):
        radius = r * (1 + 0.002 * np.sin(11 * (pi / 2 - angles) + 18 * y))
        if r >= 0.155 and y >= 0.14:
            radius -= 0.00185 * fracture(angles, y)
        rings.append(
            np.stack(
                [radius * np.sin(angles), angles * 0 + y, radius * np.cos(angles)], 1
            )
        )
    # Reverse angular order to match lathe winding.
    clay = solid(A(rings)[:, ::-1])
    put("body", cut(clay, arch(0.094, 0.094), bore), "Fired clay")
    for a, y in [
        (-0.84, 0.133),
        (0.76, 0.135),
        (-1.29, 0.09),
        (1.28, 0.155),
        (-0.35, 0.411),
    ]:
        radius = 0.23 if y < 0.16 else 0.135
        moss(
            [sin(a) * radius, y, cos(a) * radius],
            [0.019, 0.023 if y < 0.4 else 0.004, 0.012],
            240,
        )
        if y == 0.133:
            for t in np.linspace(0.14, 0.206, 21):
                a1 = a + 0.055 * sin(63 * t)
                r1 = 0.227 - (t - 0.14) * 0.18
                moss([sin(a1) * r1, t, cos(a1) * r1], [0.009, 0.005, 0.008], 14)
    flag(0.298, 0.341, 0.165)


def mug():
    # Axial section of a rolled porcelain lip, inner wall and recessed foot.
    prof = [
        (0.151, -0.29),
        (0.159, -0.29),
        (0.163, -0.285),
        (0.164, -0.271),
        (0.188, -0.268),
        (0.201, -0.257),
        (0.211, -0.232),
        (0.222, 0.19),
        (0.221, 0.198),
        (0.217, 0.205),
        (0.209, 0.208),
        (0.202, 0.205),
        (0.198, 0.198),
        (0.196, 0.181),
        (0.189, -0.205),
        (0.18, -0.217),
    ]
    c = [0, 0.198, 0]
    m = rot(lathe(prof, 144), pi / 2, X).apply_translation(c)
    m = tr.boolean.intersection(
        [m, tr.creation.box([1, 0.6, 1]).apply_translation([0, 0.301, 0])]
    )
    bore = hole([0.028, 0.416, 0.086], [0.12, 0.98, 0], 0.04)
    tools = [
        bore,
        prism([(0.085, 0.411), (0.126, 0.343), (0.173, 0.4)], 0.176, 0.28),
        prism([(-0.224, 0.325), (-0.166, 0.282), (-0.125, 0.338)], 0.184, 0.28),
    ]
    for a in np.linspace(0, 6, 8):
        tools.append(
            ball(
                [0.028 + 0.04 * cos(a), 0.416 - 0.005 * cos(a), 0.086 + 0.04 * sin(a)],
                0.008,
                1,
                0.23,
            )
        )
    put("body", cut(m, *tools), "Chipped porcelain")
    handle = [
        (0.19, 0.158, 0.132),
        (0.253, 0.131, 0.155),
        (0.346, 0.117, 0.148),
        (0.394, 0.119, 0.076),
        (0.397, 0.128, -0.039),
        (0.355, 0.14, -0.125),
        (0.268, 0.155, -0.161),
        (0.19, 0.171, -0.152),
    ]
    put(
        "body",
        tube(handle, lambda t: 0.029 + 0.012 * abs(2 * t - 1) ** 5, 24, 9),
        "Diner handle",
    )
    for pt in CubicSpline(np.arange(8), handle)(np.linspace(0.7, 5, 25)):
        moss(A(pt) + [-0.004, 0.028, 0], [0.014, 0.004, 0.014], 33)
    bank = ball([0, 0.056, -0.016], [0.195, 0.231, 0.292], 5, 0.023)
    bank = tr.boolean.intersection(
        [bank, tr.creation.box([1, 0.6, 1]).apply_translation([0, 0.302, 0])]
    )
    put("earth", cut(bank, arch()), "Packed clay")
    for _i in range(240):
        t = R.uniform(0, pi)
        a = R.uniform(0.49, 1.48)
        x = 0.195 * cos(t) * cos(a)
        y = 0.056 + 0.231 * sin(t) * cos(a)
        z = 0.292 * sin(a) - 0.016
        if abs(x) > 0.089 or y > 0.183:
            put("crumb", ball([x, y, z], R.uniform(0.002, 0.011), 1, 0.2))
    put(
        "silk",
        tube(
            [
                (0.31, 0.115, 0.127),
                (0.316, 0.16, 0.155),
                (0.33, 0.13, 0.193),
                (0.335, 0.094, 0.19),
            ],
            0.009,
            10,
            4,
        ),
        "Team_Accent",
    )
    put(
        "silk",
        rot(
            tr.creation.box([0.048, 0.06, 0.006])
            .subdivide()
            .subdivide()
            .subdivide()
            .subdivide(),
            0.21,
            Z,
        ).apply_translation([0.34, 0.091, 0.193]),
        "Team_Accent",
    )


def oak():
    bank = lathe(
        [
            (0.298, 0.013),
            (0.304, 0.047),
            (0.276, 0.109),
            (0.239, 0.19),
            (0.211, 0.211),
            (0.151, 0.227),
        ],
        124,
        0.044,
    )

    pivot = [0, 0.25, 0]

    def lean(m):
        return rot(m, -0.29, Z, pivot)

    nut = lean(ball([0, 0.293, 0], [0.18, 0.174, 0.18], 5, 0.002))
    bore = hole([0.009, 0.263, 0.18], [0, 0.22, 1], 0.041)
    put("body", cut(nut, bore, arch()), "Oak kernel")
    put("earth", cut(bank, arch(), bore), "Root cellar")
    # Staggered overlapping cupule scales
    cap = lathe(
        [
            (0.184, 0.329),
            (0.205, 0.34),
            (0.208, 0.352),
            (0.21, 0.366),
            (0.207, 0.375),
            (0.195, 0.389),
            (0.165, 0.422),
            (0.123, 0.443),
            (0.078, 0.456),
            (0.026, 0.462),
        ],
        96,
    )
    put("wood", lean(cap), "Cupule")
    for j, (r, y, n) in enumerate(
        [
            (0.194, 0.345, 31),
            (0.2, 0.365, 32),
            (0.19, 0.387, 30),
            (0.17, 0.407, 27),
            (0.143, 0.425, 23),
            (0.11, 0.441, 18),
            (0.077, 0.451, 13),
            (0.045, 0.459, 8),
        ]
    ):
        for i in range(n):
            a = (i + 0.47 * (j % 2)) * tau / n
            m = ball([0, 0, 0], [0.022, 0.033, 0.013], 2, 0.085)
            m.vertices[:, 0] *= 1 + 0.64 * m.vertices[:, 1] / 0.033
            m.vertices[:, 2] -= 0.01 * (m.vertices[:, 1] / 0.033) ** 2
            rot(m, -0.14 - j * 0.19, X)
            rot(m, a, Y)
            m.apply_translation([r * sin(a), y, r * cos(a)])
            put("scale" if R.random() < 0.89 else "wood", lean(m))
    put(
        "wood",
        lean(
            tube(
                [
                    (0, 0.446, 0),
                    (0.005, 0.48, 0),
                    (0.032, 0.516, 0.002),
                    (0.042, 0.536, -0.008),
                ],
                lambda t: 0.026 - 0.008 * t,
                14,
                4,
            )
        ),
    )
    for i in range(22):
        a = (i + 0.19 * R.random()) * tau / 22
        if min(a, tau - a) < 0.48:
            continue
        p = []
        for j, r in enumerate([0.346, 0.309, 0.274, 0.231, 0.184]):
            u = a + 0.09 * sin(j + i)
            r *= 1 - 0.12 * max(0, -cos(u))
            p.append(
                [
                    r * sin(u),
                    [0.023, 0.084, 0.136, 0.193, R.uniform(0.21, 0.263)][j],
                    r * cos(u),
                ]
            )
        put(
            "wood",
            tube(p, lambda t: 0.023 - 0.008 * t, 10, 3),
            "Oak ladder" if i == 2 else "wood",
        )
        if i % 2:
            put(
                "wood",
                tube(
                    [
                        p[1],
                        A(p[2]) + [0.026, 0.018, 0.014],
                        A(p[3]) + [0.061, 0.006, 0.019],
                    ],
                    0.007,
                    8,
                    4,
                ),
            )
        moss(A(p[1]) + [0, 0.013, 0.003], [0.017, 0.012, 0.012], 65)
    for _ in range(160):
        a = R.uniform(0.4, tau - 0.4)
        r = R.uniform(0.211, 0.287)
        put(
            R.choice(["stone", "earth", "crumb"]),
            ball(
                [r * sin(a), 0.216 - (r - 0.211) * 1.53, r * cos(a)],
                R.uniform(0.004, 0.023),
                1,
                0.2,
            ),
        )
    flag(-0.282, 0.392, 0.133, True)


def house():
    body = prism(
        [(-0.2, 0.022), (0.2, 0.022), (0.2, 0.266), (0, 0.436), (-0.2, 0.266)],
        -0.189,
        0.216,
    )

    chimney = tr.creation.box([0.101, 0.177, 0.101]).apply_translation(
        [0.123, 0.372, -0.045]
    )
    bore = hole([0.123, 0.461, -0.045], Y, 0.036)
    put("body", cut(body, arch(), bore), "Gingerbread")
    put("body", cut(chimney, bore), "Chimney")
    for j in range(4):
        a = j * pi / 2
        pts = [
            (
                0.123 + 0.047 * cos(a) + t * sin(a),
                0.46 + 0.002 * sin(t * 140 + j),
                -0.045 + 0.047 * sin(a) - t * cos(a),
            )
            for t in np.linspace(-0.047, 0.047, 20)
        ]
        put("icing", tube(pts, 0.006, 9))
    for side in [-1, 1]:
        roof = prism(
            [
                (-0.004, 0.418),
                (0.237, 0.213),
                (0.26, 0.242),
                (0.009, 0.456),
                (-0.004, 0.455),
            ],
            -0.225,
            0.253,
        )
        if side == -1:
            roof.apply_scale([-1, 1, 1])
        else:
            roof = cut(roof, bore)
        put("body", roof, "Biscuit tiles")
        for z in [0.256, -0.226]:
            p = [
                (
                    side * (0.001 + 0.251 * t),
                    0.45 - 0.214 * t + 0.006 * cos(t * 8 * pi),
                    z,
                )
                for t in np.linspace(0, 1, 97)
            ]
            put("icing", tube(p, 0.012, 12))
        p = [
            (side * 0.249, 0.241 + 0.006 * cos(t * 12 * pi), -0.223 + 0.474 * t)
            for t in np.linspace(0, 1, 109)
        ]
        put("icing", tube(p, 0.012, 12))
        for j in range(13):
            put(
                "icing",
                ball(
                    [side * 0.248, 0.227, -0.214 + 0.038 * j],
                    [0.008, R.uniform(0.019, 0.048), 0.009],
                    2,
                    0.045,
                ),
            )
        for _ in range(440):
            t = R.random()
            put(
                "icing",
                ball(
                    [
                        side * (0.01 + 0.245 * t),
                        0.456 - 0.209 * t,
                        R.uniform(-0.22, 0.165),
                    ],
                    R.uniform(0.0009, 0.0033),
                    0,
                    0.2,
                ),
                "Sugar",
            )
        x = 0.102 * side
        put("icing", tube([(x, 0.019, 0.236), (x, 0.181, 0.236)], 0.017, 24))
        for start in [0, pi]:
            put(
                "candy",
                tube(
                    [
                        (
                            x + 0.015 * sin(t + start),
                            0.022 + 0.155 * t / (pi * 6),
                            0.236 + 0.015 * cos(t + start),
                        )
                        for t in np.linspace(0, 6 * pi, 110)
                    ],
                    0.0046 if start else 0.0026,
                    8,
                ),
            )
        put(
            "icing",
            tube(
                [(side * 0.201, 0.032, 0.217), (side * 0.201, 0.254, 0.217)], 0.006, 10
            ),
        )
    put(
        "icing",
        tube(
            [
                (0, 0.451 + 0.002 * sin(t * 73), t)
                for t in np.linspace(-0.226, 0.256, 70)
            ],
            0.014,
            12,
        ),
    )
    p = [
        (-0.219, 0.178, -0.21),
        (-0.22, 0.136, 0.026),
        (-0.216, 0.154, 0.23),
        (-0.118, 0.174, 0.266),
        (0, 0.225, 0.265),
        (0.105, 0.18, 0.268),
        (0.218, 0.133, 0.244),
        (0.224, 0.125, 0.012),
        (0.218, 0.186, -0.211),
    ]
    wire = CubicSpline(np.arange(9), p)(np.linspace(0, 8, 241))
    put("wood", tube(wire, 0.0016, 7))
    for pt in wire[::10]:
        put("amber", ball(pt, [0.006, 0.007, 0.006], 2), "Fairy lights")
    for side in [-1, 1]:
        put(
            "silk",
            rot(
                ball([0, 0, 0], [0.032, 0.021, 0.011], 2), side * 0.39, Z
            ).apply_translation([side * 0.029, 0.319, 0.228]),
            "Team_Accent",
        )
        put(
            "silk",
            tube(
                [
                    (0, 0.318, 0.229),
                    (side * 0.014, 0.294, 0.232),
                    (side * 0.029, 0.272, 0.226),
                ],
                0.007,
                10,
                6,
            ),
            "Team_Accent",
        )
    put("silk", ball([0, 0.318, 0.238], 0.014), "Team_Accent")
    for _i in range(1450):
        a = R.random() * tau
        r = R.uniform(0.68, 0.955)
        x = 0.47 * r * cos(a)
        z = 0.05 + 0.367 * r * sin(a)
        if abs(x) > 0.11 or z < 0:
            put(
                "icing",
                ball([x, ground(x, z), z], R.uniform(0.001, 0.004), 0, 0.23),
                "Sugar",
            )


for q in map(int, sys.argv[4] or "0123"):
    R = random.Random(307 + q)
    rng = np.random.default_rng(307 + q)
    groups = defaultdict(list)
    recipes = dict(
        body=(
            [[164, 84, 47], [204, 189, 164], [134, 77, 37], [152, 85, 40]][q],
            [0.81, 0.26, 0.47, 0.81][q],
            [0.71, 0.29, 0.48, 0.92][q],
            crops[q],
        ),
        earth=([70, 49, 33], 0.93, 1.27, dirt[q]),
        crumb=([102, 74, 49], 0.84, 1.1, dirt[q]),
        stone=([127, 112, 92], 0.75, 0.73, dirt[q]),
        wood=(
            [107, 73, 47],
            0.8,
            0.87,
            [(154, 800, 177, 834), (213, 830, 229, 877), (305, 597, 323, 612)],
        ),
        scale=([164, 115, 76], 0.71, 0.72, [(216, 626, 288, 667)]),
        moss=([99, 107, 37], 0.95, 1.32, [(151, 273, 173, 296), (190, 377, 215, 396)]),
        silk=([230, 223, 208], 0.72, 0.32, [(408, 217, 452, 243)]),
        dark=([12, 8, 5], 1, 0.19, dirt[q]),
        icing=([248, 244, 233], 0.49, 0.19, [(740, 626, 762, 636)]),
        candy=([178, 19, 31], 0.29, 0.12, [(676, 819, 685, 858)]),
        amber=([255, 176, 58], 0.22, 0.09, crops[q]),
    )
    lip = [0.243, 0.247, 0.255, 0.213][q]
    base()
    [pot, mug, oak, house][q]()
    shaft(False)
    shaft(True)
    export()
