"""Rewrap the rolled crust of the 77-spoke stage four mesh without changing its other materials."""

import io
import json
import struct
import sys
from pathlib import Path

import numpy as np
import trimesh as tr
from PIL import Image
from scipy.ndimage import gaussian_filter, map_coordinates, zoom

source, dest = map(Path, sys.argv[1:])
assert source.resolve() != dest.resolve()
b = source.read_bytes()
size = struct.unpack_from("<I", b, 12)[0]
doc = json.loads(b[20 : 20 + size])
views = doc["bufferViews"]
chunks = [
    bytearray(
        b[
            28 + size + v.get("byteOffset", 0) : 28
            + size
            + v.get("byteOffset", 0)
            + v["byteLength"]
        ]
    )
    for v in views
]


def arr(i):
    a = doc["accessors"][i]
    return np.frombuffer(
        chunks[a["bufferView"]],
        {5123: "<u2", 5126: "<f4", 5125: "<u4"}[a["componentType"]],
    ).reshape(a["count"], -1)


prims = doc["meshes"][0]["primitives"]


def attr(i, k):
    return arr(prims[i]["attributes"][k])


top = attr(0, "POSITION").reshape(26, 77, 3)
foot = attr(4, "POSITION")[-2002:].reshape(26, 77, 3)
assert np.array_equal(top[-1], foot[-1])
rng = np.random.default_rng(316)
N = 1024


def noise(k):
    return zoom(rng.normal(size=(k, k)), N / k)


y, x = np.mgrid[0:N, 0:N] / (N - 1)


def sat(x):
    return np.clip(x, 0, 1)


# One continuous arc-length chart across crown, shoulder and rolled foot.
grid = np.concatenate([top, foot[-2::-1]])
arcs = np.r_[0, np.cumsum(np.linalg.norm(np.diff(grid, axis=0), axis=2).mean(1))]
arcs /= arcs[-1]
u, v = np.meshgrid(np.linspace(0.02, 0.98, 77), 0.025 + 0.82 * arcs)
uv = np.stack([u, v], 2)
attr(0, "TEXCOORD_0")[:] = uv[:26].reshape(-1, 2)
sole = attr(4, "TEXCOORD_0")
sole[-2002:] = uv[:24:-1].reshape(-1, 2)
# Map the remaining flat underside away from the rolled shoulder.
sole[:-2002] = np.stack(
    [
        0.5 + attr(4, "POSITION")[:-2002, 0] * 3,
        0.86 + attr(4, "POSITION")[:-2002, 2] * 0.8,
    ],
    1,
).clip(0.005, 0.995)


# Blend distinct patches of the baked annulus in the source photographic plate.
def view(name):
    return next(i["bufferView"] for i in doc["images"] if i["name"] == name)


plate = np.asarray(
    Image.open(io.BytesIO(chunks[view("Crust Albedo")])).convert("RGB"), float
)
rgb = np.zeros((N, N, 3))
weight = np.zeros((N, N))
for row in range(12):
    for col in range(12):
        cy, cx = (np.array([row, col]) + rng.uniform(0.15, 0.85, 2)) / 12
        sy, sx = np.s_[
            max(0, int(cy * N) - 105) : int(cy * N) + 106,
            max(0, int(cx * N) - 105) : int(cx * N) + 106,
        ]
        dx = x[sy, sx] - cx
        dy = y[sy, sx] - cy
        theta = rng.uniform(0, 6.28)
        r = rng.uniform(390, 410)
        w = np.exp(-320 * (dx * dx + dy * dy))
        coords = [
            512 + r * np.sin(theta) + dy * 365,
            512 + r * np.cos(theta) + dx * 365,
        ]
        for j in range(3):
            rgb[sy, sx, j] += w * map_coordinates(plate[:, :, j], coords, order=1)
        weight[sy, sx] += w
rgb /= weight[:, :, None]
grain = noise(512)
coarse = noise(8)
medium = noise(36)
field = noise(130)
dark = np.zeros_like(x)
height = np.zeros_like(x)
for i in range(66):
    cx = rng.uniform(0.025, 0.98)
    cy = rng.uniform(0.1, 0.72)
    rx = rng.uniform(0.013, 0.078)
    ry = rx * rng.uniform(0.48, 1.25)
    d = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
    height += np.exp(-d) * rx * 0.067
    if rng.random() < 0.47:
        dark = np.maximum(
            dark, sat(1.18 - 2.42 * d + 0.22 * field + 0.21 * medium + 0.11 * grain)
        )
flour = sat(0.28 * medium + 0.21 * coarse + 0.23 * grain + 0.12 * field - 0.28)
lum = (
    (rgb.mean(2) - rgb.mean()) * 0.95 + coarse * 12 + medium * 6 + grain * 8 + field * 7
)
color = np.array([199, 127, 64]) + lum[:, :, None] * [0.87, 1.12, 1.04]
color += flour[:, :, None] * [51, 80, 104]
color = color * (1 - 0.84 * dark[:, :, None]) + dark[:, :, None] * [12, 2, 1]
relief = 0.23 * grain + 0.33 * field + 0.6 * medium + 0.027 * lum
dy, dx = np.gradient(gaussian_filter(relief, 0.9))
normal = tr.unitize(np.stack([-dx, dy, np.ones_like(dx)], 2).reshape(-1, 3)).reshape(
    N, N, 3
)
maps = {
    "Albedo": color,
    "Normal": 127.5 + 127.5 * normal,
    "ORM": np.stack([245 + grain * 5, 169 + flour * 44 - dark * 38, 0 * x], 2),
}
for suffix, data in maps.items():
    out = io.BytesIO()
    Image.fromarray(data.clip(0, 255).astype("uint8")).save(out, format="PNG")
    for name in ["Crust", "Sole"]:
        chunks[view(name + " " + suffix)] = out.getvalue()
# Fade displacement at joins and keep the original envelope support points.
h = map_coordinates(height + 0.0018 * coarse + 0.0009 * medium, [v * 1023, u * 1023])
h *= (
    sat((u - 0.02) * 17)
    * sat((0.98 - u) * 17)
    * sat((v - 0.025) * 14)
    * sat((0.79 - v) * 9)
)
smooth = gaussian_filter(grid, (1.9, 2.2, 0))
directions = np.gradient(smooth, axis=0)
normal = tr.unitize(
    np.cross(np.gradient(smooth, axis=1), directions).reshape(-1, 3)
).reshape(grid.shape)
if normal[10, 38, 1] < 0:
    normal *= -1
h += 0.004 * np.exp(-(((u - 0.13) / 0.082) ** 2) - ((v - v[22, 0]) / 0.058) ** 2)
new = grid + normal * h[:, :, None]

lo, hi = grid.min((0, 1)), grid.max((0, 1))
new[np.any((grid == lo) | (grid == hi), 2)] = grid[
    np.any((grid == lo) | (grid == hi), 2)
]
top[:] = np.clip(new[:26], lo, hi)
foot[:] = np.clip(new[:24:-1], lo, hi)
seam = normal[25]
for i in (0, 4):
    p = attr(i, "POSITION")
    a = doc["accessors"][prims[i]["attributes"]["POSITION"]]
    a.update(min=p.min(0).tolist(), max=p.max(0).tolist())
    f = arr(prims[i]["indices"]).reshape(-1, 3)
    n = attr(i, "NORMAL")
    n[:] = tr.Trimesh(p, f, process=False).vertex_normals
    n[-77:] = seam
    t = attr(i, "TANGENT")
    uv = attr(i, "TEXCOORD_0")
    edges = p[f[:, 1:]] - p[f[:, :1]]
    delta = uv[f[:, 1:]] - uv[f[:, :1]]
    axes = np.linalg.pinv(delta) @ edges
    sums = np.zeros((len(p), 2, 3))
    for j in range(3):
        np.add.at(sums, f[:, j], axes)
    axis = sums[:, 0]
    t[:, :3] = tr.unitize(axis - n * (axis * n).sum(1, keepdims=True))
    t[:, 3] = np.where((np.cross(n, t[:, :3]) * sums[:, 1]).sum(1) < 0, -1, 1)
    for key in ("NORMAL", "TANGENT", "TEXCOORD_0"):
        values = attr(i, key)
        doc["accessors"][prims[i]["attributes"][key]].update(
            min=values.min(0).tolist(), max=values.max(0).tolist()
        )
binary = bytearray()
for view_data, chunk in zip(views, chunks, strict=True):
    view_data.update(byteOffset=len(binary), byteLength=len(chunk))
    binary.extend(chunk)
    binary.extend(bytes(-len(binary) % 4))
doc["buffers"][0]["byteLength"] = len(binary)
j = json.dumps(doc, separators=(",", ":")).encode()
j += b" " * (-len(j) % 4)
dest.write_bytes(
    struct.pack("<4s4I", b"glTF", 2, 28 + len(j) + len(binary), len(j), 0x4E4F534A)
    + j
    + struct.pack("<I4s", len(binary), b"BIN\0")
    + binary
)
assert np.array_equal(tr.load(source).bounds, tr.load(dest).bounds)
