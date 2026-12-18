import math
import random
import sys
from math import cos, sin, tau

import numpy as np
from mesh import Tile
from PIL import Image, ImageDraw
from scipy.ndimage import gaussian_filter as blur
from scipy.ndimage import map_coordinates

N = 2048
S = 1.08
sheet = Image.open(sys.argv[1]).convert("RGB")


def noise(n, w=None):
    return np.asarray(
        Image.fromarray(rng.standard_normal((n, w or n), dtype="f")).resize(
            (N, N), Image.Resampling.BICUBIC
        )
    )


def sat(v):
    return np.clip(v, 0, 1)


def tint(v, c):
    return v[..., None] * np.array(c, "f")


def joint(x):
    return (
        0.09
        - 0.19 * x
        + 0.025 * np.sin(12 * x)
        + 0.011 * np.sin(32 * x)
        + 0.007 * np.sin(71 * x)
    )


def fork(y):
    return -0.15 + 0.42 * y + 0.05 * np.sin(10 * y) + 0.02 * np.sin(28 * y)


def sample(h, x, y):
    return map_coordinates(
        h,
        [(1 - y / S) * (N - 1) / 2, (1 + x / S) * (N - 1) / 2],
        order=1,
        mode="nearest",
    )


def material(rgb, detail, rough, metal, ao):
    dy, dx = np.gradient(detail)
    vec = np.stack([-dx, dy, np.ones_like(dx)], 2)
    norm = 127.5 + 127.5 * vec / np.linalg.norm(vec, axis=2, keepdims=True)
    orm = np.stack(np.broadcast_arrays(ao, rough, metal), 2) * 255
    return rgb, norm, orm


def surface(i):
    v = np.linspace(-S, S, N, dtype="f")
    x, y = np.meshgrid(v, -v)
    a = noise(9)
    b = noise(49)
    c = noise(320)
    grain = noise(N)
    # Sample the relevant photographic panel, avoiding the gutters.
    crop = [
        (4, 4, 332, 375),
        (350, 39, 594, 127),
        (802, 163, 893, 239),
        (1014, 4, 1338, 374),
    ][i]
    photo = np.asarray(sheet.crop(crop).resize((N, N), Image.Resampling.LANCZOS), "f")
    lum = photo.mean(2)
    hi = lum - blur(lum, 6)
    micro = grain * 0.13 + c * 0.18 + hi * 0.014
    ao = 0.96 + np.minimum(micro, 0) * 0.35
    metal = 0
    if i == 0:
        # Center the pith and replace the photographed resin with geometry.
        src = np.asarray(sheet, "f")
        u = 176 + x * 172
        v = 172 - y * 180
        mask = (u - 271) ** 2 + (v - 142) ** 2 < 19**2
        u[mask] = 352 - u[mask]
        v[mask] = 344 - v[mask]
        rgb = np.stack(
            [
                map_coordinates(ch, [np.clip(v, 5, 373), np.clip(u, 5, 330)], order=1)
                for ch in src.transpose(2, 0, 1)
            ],
            2,
        )
        l = rgb.mean(2)
        rad = np.hypot(x + 0.02, y - 0.01)
        phase = rad * 216 + 1.6 * a + 0.46 * b + 0.09 * c
        ring = (0.5 + 0.5 * np.cos(phase)) ** 4
        split = sat((78 - l) / 48) * sat((1 - rad) * 8)
        cut = blur(split, 2)
        h = (
            0.266
            - 0.056 * x
            + 0.029 * y
            + 0.004 * a
            - 0.004 * ring
            - 0.067 * cut
            + 0.0015 * c
        )
        rgb = (
            rgb
            * (0.94 + 0.11 * grain + 0.04 * c - 0.15 * ring - 0.36 * split)[..., None]
        )
        detail = 0.016 * l - 0.88 * ring + 0.25 * grain + 0.19 * c
        rough = 0.7 + micro * 0.2
        ao -= cut * 0.64
    elif i == 1:
        d = (
            np.minimum(
                abs(y - joint(x)), abs(x - fork(y)) + 0.95 * np.maximum(y - 0.1, 0)
            )
            + 0.006 * b
            + 0.004 * c
        )
        crack = sat((0.032 - d) / 0.025)
        edge = sat((0.064 - d) / 0.048)
        grit = noise(750)
        pit = sat((-grit - 1.2) * 1.6)
        h = (
            0.189
            + 0.003 * a
            + 0.002 * b
            + 0.002 * c
            - 0.091 * blur(crack, 2)
            - 0.011 * edge
            - 0.004 * pit
        )
        hair = Image.new("L", (N, N))
        draw = ImageDraw.Draw(hair)
        for start in [-0.85, -0.54, 0.01, 0.32, 0.72]:
            u, v = start, joint(start)
            angle = random.choice([1, -1]) * U(0.69, 2.58)
            for step in range(46):
                a0 = angle + U(-0.82, 0.82)
                u1, v1 = u + 0.009 * cos(a0), v + 0.009 * sin(a0)
                draw.line(
                    (
                        (1 + u / S) * 1024,
                        (1 - v / S) * 1024,
                        (1 + u1 / S) * 1024,
                        (1 - v1 / S) * 1024,
                    ),
                    int(245 - step * 4),
                    max(1, 5 - step // 9),
                )
                u, v = u1, v1
        fissure = np.asarray(hair, "f") / 255
        h -= 0.009 * blur(fissure, 2)
        micro -= fissure
        gray = (
            153
            - 102 * fissure
            + 8 * a
            + 5 * b
            + 12 * c
            + 13 * grain
            + 0.58 * (lum - 160)
            - 66 * pit
        )
        rgb = tint(gray * (1 - 0.68 * crack - 0.19 * edge), (1.05, 0.995, 0.91))
        detail = micro * 1.5 + 0.27 * grit - 0.58 * pit - 0.7 * edge
        rough = 0.77 + micro * 0.24
        ao -= crack * 0.75 + pit * 0.15
    elif i == 2:
        lines = Image.new("L", (N, N))
        draw = ImageDraw.Draw(lines)
        for k in range(2200):
            u, v = U(0, N), U(0, N)
            t = U(0, tau)
            r = U(6, 320)
            draw.line(
                (u, v, u + r * cos(t), v + r * sin(t)),
                random.randint(30, 190),
                random.choice([1, 1, 1, 2]),
            )
        scratch = np.asarray(lines, "f") / 255
        brush = noise(N, 7)
        d = abs(x + 0.21)
        rust = sat((0.042 - d + 0.012 * b + 0.008 * c) * 28)
        for q in np.linspace(-0.84, 0.84, 7):
            rust = np.maximum(
                rust,
                sat((0.082 - np.hypot(x + 0.096, y - q) + 0.012 * b + 0.008 * c) * 45),
            )
        r = np.hypot((x - 0.45) * 0.87, y - 0.32) + 0.057 * a + 0.016 * b + 0.003 * c
        oil = sat((0.25 - r) * 42)
        gray = (
            147
            + 10 * a
            + 5 * b
            + 4 * c
            + 3 * grain
            + 6 * brush
            + 64 * scratch
            + 0.54 * (lum - 138)
            - 24 * (x < -0.21)
        )
        rgb = tint(gray, (0.91, 0.98, 1.06))
        rgb = rgb * (1 - rust[..., None] * 0.95) + tint(
            rust * (1 + 0.15 * c + 0.14 * grain), (74, 32, 11)
        )
        rgb += np.stack(
            [oil * (15 * np.cos(r * 47 + q + 1.3 * a) - 41) for q in (0, 2, 4)], 2
        )
        h = 0.121 + 0.009 * (x < -0.21) - 0.017 * sat((0.014 - d) * 130)
        detail = (
            0.048 * brush
            + 0.07 * c
            + 0.04 * grain
            - 0.45 * scratch
            + 0.25 * rust * grain
        )
        rough = 0.39 + 0.04 * b + 0.05 * brush + 0.27 * rust - 0.145 * oil
        metal = 0.94 - 0.68 * rust - 0.22 * oil
        ao -= 0.53 * rust
    else:
        d = x - 0.42 * y - 0.4 + 0.135 * np.sin(4.3 * y) + 0.026 * a + 0.005 * b
        wet = sat(0.53 + d * 8)
        phase = (
            19 * (y + 0.35 * x)
            + 1.66 * np.sin(5 * x + 2 * y)
            + 0.64 * np.cos(9 * y - 4 * x)
            + 0.36 * a
        )
        wave = np.sin(phase) + 0.26 * np.sin(2 * phase - 0.8)
        h = (
            0.205
            + 0.013 * a
            + 0.003 * b
            + 0.0016 * c
            - 0.077 * wet
            + (0.041 * wave + 0.009 * np.cos(8 * x + 7 * y)) * (1 - 0.95 * wet)
        )
        gray = 198 + 0.53 * (lum - 178) + 6 * a + 5 * b + 10 * c + 17 * grain + 5 * wave
        rgb = tint(gray, (1.066, 0.893, 0.665)) - tint(wet * gray, (0.41, 0.42, 0.35))
        detail = (micro * 1.55 + 0.18 * grain) * (1 - 0.66 * wet)
        rough = 0.78 + 0.2 * micro - 0.54 * wet
        ao += 0.038 * wave
    return h, material(rgb, detail, rough, metal, ao)


def slab(i):
    h, maps = surface(i)
    top = T.mat(
        ["Quartered oak", "Exposed aggregate", "Galvanized sheet", "Quartz strand"][i],
        rough=1,
        metal=1,
        maps=maps,
    )
    n = [321, 289, 201, 225][i]
    v = np.linspace(-1, 1, n)
    x, y = np.meshgrid(v, v)
    theta = np.arctan2(y, x)
    r = np.maximum(abs(x), abs(y))
    if i == 0:
        f = (
            1
            + 0.022 * np.sin(5 * theta)
            + 0.018 * np.cos(9 * theta)
            + 0.009 * np.sin(31 * theta)
            + 0.005 * np.sin(87 * theta)
        )
        x, y = x * np.sqrt(1 - y * y * 0.5) * f, y * np.sqrt(1 - x * x * 0.5) * f
    else:
        k = np.maximum(0, abs(x) + abs(y) - 1.915)
        x -= np.sign(x) * k * 0.36
        y -= np.sign(y) * k * 0.36
    z = sample(h, x, y) - 0.015 * sat((r - 0.976) / 0.024) ** 2
    T.grid(top, x, y, z, ((1 + x / S) / 2, (1 - y / S) / 2))

    def rim(a):
        return np.r_[a[0, :-1], a[:-1, -1], a[-1, :0:-1], a[:0:-1, 0]]

    X, Y, Z = map(rim, (x, y, z))
    t = np.array([0, 0.045, 0.093, 0.18, 0.31, 0.46, 0.6, 0.73, 0.86, 0.94, 0.985, 1])[
        :, None
    ]
    scale = 1 - 0.027 * sat((0.1 - t) * 10)
    side = 1
    if i == 0:
        angle = np.arctan2(Y, X) + 0.024 * t
        furrow = (
            0.5
            + 0.5
            * np.sin(64 * angle + 2 * np.sin(21 * angle) + np.sin(15 * angle + 6 * t))
        ) ** 3
        scale = (
            scale
            + 0.028 * (1 - t)
            + np.sin(t * np.pi)
            * (0.026 - 0.054 * furrow + 0.012 * rng.standard_normal(furrow.shape))
        )
        side = (0.45 + 0.45 * t) * (1 - 0.6 * furrow)
    elif i != 2:
        scale = scale + np.sin(np.pi * t) * rng.normal(0, 0.005, (len(t), len(X)))
    # Strip UVs along the edge preserve grain at grazing angles.
    edge = T.mat(
        ["Fissured bark", "Cement cut", "Forged edge", "Sand strata"][i],
        rough=1,
        metal=1,
    )
    import copy

    mat = T.doc["materials"]
    mat[edge] = copy.deepcopy(mat[top])
    mat[edge]["name"] = ["Fissured bark", "Cement cut", "Forged edge", "Sand strata"][i]
    u = np.linspace(0, 4, len(X) + 1)[None, :]

    def close(a):
        return np.concatenate([a, a[:, :1]], 1)

    col = (
        [0.34, 0.215, 0.135],
        [0.68, 0.65, 0.62],
        [0.5, 0.54, 0.61],
        [0.88, 0.77, 0.62],
    )[i]
    shade = (0.69 + 0.31 * t) * side
    T.grid(
        edge,
        close(scale * X),
        close(scale * Y),
        close(t * Z),
        np.broadcast_arrays(u, 0.31 - 0.124 * t),
        col=tint(close(np.broadcast_to(shade, (len(t), len(X)))), col),
    )
    floor = T.mat("Underside", (0.085, 0.057, 0.034) if i == 0 else (0.19, 0.16, 0.13))
    T.grid(
        floor,
        np.stack([X * 0, scale[0] * X]),
        np.stack([Y * 0, scale[0] * Y]),
        0,
        wrap=True,
    )
    return h


U = random.uniform


def ground(x, y):
    return float(sample(H, np.array([x]), np.array([y]))[0])


def pool(sap):
    m = T.mat(
        "Amber resin" if sap else "Rain lens",
        (1, 0.32, 0.006) if sap else (0.47, 0.69, 0.83),
        0.066 if sap else 0.055,
        0,
        trans=0.83 if sap else 0.71,
        ior=1.54 if sap else 1.333,
    )
    for x, y, rx, ry, h in (
        [
            (0.516, 0.165, 0.157, 0.109, 0.053),
            (0.35, 0.049, 0.036, 0.032, 0.026),
            (0.68, 0.27, 0.026, 0.024, 0.022),
            (0.278, 0.004, 0.015, 0.014, 0.011),
        ]
        if sap
        else [
            (0.52, -0.302, 0.336, 0.209, 0.013),
            (0.165, -0.36, 0.049, 0.043, 0.014),
            (0.31, -0.57, 0.089, 0.045, 0.012),
            (0.81, -0.545, 0.04, 0.024, 0.013),
        ]
    ):
        a = np.arange(112) * tau / 112
        r, t = np.array(
            [
                (0, -1),
                (0.9, -0.75),
                (1, 0),
                (0.991, 0.36),
                (0.944, 0.63),
                (0.8, 0.83),
                (0.56, 0.954),
                (0.28, 0.994),
                (0, 1),
            ]
        ).T[:, :, None]
        r = r * (
            1
            + (0.084 if sap else 0.105)
            * (
                np.sin(3 * a + 9 * x)
                + 0.65 * np.sin(5 * a)
                + 0.55 * np.cos(7 * a)
                + 0.21 * np.sin(16 * a)
            )
        )
        u = rx * r * np.cos(a)
        v = ry * r * np.sin(a) + 0.35 * u
        z = (0.265 - 0.056 * (x + u) + 0.029 * (y + v) if sap else 0.19) + np.where(
            t < 0, t * 0.023, t * h
        )
        T.grid(m, x + u, y + v, z, wrap=True)


def tufts(stump):
    m = T.mat("Cushion moss" if stump else "Joint moss")
    leaf = T.mat("Spore tips" if stump else "Bent grass", rough=0.57)
    for k in range(60 if stump else 22):
        if stump:
            a = random.choice([-0.94, -1.2, 1.02, 2.89, 3.53, 0.24]) + U(-0.18, 0.18)
            r = U(0.82, 0.975)
            x, y = r * cos(a), r * sin(a)
        else:
            x = U(-0.9, 0.85)
            y = joint(x)
            if k % 3 == 0:
                y = U(-0.87, -0.15)
                x = fork(y)
        for j in range(15 if stump else 6):
            u = x + U(-0.062, 0.062)
            v = y + U(-0.058, 0.058) if stump else y + U(-0.019, 0.019)
            if stump and math.hypot(u, v) > 0.975:
                continue
            z = ground(u, v)
            r = U(0.007, 0.029) if stump else U(0.009, 0.022)
            color = np.array([0.062, 0.114, 0.009]) * U(0.17, 1.18)
            T.oval(m, u, v, z, r, r * 0.86, r * 0.66, n=6, col=color, jitter=0.34)
            for _ in range(12 if stump else 4):
                a = U(0, tau)
                w = U(0.001, 0.0035) if stump else U(0.002, 0.007)
                dx, dy = cos(a), sin(a)
                length = U(0.024, 0.057) if stump else U(0.042, 0.158)
                t = np.array([0, 0.46, 0.77, 1])[:, None]
                s = w * np.array([-1, 0, 1])[None, :] * (1 - t)
                bend = U(0.12, 0.85) * r + length * t * t * U(0.25, 0.96)
                c = tint(0.36 + 1.05 * t, [0.175, 0.266, 0.018]) * U(0.24, 1.25)
                T.grid(
                    leaf,
                    u + bend * dx - s * dy,
                    v + bend * dy + s * dx,
                    z + length * (t - 0.19 * t**4) - abs(s),
                    col=c,
                )
    T.doc["materials"][leaf]["doubleSided"] = True


def scatter(beach):
    stone = T.mat(
        "Tide pebbles" if beach else "Loose gravel", rough=0.36 if beach else 0.8
    )
    grit = T.mat("Glinting quartz" if beach else "Chips", rough=0.23 if beach else 0.73)
    if beach:
        shell = T.mat("Fluted shell fragments", rough=0.42)
        T.doc["materials"][shell]["doubleSided"] = True
    for j in range(1180 if beach else 820):
        x, y = U(-0.94, 0.94), U(-0.94, 0.94)
        if beach and j < 84:
            x = 0.4 + 0.42 * y - 0.135 * sin(4.3 * y) + U(-0.16, 0.16)
        if not beach and j < 26:
            y = joint(x) + U(-0.073, 0.073)
        if not beach and ((x - 0.52) / 0.36) ** 2 + ((y + 0.302) / 0.27) ** 2 < 1:
            continue
        z = ground(x, y)
        a = U(0, tau)
        r = U(0.016, 0.053) if j < 44 else U(0.003, 0.011) * (2 if j < 250 else 1)
        if beach and j % 5 == 0 and j < 125:
            r = U(0.024, 0.081)
            t = np.linspace(0.06, 1, 8)[:, None]
            p = np.linspace(-0.86, 0.86, 37)[None, :]
            v = t * r * (1 + 0.027 * np.cos(31 * p))
            shade = tint(
                (0.74 + 0.15 * np.cos(t * 12) + 0.11 * np.cos(p * 31)),
                random.choice([[1, 0.86, 0.68], [0.98, 0.6, 0.41], [0.93, 0.86, 0.75]]),
            )
            sx, sy = x + v * np.cos(p + a), y + v * np.sin(p + a)
            T.grid(
                shell,
                sx,
                sy,
                sample(H, sx, sy)
                + r
                * (
                    0.36 * np.sin(t * 3) * np.cos(p * 1.3)
                    + 0.046 * np.cos(31 * p) * t
                    + 0.035
                ),
                col=shade,
            )
            continue
        color = np.array(
            random.choice(
                [
                    [0.093, 0.078, 0.065],
                    [0.43, 0.278, 0.16],
                    [0.31, 0.31, 0.294],
                    [0.85, 0.72, 0.56],
                    [0.112, 0.139, 0.148],
                ]
            )
        ) * U(0.61, 1.22)
        T.oval(
            stone if j < 140 else grit,
            x,
            y,
            z,
            r,
            r * U(0.49, 0.89),
            r * U(0.28, 0.78),
            a,
            12 if beach and j < 50 else 6,
            color,
            0.05 if beach else 0.19,
        )


def steel():
    plate = T.mat("Raised lozenges", (0.36, 0.418, 0.48), 0.37, 0.92)
    for i in range(5):
        for j in range(13):
            x = -0.9 + 0.144 * i
            y = -0.895 + 0.149 * j
            T.oval(
                plate,
                x,
                y,
                0.129,
                0.098,
                0.022,
                0.023,
                (-1) ** (i + j) * 0.785,
                20,
                profile=[(0, -0.25), (1, 0), (0.94, 0.42), (0.71, 0.82), (0, 1)],
            )
    washer = T.mat("Oxidized washers", (0.123, 0.065, 0.026), 0.51, 0.75)
    cap = T.mat("Chamfered hex bolts", (0.28, 0.288, 0.29), 0.31, 0.96)
    T.hex = cap
    for j, y in enumerate(np.linspace(-0.84, 0.84, 7)):
        x = -0.096
        T.oval(
            washer,
            x,
            y,
            0.123,
            0.068,
            0.068,
            0.009,
            n=32,
            profile=[(0, -1), (1, -0.64), (1, 0.64), (0.96, 1), (0, 1)],
        )
        T.oval(
            cap,
            x,
            y,
            0.131,
            0.051,
            0.051,
            0.04,
            U(0, 1),
            6 if j % 2 == 0 else 24,
            profile=[
                (0, -0.1),
                (0.9, 0),
                (1, 0.12),
                (1, 0.16),
                (1, 0.77),
                (1, 0.78),
                (0.86, 0.98),
                (0.8, 1),
                (0, 1),
            ],
        )
    dust = T.mat("Sawdust")
    for j in range(540):
        x, y = random.choice(
            [(0.255, -0.57), (0.72, -0.35), (-0.52, 0.31), (0.12, 0.65)]
        )
        x += random.gauss(0, 0.105)
        y += random.gauss(0, 0.14)
        if max(abs(x), abs(y)) > 0.959:
            continue
        r = U(0.002, 0.008)
        if x < -0.21:
            ix, iy = round((x + 0.9) / 0.144), round((y + 0.895) / 0.149)
            dx, dy = x + 0.9 - 0.144 * ix, y + 0.895 - 0.149 * iy
            if abs(dx - (-1) ** (ix + iy) * dy) < 0.041:
                continue
        T.oval(
            dust,
            x,
            y,
            ground(x, y) + 0.001,
            r * U(1, 3.8),
            r * 0.69,
            r * 0.76,
            U(0, tau),
            5,
            np.array([0.75, 0.446, 0.16]) * U(0.4, 1.2),
            0.22,
        )


for i, name in enumerate(["stump", "concrete", "metal", "sand"]):
    if sys.argv[2:] and name not in sys.argv[2:]:
        continue
    random.seed(443 + i)
    rng = np.random.default_rng(172 + i)
    T = Tile(name)
    H = slab(i)
    if i < 2:
        tufts(i == 0)
        pool(i == 0)
    if i in [1, 3]:
        scatter(i == 3)
    if i == 2:
        steel()
    T.save()
