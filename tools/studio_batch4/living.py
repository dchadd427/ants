from asset import load
from lib import V, X, Y, Z, cos, g, np, pi, put, save, sin
from scipy.spatial import cKDTree

rng = np.random.default_rng(318)
R = rng.uniform


def begin(name, seconds):
    global j, a, t, u, time
    j = load(name)
    a = dict(name="Idle", channels=[], samplers=[])
    j["animations"] = [a]
    t = np.linspace(0, seconds, int(seconds * 40) + 1)
    u = t / seconds
    time = put(t)
    j["accessors"][time].update(min=[0], max=[seconds])


def track(node, path, x):
    x[-1] = x[0]
    a["channels"].append(
        dict(sampler=len(a["samplers"]), target=dict(node=node, path=path))
    )
    a["samplers"].append(
        dict(
            input=time,
            output=put(x.flatten() if path == "weights" else x),
            interpolation="LINEAR",
        )
    )
    if path != "weights":
        j["nodes"][node][path] = x[0].tolist()


def weights(node, w):
    m = j["meshes"][j["nodes"][node]["mesh"]]
    m["weights"] = w[0].tolist()
    track(node, "weights", w)


def targets(p, ds):
    p["targets"] = [dict(POSITION=put(d, "POSITION")) for d in ds]


def soft(name):
    begin(name, 3)
    gelatin = "jelo" in name
    q = np.vstack([g.pos(p) for p in g.prim(0)])
    W, H, D = q.max(0)
    lo = q.min(0)
    for p in g.prim(0):
        q = g.pos(p)
        x, y, z = q.T
        h = y / H
        if gelatin:
            f = np.clip((h - 0.1) / 0.9, 0, 1) ** 1.6
            ds = [
                X * (0.061 * f)[:, None],
                Z * (0.031 * f)[:, None],
                np.c_[x * 0.04 * f, -0.076 * y * f, z * 0.04 * f],
                np.c_[z * 0.038 * f, 0.013 * H * f * sin(16 * x), -x * 0.038 * f],
            ]
            v = 2 * pi * u
            w = np.c_[
                0.76 * sin(3 * v) + 0.23 * sin(5 * v),
                0.8 * sin(2 * v) + 0.19 * sin(5 * v),
                (0.5 - 0.5 * cos(6 * v)) * (0.77 + 0.23 * cos(v)),
                sin(4 * v),
            ]
        else:
            f = h**0.89
            ds = [
                np.c_[
                    0.004 * f * sin(phase),
                    0.0035 * f * cos(phase),
                    0.008 * f * sin(phase + 0.4),
                ]
                for phase in (x * 14, x * 14 + pi / 2, x * 24, x * 24 + pi / 2)
            ]
            v = 2 * pi * u
            w = np.c_[
                0.74 * sin(4 * v),
                0.74 * (cos(4 * v) - 1),
                0.26 * sin(7 * v),
                0.26 * (cos(7 * v) - 1),
            ]
        moves = np.stack(ds)
        # Restrict the full loop to the rest envelope, including crown and sugar crystals.
        low = np.zeros_like(q)
        high = np.zeros_like(q)
        for frame in w:
            delta = np.einsum("i,ijk->jk", frame, moves)
            low = np.minimum(low, delta)
            high = np.maximum(high, delta)
        margin = np.minimum(
            (q - lo) / np.maximum(-low, 1e-8),
            (V([W, H, D]) - q) / np.maximum(high, 1e-8),
        )
        targets(p, moves * np.clip(margin, 0, 1))
    weights(0, w)
    save()


def soda(stage):
    begin("cola_s" + str(stage), 3)
    liquid, foam = g.prim(0)
    j["materials"][0].update(alphaMode="BLEND")
    j["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][3] = 0.84
    q = g.pos(foam)
    x, y, z = q.T
    H = y.max()
    ph = 47 * x + 31 * z
    targets(
        foam,
        [
            Y * (np.minimum(0.0018, (H - y) * 0.48) * sin(ph + i))[:, None]
            for i in (0, pi / 2)
        ],
    )
    targets(liquid, [np.zeros_like(g.pos(liquid))] * 2)
    weights(0, np.c_[sin(10 * pi * u), cos(10 * pi * u) - 1])
    q = g.pos(liquid)
    q = q[q[:, 1] > 0.45 * H]
    q = q[(abs(q[:, 0]) < 0.94 * q[:, 0].max()) & (abs(q[:, 2]) < 0.94 * q[:, 2].max())]
    tree = cKDTree(q[:, [0, 2]])
    for k in range(1, 195 - 18 * stage):
        if k >= len(j["nodes"]):
            j["nodes"].append(dict(name="Pearl %03d" % k, mesh=1))
            j["nodes"][0]["children"].append(k)
        x, y, z = q[rng.integers(len(q))]
        y = q[tree.query([x, z], k=6)[1], 1].max()
        phase = (u * rng.integers(1, 4) + R()) % 1
        r = min(R(0.31, 0.98), (H - y + 0.004) / 0.0125)
        scale = (
            r
            * np.minimum(
                1,
                np.minimum(
                    np.clip((phase - 0.055) * 6, 0, 1),
                    np.clip((0.953 - phase) * 13, 0, 1),
                ),
            )
            * (0.72 + 0.3 * phase)
        )
        rise = np.minimum(1, phase / 0.89)
        track(
            k,
            "translation",
            np.c_[
                x + 0.002 * sin(8 * phase),
                0.002 + (y - 0.004 - 0.012 * r) * rise**0.86 + 0.012 * r * rise**6,
                z + 0.0025 * cos(10 * phase),
            ],
        )
        track(k, "scale", np.c_[scale, scale * (1 - 0.35 * rise**12), scale])
    save()


if __name__ == "__main__":
    for i in range(1, 4):
        for role in ("jelo", "gumw"):
            soft(role + "_s" + str(i))
        soda(i)
