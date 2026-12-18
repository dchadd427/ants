import json
import struct
from collections import defaultdict

import gear as g
import numpy as np
from numpy import cos, pi, sin
from scipy.interpolate import CubicSpline
from scipy.spatial.transform import Rotation

V = np.array
X, Y, Z = np.eye(3)


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def put(data, kind=""):
    d = V(data, dtype="I" if kind == "indices" else "f")
    while len(g.b) % 4:
        g.b.append(0)
    v = {"buffer": 0, "byteOffset": len(g.b), "byteLength": d.nbytes}
    if kind:
        v["target"] = 34963 if kind == "indices" else 34962
    g.j["bufferViews"].append(v)
    g.b.extend(d.tobytes())
    a = {
        "bufferView": len(g.j["bufferViews"]) - 1,
        "count": len(d),
        "type": "SCALAR" if d.ndim == 1 else "VEC" + str(d.shape[1]),
        "componentType": 5125 if kind == "indices" else 5126,
    }
    if kind == "POSITION":
        a.update(min=d.min(0).tolist(), max=d.max(0).tolist())
    g.j["accessors"].append(a)
    return len(g.j["accessors"]) - 1


def save():
    while len(g.b) % 4:
        g.b.append(0)
    g.j["buffers"][0]["byteLength"] = len(g.b)
    h = json.dumps(g.j, separators=(",", ":")).encode()
    h += b" " * (-len(h) % 4)
    out = (
        struct.pack("<4s4I", b"glTF", 2, 28 + len(h) + len(g.b), len(h), 0x4E4F534A)
        + h
        + struct.pack("<II", len(g.b), 0x004E4942)
        + g.b
    )
    (g.P("gear311") / g.src.name).write_bytes(out)


def combat():
    g.load("combat")
    centers = g.pos(g.prim(1)[2]).reshape(-1, 644, 3).mean(1)
    # Reuse the three leather sections, gusseted canvas and press stud as a unit.
    for p, count in zip(g.prim(1)[1:], [1932, 644, 182]):
        idx = g.arr(p["indices"]).reshape(-1, 3)
        a = {k: g.arr(i) for k, i in p["attributes"].items()}
        n = len(a["POSITION"])
        parts = [idx]
        result = {k: [v.copy()] for k, v in a.items()}
        for sign, base in [(1, 0), (-1, 5)]:
            for slot, angle in enumerate([28, 59, 90, 121, 152]):
                src = base + sign * round(slot / 2)
                sl = slice(src * count, (src + 1) * count)
                center = centers[src]
                pivot = V([0.005, 0, -0.024])
                theta = np.deg2rad(sign * angle)
                rot = Rotation.from_euler(
                    "y", theta - np.arctan2(*(center - pivot)[[0, 2]])
                ).as_matrix()
                dest = pivot + V(
                    [
                        0.254 * sin(theta),
                        [0.464, 0.431, 0.422, 0.445, 0.47][slot],
                        0.252 * cos(theta),
                    ]
                )
                along = cos(theta) * X - sin(theta) * Z
                fit = (np.eye(3) - 0.105 * np.outer(along, along)) @ rot
                for k, v in a.items():
                    w = v[sl].copy()
                    if k == "POSITION":
                        w[:] = (w - center) @ fit.T + dest
                    elif k in ("NORMAL", "TANGENT"):
                        w[:, :3] = unit(
                            w[:, :3] @ (np.linalg.inv(fit) if k == "NORMAL" else fit.T)
                        )
                    if slot % 2:
                        result[k].append(w)
                    else:
                        result[k][0][sl] = w
                if slot % 2:
                    pick = idx[(idx[:, 0] >= sl.start) & (idx[:, 0] < sl.stop)]
                    assert pick.min() >= sl.start and pick.max() < sl.stop
                    parts.append(pick - sl.start + n)
                    n += count
        p["attributes"] = {k: put(np.concatenate(v), k) for k, v in result.items()}
        p["indices"] = put(np.concatenate(parts).flatten(), "indices")
    save()


# Grids run around a profile, then along the extrusion.
batch = defaultdict(list)


def grid(mat, q, closed=False, flex=None):
    m, n, _ = q.shape
    du = np.gradient(q, axis=1)
    dv = np.gradient(q, axis=0)
    du[:, 0] = du[:, -1] = q[:, 1] - q[:, -2]
    if closed:
        dv[0] = dv[-1] = q[1] - q[-2]
    normal = unit(np.cross(du, dv))

    def dist(x):
        return np.r_[0, np.cumsum(np.linalg.norm(np.diff(x, axis=0), axis=2).mean(1))]

    u = dist(q.transpose(1, 0, 2))
    v = dist(q)
    uv = np.stack(np.meshgrid(u, v), -1) * 8
    t = np.arange(n * m).reshape(m, n)[:-1, :-1].flatten()
    f = (t[:, None] + [0, 1, n, 1, n + 1, n]).flatten()
    w = np.repeat(flex if flex is not None else np.zeros(m), n)
    batch[mat].append(
        (
            q.reshape(-1, 3),
            normal.reshape(-1, 3),
            uv.reshape(-1, 2),
            np.c_[unit(du).reshape(-1, 3), np.ones(n * m)],
            f,
            w,
        )
    )


def flush(morph=False):
    out = []
    for mat, pieces in batch.items():
        data = list(zip(*pieces))
        offset = np.cumsum([0] + list(map(len, data[0])))
        p = {
            "material": mat,
            "attributes": {
                k: put(np.concatenate(a), k)
                for k, a in zip(["POSITION", "NORMAL", "TEXCOORD_0", "TANGENT"], data)
            },
            "indices": put(
                np.concatenate([f + o for f, o in zip(data[4], offset)]), "indices"
            ),
        }
        if morph:
            p["targets"] = [
                {"POSITION": put(np.concatenate(data[5])[:, None] * ax, "POSITION")}
                for ax in (X, Y, Z)
            ]
        out.append(p)
    batch.clear()
    return out


def frame(axis):
    a = unit(axis)
    u = unit(np.cross(a, Z if abs(a @ Z) < 0.95 else Y))
    return u, np.cross(a, u)


def turn(mat, c, axis, profile, n=40):
    u, v = frame(axis)
    t = np.linspace(0, 2 * pi, n + 1)[:, None]
    ring = cos(t) * u + sin(t) * v
    grid(mat, V([c + axis * h + ring * r for h, r in profile]))


def drum(mat, c, axis, r, h, n=32):
    d = min(0.0015, h * 0.19, r * 0.18)
    l = h / 2
    turn(
        mat,
        c,
        axis,
        [
            (-l, 0.00001),
            (-l, r - d),
            (-l + d * 0.3, r - d * 0.3),
            (-l + d, r),
            (l - d, r),
            (l - d * 0.3, r - d * 0.3),
            (l, r - d),
            (l, 0.00001),
        ],
        n,
    )


def tube(mat, path, r, n=12, loop=False, flex=None):
    path = V(path)
    a = np.gradient(path, axis=0)
    if loop:
        a[0] = a[-1] = path[1] - path[-2]
    a = unit(a)
    u = frame(a[0])[0]
    rings = []
    t = np.linspace(0, 2 * pi, n + 1)[:, None]
    for p, d in zip(path, a):
        u = unit(u - d * (d @ u))
        rings.append(p + r * (cos(t) * u + sin(t) * np.cross(d, u)))
    if loop:
        rings[-1] = rings[0]
    grid(mat, V(rings), loop, flex)


def strap(path, axis, width, thick=0.004):
    d = unit(np.gradient(path, axis=0))
    d[0] = d[-1] = unit(path[1] - path[-2])
    side = unit(np.cross(d, axis))
    w = width / 2
    h = thick / 2
    e = 0.0007
    section = [
        (w, h - e),
        (w - e, h),
        (-w + e, h),
        (-w, h - e),
        (-w, -h + e),
        (-w + e, -h),
        (w - e, -h),
        (w, -h + e),
        (w, h - e),
    ]
    grid(12, np.stack([path + axis * x + side * y for x, y in section], 1), True)
    for s in [-1, 1]:
        tube(0, path + axis * s * (w - 0.0013), 0.0022, 8, True)


def buckle(c, a, d, w, h):
    for s in [-1, 1]:
        for u, v, l, k in [(a, d, w, h), (d, a, h, w)]:
            drum(5, c + s * k * v, u, 0.0027, 2 * l + 0.003, 16)
    drum(5, c, a, 0.0037, 2 * w)
    drum(0, c + 0.5 * h * d, a, 0.004, 1.6 * w)


def swimmer():
    g.load("swimmer")
    A = unit(Y - 0.59 * Z)
    B = np.cross(X, A)
    O = V([0.005, 0.521, -0.239])

    def pt(x, y, z):
        return O + x * X + y * A + z * B

    turn(
        8,
        O,
        A,
        [
            (-0.14, 0.0001),
            (-0.14, 0.047),
            (-0.136, 0.055),
            (-0.128, 0.06),
            (-0.117, 0.061),
            (0.081, 0.061),
            (0.094, 0.06),
            (0.106, 0.056),
            (0.116, 0.049),
            (0.124, 0.039),
            (0.13, 0.026),
            (0.133, 0.018),
            (0.144, 0.018),
            (0.144, 0.0001),
        ],
        80,
    )
    drum(0, pt(0, -0.121, 0), A, 0.063, 0.042, 64)
    for h in [-0.138, -0.105]:
        drum(0, pt(0, h, 0), A, 0.064, 0.004, 64)
    drum(34, pt(0, 0.014, 0), A, 0.0613, 0.019, 72)
    # Saddle folds around the cylinder and tapers into the dorsal shell.
    for dx in [0, -0.045, 0.045]:
        r = 0.071 if dx == 0 else 0.024
        depth = 0.018 if dx == 0 else 0.028
        t = np.linspace(0, 2 * pi, 65)[:, None]
        powr = lambda x: np.sign(x) * abs(x) ** 0.62
        ring = powr(cos(t)) * r * X - powr(sin(t)) * depth * B
        grid(
            12 if dx != 0 else 0,
            V(
                [
                    pt(dx, h, 0.074 if dx == 0 else 0.062) + ring * s
                    for h, s in [
                        (-0.115, 0.01),
                        (-0.114, 0.64),
                        (-0.108, 0.9),
                        (-0.096, 1),
                        (0.06, 1),
                        (0.077, 0.93),
                        (0.087, 0.64),
                        (0.088, 0.01),
                    ]
                ]
            ),
        )
    for h in [-0.067, 0.06]:
        t = np.linspace(0, pi, 49)[:, None]
        front = pt(0, h, 0) + 0.063 * (-cos(t) * X - sin(t) * B)
        rear = pt(0, h, 0.062) + 0.071 * cos(t) * X + 0.032 * sin(t) * B
        path = np.vstack([front, rear, front[:1]])
        strap(path, A, 0.033, 0.005)
        for s in [-1, 1]:
            radial = s * 0.84 * X - 0.543 * B
            D = 0.543 * X + s * 0.84 * B
            latch = pt(0, h, 0) + 0.068 * radial
            buckle(latch, A, D, 0.019, 0.016)
            for side in [-1, 1]:
                drum(5, latch + side * 0.019 * A, A, 0.005, 0.006, 20)
                drum(6, latch + side * 0.022 * A, A, 0.0028, 0.001, 12)
            # Folded steel cam tongue and its grip ridges.
            for r in range(7):
                drum(
                    5,
                    latch + radial * 0.002 - D * (0.002 + r * 0.0017),
                    A,
                    0.0014,
                    0.031,
                    10,
                )
    pack = flush()
    # Padded lumbar bridge sewn to the body-side harness.
    for sign in [-1, 1]:
        c = V([0.005 + sign * 0.024, 0.404, -0.104])
        t = np.linspace(0, 2 * pi, 41)[:, None]
        ring = powr(cos(t)) * 0.024 * X + powr(sin(t)) * 0.034 * Y
        grid(
            12,
            V(
                [
                    c + z * Z + ring * r
                    for z, r in [
                        (-0.109, 0.48),
                        (-0.082, 0.96),
                        (-0.04, 1),
                        (0.021, 0.88),
                        (0.025, 0.62),
                    ]
                ]
            ),
        )
        buckle(c + sign * 0.024 * X - 0.036 * Z, Y, Z, 0.017, 0.016)
    pack.extend(flush())
    # Upper load spreader and stitched edge piping.
    t = np.linspace(0, 2 * pi, 49)[:, None]
    sections = [
        (-0.183, 0.471, 0.04, 0.025),
        (-0.157, 0.462, 0.055, 0.041),
        (-0.107, 0.451, 0.051, 0.037),
        (-0.072, 0.445, 0.043, 0.028),
        (-0.054, 0.442, 0.034, 0.02),
    ]

    def rail(z, y, r, h):
        return V([0, y, z]) + powr(cos(t)) * r * X + powr(sin(t)) * h * Y

    spread = V([rail(*args) for args in sections])
    spread[:, :, 0] -= (
        0.048
        * np.clip((spread[:, :, 0] + 0.006) / 0.06, 0, 1)
        * np.clip((spread[:, :, 2] + 0.16) / 0.045, 0, 1)
    )
    grid(12, spread)
    for side in [0, 24]:
        tube(0, spread[:, side], 0.003, 10)
    pack.extend(flush())
    # Pillar, yoke, pressure gauge, ribbed wheel and hose coupling.
    C = pt(0, 0.166, 0)
    for y, r, h, m in [
        (0.14, 0.022, 0.012, 5),
        (0.149, 0.015, 0.01, 6),
        (0.165, 0.017, 0.027, 5),
        (0.182, 0.013, 0.009, 6),
        (0.192, 0.019, 0.015, 5),
    ]:
        drum(m, pt(0, y, 0), A, r, h)
    drum(5, C, X, 0.012, 0.083)
    drum(6, C + 0.032 * X, X, 0.014, 0.012, 8)
    drum(0, C + 0.05 * X, X, 0.02, 0.026)
    for t in np.linspace(0, 2 * pi, 18, endpoint=False):
        drum(0, C + 0.05 * X + 0.019 * (cos(t) * A + sin(t) * B), X, 0.0022, 0.024, 10)
    drum(5, C - 0.026 * B, B, 0.021, 0.03)
    drum(6, C - 0.042 * B, B, 0.018, 0.005)
    drum(36, C - 0.045 * B, B, 0.015, 0.002)
    drum(6, C - 0.043 * X, X, 0.012, 0.017, 6)
    for i in range(6):
        drum(0, C - (0.054 + i * 0.004) * X, X, 0.0108 - 0.0004 * i, 0.003)
    pack.extend(flush())
    for i, p in enumerate(pack):
        x = g.pos(p)
        # Extend the back padding along its depth when the head folds back.
        w = (
            np.clip((-x[:, 2] - 0.074) / 0.075, 0, 1)
            if i in (6, 7, 8, 9, 10)
            else np.ones(len(x))
        )
        if i in (7, 8):
            w[:] = 0.88
        if i == 6:
            x[:, 0] -= (
                0.047
                * np.clip((x[:, 0] + 0.006) / 0.058, 0, 1)
                * np.clip((x[:, 2] + 0.162) / 0.046, 0, 1)
            )
            p["attributes"]["POSITION"] = put(x, "POSITION")
        shift = w[:, None] * (-0.155 * Z)
        if i in (9, 10):
            shift[:, 1] -= 0.05
        if i in (9, 10):
            shift[:, 0] -= 0.038 * (1 - w)
        p["targets"] = [{"POSITION": put(shift, "POSITION")}]
    g.j["meshes"][7].update(primitives=pack, weights=[0])
    # Flexible hose, rigidly parented to the thorax with animated socket displacement.
    end = V([-0.043, 0.503, 0.274])
    points = V(
        [
            C - 0.067 * X,
            C - 0.102 * X,
            [-0.175, 0.694, -0.255],
            [-0.29, 0.732, -0.115],
            [-0.33, 0.72, 0.078],
            [-0.34, 0.60, 0.245],
            [-0.22, 0.495, 0.307],
            [-0.102, 0.494, 0.28],
            end,
        ]
    )
    t = np.linspace(0, 8, 97)
    w = np.clip((t - 2) / 5, 0, 1)
    w = w * w * (3 - 2 * w)
    tube(0, CubicSpline(np.arange(9), points)(t), 0.009, 16, flex=w)
    k = len(g.j["nodes"])
    g.j["nodes"][47]["children"].append(k)
    g.j["nodes"].append(
        {
            "name": "Primary LP hose",
            "mesh": len(g.j["meshes"]),
            "extras": {"kit": "Tank"},
        }
    )
    g.j["meshes"].append(
        {"name": "Primary LP hose", "weights": [0] * 4, "primitives": flush(True)}
    )
    hose = g.j["meshes"][-1]["primitives"][0]
    hose["targets"].append(
        {
            "POSITION": put(
                np.repeat(np.clip((4 - t) / 2, 0, 1), 17)[:, None] * (-0.155 * Z),
                "POSITION",
            )
        }
    )
    pivot = V(g.j["nodes"][73]["translation"])
    for a in g.j["animations"]:
        c = next(
            c for c in a["channels"] if c["target"] == {"node": 73, "path": "rotation"}
        )
        samp = a["samplers"][c["sampler"]]
        delta = Rotation.from_quat(g.arr(samp["output"])).apply(end - pivot) - (
            end - pivot
        )
        deploy = np.clip((-g.arr(samp["output"])[:, 0] - 0.018) * 2.55, 0, 1)
        a["channels"].append(
            {"sampler": len(a["samplers"]), "target": {"node": 7, "path": "weights"}}
        )
        a["samplers"].append(
            {"input": samp["input"], "output": put(deploy), "interpolation": "LINEAR"}
        )
        delta = np.c_[delta, deploy]
        a["channels"].append(
            {"sampler": len(a["samplers"]), "target": {"node": k, "path": "weights"}}
        )
        a["samplers"].append(
            {
                "input": samp["input"],
                "output": put(delta.flatten()),
                "interpolation": "LINEAR",
            }
        )
    mouth = end - V([0, 0.069, 0.016])
    for m, x, r, h in [
        (5, 0.006, 0.014, 0.034),
        (6, -0.011, 0.013, 0.012),
        (0, -0.02, 0.011, 0.016),
    ]:
        drum(m, mouth + x * X, X, r, h)
    for m, z, r, h in [
        (0, -0.02, 0.036, 0.067),
        (5, 0.013, 0.034, 0.009),
        (0, 0.019, 0.029, 0.007),
        (6, 0.023, 0.016, 0.003),
        (0, 0.025, 0.012, 0.003),
    ]:
        drum(m, mouth + 0.036 * X + z * Z, Z, r, h)
    g.prim(36).extend(flush())
    save()


combat()
swimmer()
