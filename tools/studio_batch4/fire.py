import living
from lib import V, X, Y, Z, cos, flush, g, grid, np, pi, save, sin, turn
from living import R, begin, rng, targets, track, weights

begin("wallup04", 2.5)
j = living.j
u = living.u
j.setdefault("extensionsUsed", []).append("KHR_materials_emissive_strength")


def glow(name, color, power):
    j["materials"].append(
        dict(
            name=name,
            emissiveFactor=color,
            extensions=dict(
                KHR_materials_emissive_strength=dict(emissiveStrength=power)
            ),
            pbrMetallicRoughness=dict(
                baseColorFactor=[0.12, 0.018, 0.001, 1],
                metallicFactor=0,
                roughnessFactor=0.55,
            ),
        )
    )
    return len(j["materials"]) - 1


gold = glow("Sulfur heart", [1, 0.44, 0.04], 6)
red = glow("Vermilion mantle", [1, 0.066, 0.002], 3)
orange = glow("Amber plume", [1, 0.188, 0.003], 4)


def node(m, name):
    k = len(j["nodes"])
    j["nodes"].append(dict(mesh=m, name=name))
    j["nodes"][0].setdefault("children", []).append(k)
    return k


def mesh():
    ps = flush()
    for p in ps:
        for attr in ["TEXCOORD_0", "TANGENT"]:
            del p["attributes"][attr]
    j["meshes"].append(dict(primitives=ps))
    return len(j["meshes"]) - 1


for sign in (1, -1):
    for i in range(17):
        x = (i - 8) * 0.037
        H = R(0.19, 0.46)
        bend = R(-0.055, 0.055)
        phi = R(0, 2 * pi)
        r = R(0.027, 0.047)
        for mat, ratio, width, depth in [
            (red, 1, 1, 0),
            (orange, 0.77, 0.79, 0.005),
            (gold, 0.47, 0.57, 0.01),
        ]:
            t0 = np.linspace(0, 2 * pi, 15)[:, None]
            rings = []
            for h in np.linspace(0, 1, 34):
                f = h * ratio
                radius = (
                    r
                    * width
                    * (0.003 + (1 - h) ** 0.79 * (0.68 + 0.44 * sin(6 * h + 0.15)))
                )
                rings.append(
                    V([bend * f + 0.026 * sin(f * 8 + phi) * f, H * f, sign * depth])
                    + radius * cos(t0) * X
                    - 0.009 * width * (1 - h * 0.99) * sin(t0) * Z
                )
            grid(mat, V(rings))
        m = mesh()
        k = node(m, "Flare %d" % i)
        j["nodes"][k]["translation"] = [x, 0.054, 0.249 * sign]
        for p in g.prim(m):
            q = g.pos(p)
            h = q[:, 1] / H
            targets(
                p, [(0.018 * h * sin(h * 6 + off))[:, None] * X for off in (0, pi / 2)]
            )
        v = u * 2 * pi * rng.integers(3, 7) + phi
        weights(k, np.c_[sin(v), cos(v)])
        track(
            k,
            "scale",
            np.c_[
                0.88 + 0.12 * sin(v),
                0.88 + 0.19 * cos(v) + 0.09 * sin(4 * pi * u + phi),
                np.ones_like(u),
            ],
        )
turn(
    gold,
    V([0, 0, 0]),
    Y,
    [(-0.009, 0.0001), (-0.003, 0.0024), (0.002, 0.0027), (0.009, 0.0001)],
    8,
)
m = mesh()
for i in range(85):
    k = node(m, "Cinder %d" % i)
    ph = (u * rng.integers(2, 5) + R()) % 1
    x = R(-0.286, 0.286)
    z = rng.choice([-1, 1]) * 0.265
    track(
        k,
        "translation",
        np.c_[
            x + ph * 0.05 * sin(7 * ph + i),
            R(0.085, 0.265) + 0.335 * ph,
            z + 0.003 * sin(ph * 10),
        ],
    )
    scale = (
        R(0.45, 1.25)
        * np.clip(np.minimum(ph - 0.06, 0.94 - ph) * 6, 0, 1)
        * (0.82 + 0.18 * sin(ph * 27))
    )
    track(k, "scale", np.c_[scale, scale, scale])
save()
