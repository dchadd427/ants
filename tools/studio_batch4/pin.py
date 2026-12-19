import io

from asset import load
from lib import (
    V,
    X,
    Y,
    Z,
    batch,
    cos,
    drum,
    flush,
    g,
    grid,
    np,
    pi,
    save,
    sin,
    tube,
    unit,
)
from PIL import Image
from scipy.interpolate import CubicSpline
from scipy.ndimage import gaussian_filter

j = load("safety_pin")
bounds = g.j["accessors"][g.prim(0)[0]["attributes"]["POSITION"]]
g.load("swimmer")


# Reuse the brushed steel plate once, with the long axis following the wire.
def plate(i):
    v = g.j["bufferViews"][g.j["images"][g.j["textures"][i]["source"]]["bufferView"]]
    o = v["byteOffset"]
    return V(
        Image.open(io.BytesIO(g.b[o : o + v["byteLength"]]))
        .convert("RGB")
        .crop((22, 20, 490, 492))
        .resize((2048, 1024), Image.Resampling.LANCZOS),
        float,
    )


base = plate(52)
orm = plate(51)
j = load("safety_pin")
g.b = bytearray()
for k in ["accessors", "bufferViews", "textures", "images"]:
    j[k] = []
j["samplers"] = [dict(wrapS=33071, wrapT=33071)]
rng = np.random.default_rng(318)
grain = gaussian_filter(base.mean(2), (0, 4))
grain = (grain - grain.mean()) / grain.std()
yy, xx = np.indices(grain.shape)
stain = 0
for i in range(36):
    stain = stain + np.exp(
        -(((xx - rng.uniform(0, 2048)) / rng.uniform(2, 23)) ** 2)
        - ((yy - rng.uniform(0, 1024)) / rng.uniform(1, 10)) ** 2
    )


def texture(q):
    f = io.BytesIO()
    Image.fromarray(np.clip(q, 0, 255).astype("uint8")).save(f, format="PNG")
    while len(g.b) % 4:
        g.b.append(0)
    j["bufferViews"].append(dict(buffer=0, byteOffset=len(g.b), byteLength=f.tell()))
    g.b.extend(f.getvalue())
    j["textures"].append(dict(source=len(j["images"]), sampler=0))
    j["images"].append(dict(bufferView=len(j["bufferViews"]) - 1, mimeType="image/png"))


texture(
    195
    + 0.25 * (base - base.mean())
    + V([0, 4, 9])
    - stain[:, :, None] * V([13, 30, 44])
)
orm[:, :, 1] = 68 + 3 * grain + 28 * stain
orm[:, :, 2] = 248 - 27 * stain
orm[:, :, 0] = 255
texture(orm)
texture(
    np.stack(
        [
            128 + np.gradient(grain, axis=1) * 2,
            128 + np.gradient(grain, axis=0) * 2,
            grain * 0 + 255,
        ],
        2,
    )
)
j["materials"][0]["name"] = "Cold drawn stainless"
j["materials"][0]["doubleSided"] = True
# Continuous stock from the crimp through a pitched spring to the ground point.
t = np.linspace(-pi / 2, -3.5 * pi, 361)
q = np.c_[
    -0.373 + 0.055 * cos(t), np.linspace(0.017, 0.080, len(t)), 0.047 + 0.055 * sin(t)
]


def spline(points, n):
    return CubicSpline(np.arange(len(points)), points)(
        np.linspace(0, len(points) - 1, n)
    )


a = spline(
    [
        [0.405, 0.035, -0.087],
        [0.306, 0.034, -0.078],
        [0.12, 0.03, -0.056],
        [-0.15, 0.02, -0.029],
        [-0.304, 0.015, -0.013],
        q[0],
    ],
    105,
)
b = spline(
    [
        q[-1],
        [-0.319, 0.082, 0.099],
        [-0.193, 0.077, 0.091],
        [0.056, 0.062, 0.073],
        [0.247, 0.048, 0.053],
        [0.324, 0.043, 0.043],
        [0.394, 0.041, 0.034],
    ],
    151,
)
path = np.vstack([a[:-1], q, b[1:]])
axis = unit(np.gradient(path, axis=0))
u = Y
turns = []
theta = np.linspace(0, 2 * pi, 49)[:, None]
for v, d in zip(path, axis):
    u = unit(u - d * (d @ u))
    r = 0.0133 * np.clip((0.3942 - v[0]) / 0.065, 0.001, 1) if v[2] > 0 else 0.0133
    turns.append(v + r * (cos(theta) * u + sin(theta) * np.cross(d, u)))
grid(0, V(turns))
# Rolled anchoring barrel. Outer shell returns underneath the needle,
# then rises on the inboard side as a short retaining flange.
profile = V(
    [
        [0.027, -0.064],
        [0.017, -0.074],
        [0.015, -0.09],
        [0.022, -0.103],
        [0.037, -0.108],
        [0.054, -0.102],
        [0.067, -0.086],
        [0.078, -0.056],
        [0.083, -0.018],
        [0.082, 0.019],
        [0.074, 0.045],
        [0.06, 0.057],
        [0.042, 0.06],
        [0.026, 0.057],
        [0.018, 0.049],
        [0.016, 0.037],
        [0.018, 0.026],
        [0.025, 0.018],
        [0.037, 0.016],
        [0.044, 0.017],
    ]
)


def shell(x):
    f = np.clip((x - 0.29) / 0.149, 0, 1)
    k = np.sqrt(max(0.0001, 1 - max(0, (f - 0.55) / 0.45) ** 2))
    p = spline(profile, 149)
    dy, dz = unit(np.gradient(p, axis=0)).T
    normal = np.c_[dz, -dy]
    section = np.vstack(
        [
            p + 0.0036 * normal,
            p[-1:] + 0.0036 * unit(normal[-1:] + unit(p[-1:] - p[-2:-1])),
            (p - 0.0036 * normal)[::-1],
            p[:1] - 0.0036 * unit(normal[:1] + unit(p[1:2] - p[:1])),
            p[:1] + 0.0036 * normal[:1],
        ]
    )
    y, z = section.T
    edge = 0.023 * np.exp(-(((z + 0.005) / 0.043) ** 2))
    return np.c_[
        x + edge * (1 - f) ** 4,
        0.043 + (y - 0.043) * k,
        -0.021 + (z + 0.021) * k - 0.011 * f,
    ]


q = V(
    [
        shell(x)
        for x in np.r_[
            np.linspace(0.29, 0.37, 45, endpoint=False),
            0.37 + 0.069 * sin(np.linspace(0, pi / 2, 54)),
        ]
    ]
)
grid(0, q)
# Turned edge and two swaged bands over the fixed shaft.
tube(0, q[0, :149], 0.00385, 12)
for x in [0.296, 0.325]:
    drum(0, V([x, 0.035, -0.08]), unit(X - 0.115 * Z), 0.023, 0.009, 48)
# Fit the measured rest envelope exactly.
pieces = batch[0]
allp = np.vstack([p[0] for p in pieces])
scale = (V(bounds["max"]) - bounds["min"]) / np.ptp(allp, 0)
for i, (p, n, uv, tan, idx, w) in enumerate(pieces):
    p[:] = (p - allp.min(0)) * scale + bounds["min"]
    n[:] = unit(n / scale)
    tan[:, :3] = unit(tan[:, :3] * scale)
    a, b = [(0.005, 0.36), (0.375, 0.815), (0.83, 0.88), (0.89, 0.935), (0.95, 0.99)][i]
    u, v = (uv / uv.max(0)).T.copy()
    uv[:, 0] = 0.01 + 0.98 * v
    uv[:, 1] = a + (b - a) * u
    tan[:, :3] = unit(np.cross(n, tan[:, :3]))
    tan[:, 3] = -1
j["meshes"][0]["primitives"] = flush()
save()
