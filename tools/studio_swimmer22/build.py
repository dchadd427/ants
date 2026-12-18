from model import *

B = tree(body, faces)


def surf(a, y, d=0.004):
    r = np.radians(a)
    direction = (np.sin(r), 0, np.cos(r))
    q, n, _, _ = B.ray_cast((0.005, y, 0.009), direction)
    if q is None:
        raise ValueError((a, y))
    z = q + Vector(direction) * d
    for _ in range(4):
        q, n, _, dist = B.find_nearest(z)
        z += Vector(direction) * ((d - dist) / max(0.25, n.dot(direction)))
    return tuple(z)


from lib import *


# Work in body coordinates. The two tank morphs must not deform the chest.
def install(prims, flex=False):
    for p in prims:
        q = g.pos(p)
        delta = np.zeros_like(q)
        if flex:
            t = np.clip((-q[:, 2] - 0.084) / 0.075, 0, 1)
            delta[:, 2] = -0.19 * t
            delta[:, 1] = -np.clip((-q[:, 2] - 0.066) / 0.06, 0, 1) * np.maximum(
                0, q[:, 1] - 0.437
            )
        p["targets"] = [
            dict(POSITION=put(z, "POSITION")) for z in [delta, np.zeros_like(q)]
        ]
    g.prim(7).extend(prims)


del g.prim(7)[10:]
# Rear foam saddle with a shell-facing lining and rounded edges
t = np.linspace(0, 2 * pi, 65)[:, None]


def power(x):
    return np.sign(x) * abs(x) ** 0.48


rings = []
for y, w, depth in [
    (0.354, 0.001, 0.001),
    (0.355, 0.033, 0.021),
    (0.36, 0.048, 0.029),
    (0.373, 0.056, 0.035),
    (0.402, 0.058, 0.036),
    (0.432, 0.054, 0.033),
    (0.44, 0.048, 0.029),
    (0.444, 0.03, 0.021),
    (0.445, 0.001, 0.001),
]:
    rings.append(
        V([0.005, y, -0.124]) + power(cos(t)) * w * X - power(sin(t)) * depth * Z
    )
grid(12, V(rings))
install(flush(), True)
# The belts terminate on the dorsal pad via a pair of reinforced keepers.
for side in [-1, 1]:
    path = V(
        [
            V(surf(side * 153, 0.362)) * (1 - a)
            + V([0.005 + side * 0.037, 0.38, -0.124]) * a
            for a in np.linspace(0, 1, 24)
        ]
    )
    axis = unit(np.gradient(path, axis=0))
    n = unit(np.cross(axis, Y))
    d = np.cross(n, axis)
    q = V(
        [
            p + power(cos(t)) * 0.009 * i + power(sin(t)) * 0.002 * h
            for p, i, h in zip(path, d, n)
        ]
    )
    for z in q.reshape(-1, 3):
        for _ in range(3):
            gap = signed(B, Vector(z))
            z[2] -= max(0, 0.0034 - gap) * 1.25
    grid(12, q)
install(flush(), True)


# Sample the offset surface along the full width, including edge rolls.
def band(a, y, width, center=0.0041):
    da = np.gradient(a) * 0.0015
    dy = np.gradient(y)
    length = np.hypot(da, dy)

    def rail(l, d):
        return V(
            [
                surf(i, j, center + d)
                for i, j in zip(
                    a - l * width * dy / length / 0.0015, y + l * width * da / length
                )
            ]
        )

    profile = (
        [(i, 0.00085) for i in np.linspace(1, -1, 13)]
        + [(-1.035, 0)]
        + [(i, -0.00085) for i in np.linspace(-1, 1, 13)]
        + [(1.035, 0), (1, 0.00085)]
    )
    q = np.stack([rail(l, d) for l, d in profile], 1)
    n = np.cross(q[:, 1] - q[:, 0], np.gradient(q[:, 0], axis=0))
    if np.sum(n * (q[:, 0] - q[:, -3])) < 0:
        q = q[:, ::-1]
    grid(12, q)
    for sign in [-1, 1]:
        tube(0, rail(sign * 0.96, 0.00048), 0.00086, 8)
        tube(6, rail(sign * 0.77, 0.00095), 0.00032, 6)


band(np.linspace(-180, 180, 281), np.full(281, 0.357), 0.009, 0.00455)
band(np.linspace(-35, 35, 69), np.full(69, 0.405), 0.009, 0.00455)
for side in [-1, 1]:
    control = V(
        [
            [32, 0.357],
            [31, 0.392],
            [32, 0.414],
            [34, 0.437],
            [40, 0.451],
            [52, 0.461],
            [69, 0.468],
            [87, 0.469],
            [102, 0.468],
            [112, 0.464],
            [125, 0.452],
            [139, 0.436],
            [151, 0.415],
            [157, 0.395],
            [159, 0.357],
        ]
    )
    z = np.linspace(0, len(control) - 1, 169)

    def smooth(q):
        r = np.pad(np.interp(z, np.arange(len(q)), q), 5, mode="edge")
        return np.convolve(r, np.ones(11) / 11, "valid")

    a = smooth(control[:, 0])
    y = smooth(control[:, 1])
    width = np.interp(
        y, [0.36, 0.425, 0.45, 0.462, 0.469], [0.011, 0.012, 0.008, 0.004, 0.003]
    )
    band(side * a, y, width, 0.00365)
install(flush())
# Articulated tank load lifters, with stainless sliders
for side in [-1, 1]:
    c = V(surf(144 * side, 0.429)) - 0.0057 * Z
    path = V(
        [
            (1 - t) * c
            + t * V([0.005 + side * 0.054, 0.532, -0.209])
            - 0.009 * sin(pi * t) * Y
            for t in np.linspace(0, 1, 64)
        ]
    )
    axis = unit(np.gradient(path, axis=0))
    normal = unit(np.cross(axis, X))
    u = np.cross(normal, axis)
    t = np.linspace(0, 2 * pi, 25)[:, None]
    grid(
        12,
        V(
            [
                p + power(cos(t)) * 0.010 * i + power(sin(t)) * 0.002 * j
                for p, i, j in zip(path, u, normal)
            ]
        ),
    )
    for sign in [-1, 1]:
        tube(6, path + sign * 0.008 * u - 0.002 * normal, 0.0006, 7)
    for k in [27, 32]:
        drum(5, path[k], u[k], 0.003, 0.026)
    for sign in [-1, 1]:
        drum(5, path[29] + sign * 0.012 * u[29], axis[29], 0.002, 0.016)
install(flush(), True)
# Retain original inset, thumb ribs and D rings.
for i, p in enumerate(g.prim(43)):
    q = g.pos(p)
    q[:, 2] -= 0.0118
    if i == 0:
        r = q[294:]
        r[:, 1] -= 0.009
        r[:, 2] += 0.003
        r[:, 2] -= 0.59 * (abs(r[:, 0] - 0.005) - 0.046)
    p["attributes"]["POSITION"] = put(q, "POSITION")
    for t in p["targets"]:
        t["POSITION"] = put(np.zeros_like(q), "POSITION")


def compact():
    j = g.j
    refs = []
    for mesh in j["meshes"]:
        for p in mesh["primitives"]:
            refs.append((p, "indices"))
            for a in [p["attributes"], *p.get("targets", [])]:
                refs.extend((a, k) for k in a)
    for clip in j["animations"]:
        for s in clip["samplers"]:
            refs.extend([(s, "input"), (s, "output")])
    for skin in j["skins"]:
        if "inverseBindMatrices" in skin:
            refs.append((skin, "inverseBindMatrices"))

    def prune(key, refs):
        order = sorted({o[k] for o, k in refs})
        new = {old: i for i, old in enumerate(order)}
        j[key] = [j[key][i] for i in order]
        for o, k in refs:
            o[k] = new[o[k]]

    prune("accessors", refs)
    prune("bufferViews", [(o, "bufferView") for o in j["accessors"] + j["images"]])
    old = g.b
    g.b = bytearray()
    for view in j["bufferViews"]:
        a = view.get("byteOffset", 0)
        g.b.extend(bytes(-len(g.b) % 4))
        view["byteOffset"] = len(g.b)
        g.b.extend(old[a : a + view["byteLength"]])


compact()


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
    g.P(sys.argv[2]).write_bytes(out)


save()
