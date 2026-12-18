"""Run with Blender bpy. Local food axes are length, up and lateral."""

from collections import defaultdict

import bpy
import numpy as np
from numpy import cos, pi, sin, sqrt

bpy.ops.wm.read_factory_settings(use_empty=True)
parts = defaultdict(list)
up = np.array([0.0, 1.0, 0.0])


def unit(v):
    return v / np.linalg.norm(v, axis=-1, keepdims=True)


def xyz(*a):
    return np.stack(np.broadcast_arrays(*a), -1)


def lin(n):
    return np.linspace(0, 1, n + 1)[:, None]


def grid(k, v, u, w, reverse=False):
    rows, cols = v.shape[:2]
    a = np.arange(rows * cols).reshape(rows, cols)[:-1, :-1].ravel()
    f = np.vstack([xyz(a, a + 1, a + cols), xyz(a + 1, a + cols + 1, a + cols)])
    parts[k].append(
        (v.reshape(-1, 3), f[:, ::-1] if reverse else f, xyz(u, w).reshape(-1, 2))
    )


def tube(k, p, r, n=12):
    t = unit(np.gradient(p, axis=0))
    x = unit(np.cross(t, [0, 0, 1] if abs(t[:, 2]).max() < 0.999 else up))
    y = np.cross(t, x)
    a = lin(n).T * 2 * pi
    v = p[:, None, :] + np.array(r).reshape(-1, 1, 1) * (
        cos(a)[..., None] * x[:, None, :] + sin(a)[..., None] * y[:, None, :]
    )
    grid(k, v, a / (2 * pi), lin(len(p) - 1))


def save(name, food=False):
    result = {}
    for k, group in parts.items():
        vs, fs, us = zip(*group)
        v = np.vstack(vs)
        f = np.vstack(
            [
                face + offset
                for face, offset in zip(fs, np.cumsum([0] + list(map(len, vs))))
            ]
        )
        if food:
            x, y, z = v.T
            v = xyz((z - x) / sqrt(2), y, (-x - z) / sqrt(2))
        mesh = bpy.data.meshes.new(k)
        mesh.from_pydata(v.tolist(), [], f.tolist())
        mesh.update()
        mesh.polygons.foreach_set("use_smooth", np.ones(len(f), dtype=bool))
        normals = np.empty(len(v) * 3, dtype="f")
        mesh.vertices.foreach_get("normal", normals)
        normals = normals.reshape(-1, 3)
        # Weld normals across UV splits while retaining separate texture coordinates.
        _, ix = np.unique(np.round(v, 7), axis=0, return_inverse=True)
        summed = np.zeros_like(v)
        np.add.at(summed, ix, normals)
        normals = summed[ix]
        normals[np.linalg.norm(normals, axis=1) < 1e-7] = up
        result.update(
            {"v_" + k: v, "f_" + k: f, "n_" + k: unit(normals), "u_" + k: np.vstack(us)}
        )
        bpy.data.meshes.remove(mesh)
    np.savez(name + "_mesh.npz", **result)
    parts.clear()


def arm(j):
    name = "hyper_arm" + str(j)
    d = np.load(name + ".npz")
    # The original two molds share the same shoulder equator and hand topology.
    i = 2458
    v = d["v"][i:].copy()
    f = d["f"] - i
    f = f[f.min(1) >= 0]
    uv = d["u"][i:]
    center = v[:56].mean(0)
    axis = unit(center - v[57:113].mean(0))
    axis[1] = 0
    axis = unit(axis)
    length = (v - center) @ (-axis)
    bow = np.sin(pi * np.clip(length / 0.82, 0, 1)) ** 3
    v[:, 2] += (0.010 if j == 1 else 0.003) * bow
    v[:, 1] += 0.003 * bow
    parts["Vinyl"].append((v, f, uv))
    radial = v[:57] - center
    # Profile is measured in thousandths, from shoulder equator toward the snap.
    profile = [
        (0, 41),
        (5, 40.75),
        (10, 39.9),
        (15, 38.4),
        (20, 36.2),
        (24, 33.6),
        (28, 30),
        (31, 26),
        (32, 25),
        (33, 25),
    ]

    def lathe(k, profile):
        x, r = np.array(profile).T
        a = (
            center
            + axis * x[:, None, None] * 0.001
            + radial[None, :, :] * r[:, None, None] / 41
        )
        grid(k, a, lin(56).T, uv[0, 1] + x[:, None] * 0.0035)

    lathe("Vinyl", profile)
    lathe("Recess", [(33, 25), (34, 24), (35, 24), (35.2, 27)])
    lathe(
        "Bearing",
        [
            (35.2, 27),
            (35.2, 32),
            (35.6, 33.5),
            (36.6, 34),
            (41, 34),
            (42, 33.6),
            (42.7, 32.7),
            (42.7, 30),
            (42.3, 29.4),
            (41, 29),
        ],
    )
    lathe("Recess", [(41, 29), (40.7, 28.4), (40.7, 27.5), (41.5, 27)])
    lathe(
        "Bearing", [(41.5, 27), (42, 26.3), (42, 20), (41.6, 19), (40, 18.4), (40, 14)]
    )
    lathe(
        "Snap",
        [
            (40, 14),
            (41, 13.3),
            (43, 13),
            (57, 13),
            (58, 14),
            (58, 18.5),
            (59, 19.5),
            (61, 20),
            (64, 19.7),
            (69, 18),
            (73, 15.5),
            (75, 13),
            (75.4, 11),
            (75.4, 9),
            (74.8, 8),
            (71, 7.6),
        ],
    )
    lathe("Recess", [(71, 7.6), (68, 7.4), (67, 6.5), (67, 0.01)])
    for idx in [0, 28]:
        rings = v[: 57 * 94].reshape(-1, 57, 3)
        p = rings[:, idx]
        n = unit(p - rings[:, :56].mean(1))
        tube(
            "Seam",
            p - n * 0.00026,
            0.00044 * np.minimum(1.0, np.sin(np.linspace(0.01, 3.13, len(p))) * 6),
            8,
        )
    save(name)


def fleck(k, center, size):
    a = lin(7).T * 2 * pi
    b = (lin(5) - 0.5) * 3.13
    v = xyz(sin(b), cos(b) * cos(a), cos(b) * sin(a))
    grid(
        k,
        center + size * v * (1 + rng.uniform(-0.2, 0.2, v.shape[:2] + (1,))),
        a / 6,
        b / 3,
    )


def food(s):
    global rng
    rng = np.random.default_rng(312)

    def axis(x):
        return 0.104 + 0.137 * np.minimum(x, 0) if s < 5 else 0 * x + 0.011

    def noise(x, a):
        return (
            0.0016 * sin(30 * x + 3 * a)
            + 0.0011 * sin(61 * x - 5 * a)
            + 0.0008 * cos(95 * x + 8 * a)
            + 0.00055 * sin(241 * x + 17 * a) * cos(116 * x - 5 * a)
            + 0.00055 * cos(443 * x - 31 * a)
        )

    def radius(x, a):
        base = 0.104 + 0.003 * sin(13 * x) + 0.0015 * cos(3 * a + 7 * x)
        return base * sqrt(
            np.maximum(
                0.0001,
                1
                - (np.clip((0.108 - x) / 0.108, 0, 1)) ** 2
                - (np.clip((x - 0.50) / 0.121, 0, 1)) ** 2,
            )
        ) + noise(x, a)

    def bite(a):
        return (
            [0, 0.621, 0.494, 0.303, 0.135][s]
            - [0, 0, 0.086, 0.038, 0.029][s] * cos(a)
            + 0.012 * sin(3 * a + 0.4)
            + 0.005 * cos(8 * a)
            + 0.003 * sin(17 * a)
            + 0.002 * cos(29 * a)
        )

    def radial(k, x, r, a, rev=False):
        grid(k, xyz(x, axis(x) + r * cos(a), r * sin(a)), a * 0.43, x * 4.1, rev)

    a = lin(96).T * 2 * pi
    end = [0, 0.365, 0.365, 0.393, 0.391, 0.67][s]
    x = np.array(
        [
            -0.48,
            -0.4798,
            -0.479,
            -0.477,
            -0.46,
            -0.35,
            -0.21,
            -0.10,
            0,
            0.1,
            0.25,
            end - 0.045,
            end - 0.019,
            end - 0.003,
            end,
        ]
    )[:, None]
    r = np.array(
        [
            0.0001,
            0.009,
            0.0106,
            0.011,
            0.011,
            0.011,
            0.011,
            0.011,
            0.011,
            0.011,
            0.011,
            0.011,
            0.009,
            0.007,
            0.0001,
        ]
    )[:, None]
    h = lin(32).T * 2 * pi
    if s == 5:
        x = x + np.clip((x - 0.60) * 20, 0, 1) * (
            0.002 * sin(h * 5) + 0.001 * cos(h * 9)
        )
    grid("Birch", xyz(x, axis(x) + r * cos(h), r * sin(h)), h * 0.08, x * 1.6)
    # Tapered tail of the dipped batter.
    t = lin(32)
    x = (
        (-0.071 + 0.102 * t if s < 5 else -0.017 + 0.034 * t)
        + 0.006 * sin(3 * a + 4 * t)
        + 0.003 * cos(7 * a)
    )
    r = (
        0.010 + 0.011 * t**0.38 + 0.044 * t**3
        if s < 5
        else 0.010 + 0.009 * sin(pi * t) ** 0.4
    )
    radial(
        "Toast",
        x,
        (r + 0.63 * noise(x, a) + 0.001 * sin(9 * a + 3 * t))
        * (1 if s < 5 else 1 - 0.45 * np.minimum(cos(a), 0) ** 2),
        a,
    )
    if s == 5:
        for i in range(37):
            x = rng.uniform(-0.06, 0.63)
            z = rng.choice([-1, 1]) * rng.uniform(0.018, 0.066)
            r = rng.uniform(0.001, 0.004)
            fleck(
                "Fritter" if i % 3 else "Crumb", [x, r, z], np.array([1.4, 1, 1.1]) * r
            )
        for i in range(16):
            x = rng.uniform(-0.01, 0.61)
            h = rng.uniform(-1.3, 1.3)
            fleck(
                "Toast",
                [x, 0.011 + 0.011 * cos(h), 0.011 * sin(h)],
                rng.uniform(0.001, 0.003),
            )
        t = lin(28)[:, 0]
        tube(
            "Mustard",
            xyz(0.036 + 0.06 * t, 0.022 + 0.0004 * sin(11 * t), 0.003 * sin(6 * t)),
            0.004 * sin(pi * t) ** 0.7 + 0.00005,
        )
    else:
        t = lin(144)
        if s == 1:
            x = 0.3105 * (1 - cos(0.001 + 3.139 * t))
            r = (
                radius(x, a) - noise(x, a) * (1 - np.minimum(1.0, (1 - t) * 10))
            ) * np.minimum(1, 100 * np.minimum(t, 1 - t) + 0.001)
        else:
            x = 0.0001 + (bite(a) - 0.0001) * t**1.18
            r = radius(x, a)
        radial(
            "Fritter", x, r + rng.normal(0, 0.00068, r.shape) * sin(pi * t) ** 0.22, a
        )
        if s > 1:
            b = lin(23)
            outer = radius(bite(a), a)
            r = outer * (1 - b) + 0.049 * b
            x = (
                bite(a)
                - 0.019 * sin(pi * b) ** 0.65
                + 0.004 * sin(a * 9 + b * 11) * sin(pi * b)
            )
            if s == 2:
                x -= np.maximum(bite(a) - 0.505, 0) * b**1.6
            x += rng.normal(0, 0.0024, x.shape) * sin(pi * b) ** 0.4
            grid(
                "Butter crumb",
                xyz(x, axis(x) + r * cos(a), r * sin(a)),
                a * 0.52,
                b * 0.36,
            )
            for i in range(250):
                ii = rng.integers(1, 22)
                jj = rng.integers(96)
                h = a[0, jj]
                rr = r[ii, jj]
                fleck(
                    "Crumb" if i % 4 == 0 else "Butter crumb",
                    [x[ii, jj], 0.104 + rr * cos(h), rr * sin(h)],
                    rng.uniform(0.001, 0.0046),
                )
            t = lin(52)
            if s == 2:
                x = 0.276 + 0.284 * t
                r = 0.056 * sqrt(1 - np.clip((x - 0.502) / 0.058, 0, 0.999999) ** 2)
            else:
                x = (
                    0.046
                    + (
                        [0, 0, 0, 0.329, 0.158][s]
                        - 0.046
                        - 0.014 * cos(a)
                        + 0.002 * sin(5 * a)
                        + 0.0015 * cos(11 * a)
                    )
                    * t
                )
                r = 0.055 + 0.001 * sin(5 * a + 12 * x) - 0.003 * t**20
            radial(
                "Smoked casing",
                x,
                r + 0.0006 * cos(7 * a + 52 * x) * (1 - t**6 if s == 2 else 1),
                a,
            )
            if s > 2:
                b = lin(17)
                r = (r[-1] + 0.0006 * cos(7 * a + 52 * x[-1])) * (1 - 0.98 * b)
                x = (
                    np.mean(x[-1])
                    - 0.014 * cos(a) * (1 - b)
                    + (x[-1] - np.mean(x[-1]) + 0.014 * cos(a)) * (1 - b) ** 5
                    - 0.004 * b
                    + rng.normal(0, 0.00052, r.shape) * sin(pi * b)
                )
                grid(
                    "Cured meat",
                    xyz(x, axis(x) + r * cos(a), r * sin(a)),
                    r * cos(a) * 4,
                    r * sin(a) * 4,
                )
        if s <= 3:
            t = np.linspace(0, 1, 450)
            x = 0.067 + t * ([0, 0.504, 0.39, 0.235][s])
            h = 0.415 * sin(44 * x + 2.94) + 0.04 * sin(17 * x)
            if s > 1:
                cut = np.where(x > np.array([bite(q) for q in h]) - 0.004)[0]
                if len(cut):
                    x, h = x[: cut[0]], h[: cut[0]]
            r = radius(x, h) - noise(x, h) + 0.004 + 0.001 * sin(30 * x + 3 * h)
            rad = 0.0117 * (1 + 0.05 * sin(76 * x))
            p = xyz(x, axis(x) + r * cos(h), r * sin(h))
            length = np.r_[0, np.cumsum(np.linalg.norm(np.diff(p, axis=0), axis=1))]
            edge = np.minimum(length, length[-1] - length)
            rad *= sqrt(1 - np.clip(1 - edge / 0.011, 0, 0.9999) ** 2)
            tube("Mustard", p, rad, 24)
    save("hyper_corndog_s" + str(s), True)


for j in [1, 2]:
    arm(j)
for j in range(1, 6):
    food(j)
