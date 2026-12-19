from lib import (
    g,
    put,
    save,
    unit,
    V,
    X,
    Y,
    Z,
    grid,
    flush,
    tube,
    drum,
    np,
    pi,
    cos,
    sin,
)

g.load("swimmer")
pack = g.prim(7)
# Mirror the left webbing onto the right around the thorax center plane.
# Tuck the webbing into the waist. The shoulder pads arc above the arm sockets.
for i in range(11, 15):
    p = pack[i]
    r = pack[i + 4]
    x = g.pos(p)
    f = np.clip((x[:, 2] - 0.026) / 0.066, 0, 1)
    f = f * f * (3 - 2 * f)
    back = np.clip((x[:, 2] + 0.182) / 0.07, 0, 1)
    compression = np.clip((0.014 - x[:, 0]) / 0.064, 0, 1) * back * (1 - f)
    x[:, 0] += 0.038 * compression
    tuck = np.clip((0.389 - x[:, 1]) / 0.038, 0, 1) * np.clip(
        (x[:, 2] - 0.05) / 0.031, 0, 1
    )
    x[:, 0] += (
        0.029
        * np.clip((0.409 - x[:, 1]) / 0.018, 0, 1)
        * np.clip((-x[:, 0] - 0.031) / 0.04, 0, 1)
        * np.clip((x[:, 2] - 0.02) / 0.036, 0, 1)
    )
    x[:, 2] -= 0.023 * tuck
    x[:, 1] += 0.018 * tuck
    p["attributes"]["POSITION"] = put(x, "POSITION")
    x[:, 0] = 0.01 - x[:, 0]
    r["attributes"]["POSITION"] = put(x, "POSITION")
    for k in ["NORMAL", "TANGENT"]:
        a = g.arr(p["attributes"][k])
        a[:, 0] *= -1
        if k == "TANGENT":
            a[:, 3] *= -1
        r["attributes"][k] = put(a, k)
    r["attributes"]["TEXCOORD_0"] = p["attributes"]["TEXCOORD_0"]
    r["indices"] = put(g.arr(p["indices"]).reshape(-1, 3)[:, ::-1].ravel(), "indices")
    for h, (t, u) in enumerate(zip(p["targets"], r["targets"])):
        a = g.arr(t["POSITION"])
        if h == 0:
            a[:, 0] = (
                (x[:, 0] - 0.005) * np.clip((-x[:, 2] + 0.067) / 0.12, 0, 1) * 0.69
            )
        else:
            a = (
                -Y
                * np.maximum(x[:, 1:2] - 0.427, 0)
                * np.clip((x[:, 2:3] + 0.07) / 0.12, 0, 1)
            )
        t["POSITION"] = put(a, "POSITION")
        a[:, 0] *= -1
        u["POSITION"] = put(a, "POSITION")

del pack[22:]


# Single inset release, rolled continuous bezel and two surface-mounted D rings.
def bezel(m, c, w, h, d, r):
    t = np.linspace(0, 2 * pi, 49)[:, None]
    section = (
        np.sign(cos(t)) * abs(cos(t)) ** 0.36 * w * X
        + np.sign(sin(t)) * abs(sin(t)) ** 0.36 * h * Y
    )
    grid(
        m,
        V(
            [
                c + z * Z + section * s
                for s, z in [
                    (0.001, -d),
                    (0.88, -d),
                    (1, -d + r),
                    (1, d - r),
                    (0.94, d),
                    (0.001, d),
                ]
            ]
        ),
    )


C = V([0.005, 0.405, 0.127])
bezel(5, C, 0.026, 0.015, 0.003, 0.001)
bezel(0, C + 0.005 * Z, 0.0215, 0.0117, 0.002, 0.001)
bezel(6, C + 0.0087 * Z, 0.011, 0.008, 0.0017, 0.0008)
for sign in [-1, 1]:
    for k in range(3):
        drum(
            0, C + 0.0104 * Z + sign * 0.0025 * k * X, Y, 0.00054, 0.009, 10
        ) if k or sign > 0 else None
    a = np.linspace(0, pi, 33)[:, None]
    c = V([0.005 + sign * 0.046, 0.446, 0.103])
    d = unit(-Y + 0.47 * Z)
    arc = c + 0.011 * cos(a) * X + 0.014 * sin(a) * d
    tube(5, np.vstack([arc, c + 0.011 * X]), 0.0021, 12, True)
g.j["meshes"][43]["primitives"] = flush()
# Continuous cheek lift, preserving the complete regulator assembly.
for p in g.prim(36)[:6]:
    x = g.pos(p).astype(float)

    def deform(x):
        a, b, c = x.T
        center = np.clip((0.225 - abs(a + 0.007)) / 0.082, 0, 1)
        back = np.clip((0.31 - c) / 0.074, 0, 1)
        h = np.clip((0.69 - b) / 0.234, 0, 1.1)
        return x + (0.085 * center * (0.48 + 0.52 * back) * h**1.22)[:, None] * Y

    v = deform(x)
    jac = np.stack([(deform(x + e * 1e-6) - v) * 1e6 for e in [X, Y, Z]], 2)
    for k in ["NORMAL", "TANGENT"]:
        if k not in p["attributes"]:
            continue
        a = g.arr(p["attributes"][k])
        a[:, :3] = unit(
            np.einsum(
                "nij,nj->ni",
                jac if k == "TANGENT" else np.linalg.inv(jac).transpose(0, 2, 1),
                a[:, :3],
            )
        )
        p["attributes"][k] = put(a, k)
    p["attributes"]["POSITION"] = put(v, "POSITION")
for k in [40, 41]:
    p = g.prim(k)[0]
    x = g.pos(p)
    x[:, 1] -= 0.029 * np.clip((x[:, 1] - 0.478) / 0.068, 0, 1)
    x[:, 2] += 0.002
    p["attributes"]["POSITION"] = put(x, "POSITION")
# Feed the existing neck-flex morph pair into the hardware as well.
g.j["meshes"][43]["weights"] = [0, 0]
for clip in g.j["animations"]:
    c = next(c for c in clip["channels"] if c["target"] == dict(node=7, path="weights"))
    clip["channels"].append(
        dict(sampler=c["sampler"], target=dict(node=74, path="weights"))
    )
for p in g.prim(43):
    x = g.pos(p)
    delta = -Y * np.where(x[:, 1:2] > 0.427, 0.041, 0.013)
    p["targets"] = [
        dict(POSITION=put(a, "POSITION")) for a in [np.zeros_like(x), delta]
    ]
for p in pack[11:]:
    x = g.pos(p)
    t = p["targets"][1]
    a = g.arr(t["POSITION"])
    a[:, 1] -= (
        np.clip((x[:, 2] - 0.055) / 0.031, 0, 1)
        * np.clip((x[:, 1] - 0.361) / 0.083, 0, 1)
        * 0.026
    )
    t["POSITION"] = put(a, "POSITION")


# Remove superseded geometry, including the unreferenced legacy harness bytes.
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
save()
