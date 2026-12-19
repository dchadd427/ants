"""Build the single Fire Wall effect. Units are 32 sprite pixels per tile."""

import io
import json
import struct
import sys
from math import pi
from pathlib import Path

import numpy as np
from PIL import Image

N = 32
root = Path(sys.argv[1])
atlas = Image.open(root / "inputs/atlas143.png")
slots = json.loads((root / "inputs/actions149.json").read_text())[2]
x, y, w, h = slots["316"]
sprite = atlas.crop((x, y, x + w, y + h))
assert (w, h) == (29, 33)
sprite.save("original.png")
photo = Image.open(sys.argv[2]).convert("L").resize((512, 512))
grain = np.asarray(photo, dtype=float) / 255
grain -= grain.mean()
rng = np.random.default_rng(338)
g = {
    "asset": {"version": "2.0", "generator": "WALLUP04"},
    "scene": 0,
    "scenes": [{"nodes": []}],
    "nodes": [],
    "meshes": [],
    "materials": [],
    "textures": [],
    "images": [],
    "accessors": [],
    "bufferViews": [],
    "extensionsUsed": ["KHR_materials_emissive_strength"],
}
data = bytearray()


def view(b):
    i = len(g["bufferViews"])
    g["bufferViews"].append(
        {"buffer": 0, "byteOffset": len(data), "byteLength": len(b)}
    )
    data.extend(b)
    data.extend(bytes(-len(data) % 4))
    return i


def acc(a, idx=False, bounds=False):
    a = np.asarray(a, dtype="<u2" if idx else "<f4")
    d = {
        "bufferView": view(a.tobytes()),
        "componentType": 5123 if idx else 5126,
        "count": len(a),
        "type": "SCALAR" if a.ndim == 1 else "VEC" + str(a.shape[1]),
    }
    if bounds:
        d.update(
            min=np.atleast_1d(a.min(0)).tolist(), max=np.atleast_1d(a.max(0)).tolist()
        )
    if len(g["accessors"]) >= 2:
        g["bufferViews"][d["bufferView"]]["target"] = 34963 if idx else 34962
    g["accessors"].append(d)
    return len(g["accessors"]) - 1


# Hot streaks taper inside a cooler, frayed envelope.
v, u = np.mgrid[0:1:512j, -1:1:512j]
colors = sorted(
    {
        tuple(map(int, c[:3]))
        for c in np.asarray(sprite).reshape(-1, 4)
        if c[0] > 200 and c[3]
    },
    key=sum,
)
print(colors)


def paint(kind, u=u, v=v):
    a = abs(
        u + 0.09 * np.sin(13 * v + 4 * u) + 0.05 * np.sin(32 * v + 8 * u) + 0.15 * grain
    )
    heat = (
        1.13
        - 0.72 * a
        - 0.52 * v**2
        + 0.085 * np.sin(17 * u + 7 * v)
        + 0.045 * np.cos(34 * u - 9 * v)
        + 0.13 * grain
    )
    heat -= 0.24 * np.exp(-(((v - 0.015) / 0.115) ** 2))
    alpha = (
        np.clip((1 - a) * 3.3, 0, 1)
        * np.clip((1 - v) * 7, 0, 1)
        * np.clip((1 - abs(u)) * 9, 0, 1)
    )
    pal = [
        [140, 6, 1],
        [211, 37, 4],
        colors[0],
        colors[1],
        colors[3],
        [255, 207, 5],
        [255, 249, 100],
        [255, 255, 231],
    ]
    if kind == "Veils":
        heat -= 0.24
    if kind == "Vapor":
        pal = [[176, 163, 157], [249, 220, 183]]
        alpha *= np.sin(pi * v) ** 2
    if kind == "Embers":
        pal = [[255, 92, 5], [255, 246, 120]]
        alpha = np.clip(1 - u * u - (2 * v - 1) ** 2, 0, 1) ** 0.55
    rgb = [np.interp(heat, np.linspace(0.12, 1, len(pal)), c) for c in zip(*pal)]
    buf = io.BytesIO()
    Image.fromarray(np.stack([*rgb, alpha * 255], 2).astype("uint8")).save(buf, "PNG")
    i = len(g["images"])
    g["images"].append({"bufferView": view(buf.getvalue()), "mimeType": "image/png"})
    g["textures"].append({"source": i})
    return {"index": i}


anim = {"name": "Idle", "channels": [], "samplers": []}
g["animations"] = [anim]
times = acc(np.linspace(0, 2.5, N + 1), bounds=True)
weights = acc(np.eye(N)[np.arange(N + 1) % N].flatten())
anim["samplers"].append({"input": times, "output": weights, "interpolation": "LINEAR"})
t = np.arange(N)[:, None, None] / N
tau = 2 * pi


def emit(name, parts, opacity, power):
    tex = paint(name)
    i = len(g["nodes"])
    g["materials"].append(
        {
            "name": name,
            "doubleSided": True,
            "alphaMode": "BLEND",
            "pbrMetallicRoughness": {
                "baseColorTexture": tex,
                "baseColorFactor": [0.07, 0.07, 0.07, opacity],
                "metallicFactor": 0,
                "roughnessFactor": 1,
            },
            "emissiveTexture": tex,
            "emissiveFactor": [1, 1, 1],
            "extensions": {
                "KHR_materials_emissive_strength": {"emissiveStrength": power}
            },
        }
    )
    verts = []
    uv = []
    indices = []
    start = 0
    for p in parts:
        _, r, c, _ = p.shape
        verts.append(p.reshape(N, -1, 3))
        b, a = np.mgrid[0 : 1 : complex(0, r), 0 : 1 : complex(0, c)]
        uv.extend(np.stack([a, b], 2).reshape(-1, 2))
        for j in range(r - 1):
            for k in range(c - 1):
                corner = start + j * c + k
                indices.extend(
                    [
                        corner,
                        corner + 1,
                        corner + c,
                        corner + 1,
                        corner + c + 1,
                        corner + c,
                    ]
                )
        start += r * c
    p = np.concatenate(verts, 1)
    if name == "Flames":
        p[:, :, 1] *= 33 / p[:, :, 1].max(1, keepdims=True)
        for axis, span in [(0, 29), (2, 12)]:
            q = p[:, :, axis]
            q -= q.min(1, keepdims=True)
            q *= span / q.max(1, keepdims=True)
            q -= span / 2
    else:
        p = np.clip(p, [-14.45, 0, -5.95], [14.45, 32.95, 5.95])
    p = (p / 32).astype("f4")
    base = p[0]
    print(name, p.min((0, 1)), p.max((0, 1)), start)
    prim = {
        "attributes": {"POSITION": acc(base, bounds=True), "TEXCOORD_0": acc(uv)},
        "indices": acc(indices, True),
        "material": i,
        "targets": [{"POSITION": acc(frame - base, bounds=True)} for frame in p],
    }
    g["meshes"].append({"name": name, "primitives": [prim], "weights": [0] * N})
    g["nodes"].append({"mesh": i, "name": name})
    g["scenes"][0]["nodes"].append(i)
    anim["channels"].append({"sampler": 0, "target": {"node": i, "path": "weights"}})


def tongue(x, z, height, lean, width, angle, seed, lift=0):
    s, u = np.mgrid[0:1:23j, -1:1:7j]
    phase = seed * 2.39
    wave = tau * (2 + seed % 3) * t - 8 * s + phase
    curl = tau * (4 + seed % 2) * t - 14 * s + phase * 3
    r = (
        width
        * (0.65 + 0.62 * np.sin(pi * s**0.67))
        * (1 - s**2.2) ** 0.79
        * (1 + 0.2 * np.sin(wave) + 0.12 * np.cos(curl + 3 * u))
    )
    bend = angle + 0.58 * np.sin(phase + 5 * s) + 0.28 * np.cos(wave)
    across = r * u
    fold = r * (0.44 * u * u + 0.13 * np.sin(5 * u + wave))
    X = (
        x
        + lean * s**1.26
        + s**0.77 * (1.8 * np.sin(wave) + 0.78 * np.sin(curl))
        + across * np.cos(bend)
        - fold * np.sin(bend)
    )
    Z = z + 1.26 * s * np.cos(wave) + across * np.sin(bend) + fold * np.cos(bend)
    Y = (
        lift
        + height
        * s
        * (1 + 0.116 * np.cos(wave + 7 * s) + 0.054 * np.sin(curl + 13 * s))
        + 0.7 * s * (1 - s) * u * np.sin(curl)
    )
    return np.stack([X, Y, Z], 3)


# Center plume, left and right prongs, low sweeping fans and split tips.
main = [
    (0, -1, 31, -1, 5.7, 0.06),
    (-4, 0, 23, -8, 4.6, 0.12),
    (4, -1, 27, 5, 4.3, -0.2),
    (-3, 2, 9, -10, 3.2, 0.16),
    (3, 2, 10, 10, 3.1, -0.15),
    (-1, -2, 29, -6, 2.6, -0.5),
    (1, -2, 26, 3, 2.8, 0.64),
    (0, 1, 21, 1, 3, 1.49),
    (-6, -1, 18, -3, 3.3, 1.35),
    (6, 0, 18, 3, 3.1, 1.7),
]
emit("Flames", [tongue(*p, i) for i, p in enumerate(main)], 0.92, 1.65)
R = rng.uniform
veils = []
for i in range(17):
    x = R(-8, 8)
    veils.append(
        tongue(
            x,
            R(-3, 3),
            R(12, 29) - abs(x) * 0.65,
            R(-5, 5) + x * 0.43,
            R(0.75, 2.5),
            R(-1.5, 1.5),
            i + 14,
        )
    )
emit("Veils", veils, 0.32, 1.35)
emit(
    "Vapor",
    [
        tongue(R(-7, 7), R(-2, 2), 18, R(-5, 5), R(1, 2.4), R(-1, 1), i + 40, 11)
        for i in range(5)
    ],
    0.045,
    0.18,
)
sparks = []
for i in range(66):
    v, u = np.mgrid[-1:1:2j, -1:1:2j]
    a = (t * (1 + i % 2) + rng.integers(N) / N) % 1
    size = R(0.076, 0.215) * np.where(
        a >= 1 - (1 + i % 2) / N, 0, np.sin(pi * a) ** 0.6
    )
    x = R(-12, 12) + 2.7 * np.sin(7 * a + i) + size * (u + v * 0.6)
    y = R(4, 14) + a * R(18, 23) + size * v * R(1.45, 2.9)
    z = R(-4, 4) + np.cos(8 * a) + u * size * np.sin(i)
    sparks.append(np.stack([x, y, z], 3))
emit("Embers", sparks, 0.99, 5)
g["buffers"] = [{"byteLength": len(data)}]
j = json.dumps(g, separators=(",", ":")).encode()
j += b" " * (-len(j) % 4)
Path("hyper_wallup04.glb").write_bytes(
    struct.pack("<4s4I", b"glTF", 2, len(j) + len(data) + 28, len(j), 0x4E4F534A)
    + j
    + struct.pack("<I4s", len(data), b"BIN\0")
    + data
)
