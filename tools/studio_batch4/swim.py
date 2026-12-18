from lib import (
    V,
    X,
    Y,
    Z,
    buckle,
    cos,
    drum,
    flush,
    g,
    grid,
    np,
    pi,
    put,
    save,
    sin,
    strap,
    tube,
    turn,
    unit,
)
from scipy.interpolate import CubicSpline
from scipy.spatial.transform import Rotation


def swimmer():
    g.load("swimmer")
    A = unit(Y - 0.12 * Z)
    B = np.cross(X, A)
    O = V([0.005, 0.515, -0.227])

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
    # Molded dorsal cushion
    t = np.linspace(0, 2 * pi, 65)[:, None]
    grid(
        12,
        V(
            [
                V([0.005, y, z]) + powr(cos(t)) * w * X - powr(sin(t)) * d * Z
                for y, z, w, d in [
                    (0.367, -0.094, 0.034, 0.011),
                    (0.38, -0.103, 0.063, 0.041),
                    (0.411, -0.106, 0.069, 0.049),
                    (0.448, -0.105, 0.066, 0.055),
                    (0.47, -0.1, 0.059, 0.059),
                    (0.485, -0.105, 0.044, 0.045),
                    (0.49, -0.101, 0.028, 0.016),
                ]
            ]
        ),
    )
    pack.extend(flush())

    def web(points, axis, width):
        path = CubicSpline(np.arange(len(points)), points)(
            np.linspace(0, len(points) - 1, 55)
        )
        a = unit(np.gradient(path, axis=0))
        n = unit(np.cross(a, axis))
        d = np.cross(n, a)
        t = np.linspace(0, 2 * pi, 21)[:, None]
        grid(
            12,
            V(
                [
                    p + powr(cos(t)) * width / 2 * u + powr(sin(t)) * 0.011 * v
                    for p, u, v in zip(path, d, n)
                ]
            ),
        )
        for sign in [-1, 1]:
            tube(0, path + sign * d * (width / 2 - 0.002), 0.0028)
            tube(6, path + sign * d * (width / 2 - 0.004) + n * 0.0105, 0.00065, 6)

    for sign in [-1, 1]:

        def at(x, y, z):
            return V([0.005 + sign * x, y, z])

        web(
            [
                at(0.048, 0.557, -0.232),
                at(0.054, 0.535, -0.19),
                at(0.054, 0.503, -0.118),
                at(0.051, 0.49, -0.069),
                at(0.054, 0.483, -0.019),
                at(0.052, 0.477, 0.027),
                at(0.05, 0.455, 0.074),
                at(0.046, 0.406, 0.102),
                at(0.042, 0.354, 0.093),
            ],
            X,
            0.032,
        )
        buckle(
            at(0.066, 0.509, -0.116),
            unit(Y + 0.51 * Z),
            unit(Z - 0.51 * Y),
            0.012,
            0.016,
        )
        center = at(0.051, 0.541, -0.195)
        arc = np.linspace(0, pi, 28)[:, None]
        axis = unit(Z - 0.48 * Y)
        tube(
            5,
            np.vstack(
                [
                    center
                    + 0.019 * cos(arc) * unit(X + sign * 0.82 * Y)
                    + 0.024 * sin(arc) * axis,
                    center + 0.019 * unit(X + sign * 0.82 * Y),
                ]
            ),
            0.003,
            12,
            True,
        )
        web(
            [
                at(0.051, 0.415, -0.22),
                at(0.071, 0.398, -0.146),
                at(0.08, 0.383, -0.064),
                at(0.084, 0.377, -0.008),
                at(0.072, 0.372, 0.062),
                at(0.046, 0.372, 0.091),
            ],
            Y,
            0.025,
        )
        buckle(at(0.081, 0.388, -0.082), Y, unit(Z - 0.27 * Y), 0.015, 0.018)
        web(
            [
                at(0.068, 0.402, -0.13),
                at(0.081, 0.415, -0.082),
                at(0.085, 0.44, -0.047),
                at(0.062, 0.478, -0.021),
            ],
            unit(Y - 0.6 * Z),
            0.021,
        )
        pack.extend(flush())
    web(
        [at(-0.05, 0.404, 0.098), at(0, 0.405, 0.114), at(0.05, 0.404, 0.098)], Y, 0.019
    )
    buckle(at(0, 0.405, 0.12), Y, X, 0.012, 0.017)
    pack.extend(flush())
    for i, p in enumerate(pack):
        x = g.pos(p)
        w = np.clip((-x[:, 2] - 0.045) / 0.087, 0, 1) * np.clip(
            (x[:, 1] - 0.387) / 0.15, 0, 1
        )
        if i < 10:
            w = np.ones(len(x))
        else:
            w = np.clip((-x[:, 2] - 0.083) / 0.124, 0, 1) * np.clip(
                (x[:, 1] - 0.365) / 0.047, 0, 1
            )
        if i in (10, 15, 16, 17, 18):
            x[:, 0] -= (
                0.038
                * np.clip((x[:, 0] + 0.004) / 0.064, 0, 1)
                * np.clip((x[:, 2] + 0.182) / 0.07, 0, 1)
            )
            p["attributes"]["POSITION"] = put(x, "POSITION")
        shift = w[:, None] * (-0.19 * Z)
        if i >= 10:
            shift[:, 1] -= np.maximum(0, x[:, 1] - 0.437) * np.clip(
                (-x[:, 2] + 0.038) / 0.053, 0, 1
            )
            shift[:, 0] -= (
                (x[:, 0] - 0.002) * np.clip((-x[:, 2] + 0.067) / 0.12, 0, 1) * 0.69
            )

        p["targets"] = [
            dict(POSITION=put(shift, "POSITION")),
            dict(
                POSITION=put(
                    -Y
                    * np.maximum(x[:, 1:2] - 0.427, 0)
                    * np.clip((x[:, 2:3] + 0.07) / 0.12, 0, 1)
                    if i in (13, 15, 16, 17, 18)
                    else -Y
                    * np.maximum(x[:, 1:2] - 0.437, 0)
                    * np.clip((x[:, 2:3] - 0.025) / 0.033, 0, 1)
                    if i in (11, 12, 14)
                    else np.zeros_like(x),
                    "POSITION",
                )
            ),
        ]
    g.j["meshes"][7].update(primitives=pack, weights=[0, 0])
    # Flexible hose, rigidly parented to the thorax with animated socket displacement.
    end = V([-0.043, 0.503, 0.274])
    points = V(
        [
            C - 0.067 * X,
            C - 0.102 * X,
            [-0.182, 0.608, -0.22],
            [-0.285, 0.529, -0.126],
            [-0.343, 0.499, 0.07],
            [-0.351, 0.491, 0.229],
            [-0.249, 0.478, 0.326],
            [-0.102, 0.504, 0.291],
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
        dict(name="Primary LP hose", mesh=len(g.j["meshes"]), extras=dict(kit="Tank"))
    )
    g.j["meshes"].append(
        dict(name="Primary LP hose", weights=[0] * 5, primitives=flush(True))
    )
    hose = g.j["meshes"][-1]["primitives"][0]
    hose["targets"].append(
        dict(
            POSITION=put(
                np.repeat(np.clip((4 - t) / 2, 0, 1), 17)[:, None] * (-0.19 * Z),
                "POSITION",
            )
        )
    )
    lift = np.repeat(
        np.maximum(0, np.sin(np.clip((t - 1.8) / 4.19, 0, 1) * pi)) ** 1.4, 17
    )
    hose["targets"].append(
        dict(POSITION=put(lift[:, None] * V([-0.091, 0.178, 0.139]), "POSITION"))
    )
    pivot = V(g.j["nodes"][73]["translation"])
    # Apply swing clearance above the original left arm curves.
    nodes = g.j["nodes"]
    guard = len(nodes)
    nodes[72]["children"] = [guard]
    nodes.extend(
        [
            dict(
                name="Harness clearance",
                translation=nodes[87]["translation"],
                children=[guard + 1],
            ),
            dict(
                name="Return to shoulder",
                translation=(-V(nodes[87]["translation"])).tolist(),
                children=[87],
            ),
        ]
    )
    wrist_guard = len(nodes)
    nodes[88]["children"] = [wrist_guard]
    nodes.append(dict(name="Forearm clearance", children=[55]))
    for a in g.j["animations"]:
        from scipy.spatial.transform import Slerp

        arm = next(
            c for c in a["channels"] if c["target"] == dict(node=87, path="rotation")
        )
        ast = a["samplers"][arm["sampler"]]
        ts = g.arr(ast["input"]).ravel()
        ticks = np.unique(np.r_[ts, (ts[1:] + ts[:-1]) / 2])
        elbow = Slerp(ts, Rotation.from_quat(g.arr(ast["output"])))(ticks).apply(
            V(nodes[88]["translation"]) + V(nodes[54]["translation"])
        )
        direction = unit(elbow)
        angle = np.maximum(0, 0.48 - np.arcsin(direction[:, 0]))
        rot = Rotation.from_rotvec(
            unit(np.cross(direction, X)) * angle[:, None]
        ).as_quat()
        ti = put(ticks)
        g.j["accessors"][ti].update(min=[float(ts[0])], max=[float(ts[-1])])
        a["channels"].append(
            dict(sampler=len(a["samplers"]), target=dict(node=guard, path="rotation"))
        )
        a["samplers"].append(dict(input=ti, output=put(rot)))
        if a["name"] in ("ShovelWater", "BridgeDemolishWater"):
            joint = next(
                c
                for c in a["channels"]
                if c["target"] == dict(node=88, path="rotation")
            )
            fs = a["samplers"][joint["sampler"]]
            arm_rot = Rotation.from_quat(rot) * Slerp(
                ts, Rotation.from_quat(g.arr(ast["output"]))
            )(ticks)
            world = arm_rot * Slerp(
                g.arr(fs["input"]).ravel(), Rotation.from_quat(g.arr(fs["output"]))
            )(ticks)
            hand = V(nodes[89]["translation"]) + V(nodes[55]["translation"])
            vec = world.apply(hand)
            x = 0.116 + Rotation.from_quat(rot).apply(elbow)[:, 0]
            angle = np.maximum(
                0,
                np.arcsin(np.clip((0.125 - x) / np.linalg.norm(hand), -0.99, 0.99))
                - np.arcsin(unit(vec)[:, 0]),
            )
            q = Rotation.from_rotvec(
                world.inv().apply(unit(np.cross(vec, X)) * angle[:, None])
            ).as_quat()
            a["channels"].append(
                dict(
                    sampler=len(a["samplers"]),
                    target=dict(node=wrist_guard, path="rotation"),
                )
            )
            a["samplers"].append(dict(input=ti, output=put(q)))
        c = next(
            c for c in a["channels"] if c["target"] == dict(node=73, path="rotation")
        )
        samp = a["samplers"][c["sampler"]]
        delta = Rotation.from_quat(g.arr(samp["output"])).apply(end - pivot) - (
            end - pivot
        )
        deploy = np.clip((-g.arr(samp["output"])[:, 0] + 0.01) * 2.8, 0, 1)
        a["channels"].append(
            dict(sampler=len(a["samplers"]), target=dict(node=7, path="weights"))
        )
        a["samplers"].append(
            dict(
                input=samp["input"],
                output=put(
                    np.c_[
                        deploy, np.clip((g.arr(samp["output"])[:, 0] - 0.135) * 5, 0, 1)
                    ].flatten()
                ),
                interpolation="LINEAR",
            )
        )
        delta = np.c_[
            delta,
            deploy,
            np.full(
                len(delta),
                float(
                    a["name"]
                    in [
                        "Death1",
                        "Death2",
                        "Death3",
                        "Death4",
                        "Attack",
                        "Hit",
                        "BlownBack",
                        "BlownUp",
                        "Stunned",
                        "Shovel",
                        "ShovelWater",
                        "BridgeDemolishLand",
                        "BridgeDemolishWater",
                    ]
                ),
            ),
        ]
        a["channels"].append(
            dict(sampler=len(a["samplers"]), target=dict(node=k, path="weights"))
        )
        a["samplers"].append(
            dict(
                input=samp["input"], output=put(delta.flatten()), interpolation="LINEAR"
            )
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


swimmer()
