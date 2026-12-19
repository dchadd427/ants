import json
import struct
from collections import defaultdict

import gear as g
import numpy as np
from numpy import cos, pi, sin

V = np.array
X, Y, Z = np.eye(3)


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def put(data, kind=""):
    d = V(data, dtype="I" if kind == "indices" else "f")
    while len(g.b) % 4:
        g.b.append(0)
    v = dict(buffer=0, byteOffset=len(g.b), byteLength=d.nbytes)
    if kind:
        v["target"] = 34963 if kind == "indices" else 34962
    g.j["bufferViews"].append(v)
    g.b.extend(d.tobytes())
    a = dict(
        bufferView=len(g.j["bufferViews"]) - 1,
        count=len(d),
        type="SCALAR" if d.ndim == 1 else "VEC" + str(d.shape[1]),
        componentType=5125 if kind == "indices" else 5126,
    )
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
    (g.P("batch4") / g.src.name).write_bytes(out)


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
        p = dict(
            material=mat,
            attributes={
                k: put(np.concatenate(a), k)
                for k, a in zip(["POSITION", "NORMAL", "TEXCOORD_0", "TANGENT"], data)
            },
            indices=put(
                np.concatenate([f + o for f, o in zip(data[4], offset)]), "indices"
            ),
        )
        if morph:
            p["targets"] = [
                dict(POSITION=put(np.concatenate(data[5])[:, None] * ax, "POSITION"))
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
