"""Surface-following colony loops, local +Y dorsal, +Z forward as in Greenhill."""

import manifold3d as md
import numpy as np
import trimesh as tr
from scipy.interpolate import CubicSpline
from scipy.ndimage import gaussian_filter1d
from scipy.spatial.transform import Rotation

N = 360
a = np.arange(N) * 2 * np.pi / N
s, c = np.sin(a), np.cos(a)
X, Y, Z = np.eye(3)


def unit(v):
    return v / np.linalg.norm(v, axis=-1, keepdims=True)


def smooth(v, k):
    return gaussian_filter1d(v, k, axis=0, mode="wrap")


def routes(q, groups):
    result = []

    def track(names, p, d, scale, phases, reach=0.042):
        mesh = tr.util.concatenate(
            [m for (name, _), parts in groups.items() if name in names for m in parts]
        )
        surface = md.Manifold(
            md.Mesh(
                np.asarray(mesh.vertices, np.float32), np.asarray(mesh.faces, np.uint32)
            )
        )
        assert surface.num_tri(), (names, surface.status())
        p = np.array(p).T
        d = np.broadcast_to(np.array(d).T, p.shape)
        points = []
        normals = []
        for x, n in zip(p, d, strict=True):
            if "Forest floor" in names and x[2] < 0.106:
                lip = [0.243, 0.247, 0.255, 0.213][q]
                h = 0.003 + 0.029 * np.exp(-(((x[2] - lip) / 0.087) ** 2))
                points.append([x[0], h + 0.001, x[2]])
                normals.append(Y)
                continue
            hits = surface.ray_cast(x + n * reach, x - n * reach)
            assert hits, (names, x)
            points.append(hits[0].position)
            normals.append(hits[0].normal)
        # Periodic arc length interpolation keeps the gait even around hairpins.
        p = smooth(points, 1.35)
        d = unit(smooth(normals, 3.2))
        length = np.cumsum(np.linalg.norm(p - np.roll(p, 1, axis=0), axis=1))
        data = np.c_[p, d]
        spline = CubicSpline(
            np.r_[0, length], np.vstack([data[-1], data]), bc_type="periodic"
        )
        sampled = spline(length[-1] * (a + 0.045 * np.sin(3 * a)) / (2 * np.pi))
        # Fit the body across adjacent shingle edges and raised candy stripes.
        if "scale" in names or "candy" in names:
            pos = sampled[:, :3]
            up = unit(sampled[:, 3:])
            front = unit(smooth(np.roll(pos, -1, 0) - np.roll(pos, 1, 0), 1.6))
            side = unit(np.cross(up, front))
            front = np.cross(side, up)
            heights = []
            for t in (-0.023, 0, 0.023):
                probes = []
                for w in (-0.005, 0, 0.005):
                    line = pos + scale * (t * front + w * side)
                    probes.append(
                        [
                            next(
                                (
                                    np.dot(hit.position - x, n)
                                    for hit in surface.ray_cast(
                                        x + 0.014 * n, x - 0.016 * n
                                    )
                                    if np.dot(hit.normal, n) > 0.1
                                ),
                                -0.01,
                            )
                            for x, n in zip(line, up, strict=True)
                        ]
                    )
                heights.append(np.max(probes, axis=0))
            rear, mid, nose = heights
            pitch = smooth((nose - rear) / (0.046 * scale), 1.3)
            lift = np.maximum.reduce(
                [mid, rear + 0.023 * scale * pitch, nose - 0.023 * scale * pitch]
            )
            sampled[:, :3] += (
                up * np.maximum(lift - 0.00075, smooth(lift, 1.15))[:, None]
            )
            sampled[:, 3:] = unit(up - front * pitch[:, None])
        print(
            names,
            np.round(sampled[:, :3].min(0), 4),
            np.round(sampled[:, :3].max(0), 4),
            flush=True,
        )
        for phase in phases:
            result.append((np.roll(sampled, round(N * phase), axis=0), scale))

    # Independent lanes converge behind the dark gallery, beyond the visible floor.
    for i, phase in enumerate([0.032, 0.246, 0.538, 0.786]):
        z = 0.18 + (0.192 + 0.009 * np.sin(i * 2 + q)) * c
        depth = np.clip((0.24 - z) / 0.286, 0, 1)
        x = 0.032 * depth**2 * np.sin(4.8 * depth)
        x += (0.025 - 0.012 * depth**2) * np.tanh(5 * s)
        x += np.clip((z - 0.27) * 10, 0, 1) * (0.019 * np.sin(4 * a + i) + 0.025 * s)
        track(
            ["Forest floor", "Main Entry Tunnel"],
            [x, 0.024 + 0 * c, z],
            Y,
            0.78,
            [phase],
            0.024,
        )
    if q == 0:
        radius = 0.081 - 0.009 * np.exp(-((s + 0.343) ** 2 + (c - 0.939) ** 2) / 0.14)
        track(
            ["Fired clay"],
            [radius * s, 0.408 + 0 * s, radius * c],
            Y,
            0.59,
            [0.14, 0.63],
        )
        for side in (-1, 1):
            theta = side * (0.84 + 0.245 * s)
            track(
                ["Fired clay"],
                [0.254 * np.sin(theta), 0.095 + 0.014 * c, 0.254 * np.cos(theta)],
                [np.sin(theta), 0 * c, np.cos(theta)],
                0.67,
                [0.17],
            )
    elif q == 1:
        x = 0.028 + 0.065 * s
        track(
            ["Chipped porcelain"],
            [x, 0.198 + np.sqrt(0.219**2 - x * x), 0.086 + 0.064 * c],
            [x / 0.219, np.sqrt(1 - (x / 0.219) ** 2), 0 * c],
            0.54,
            [0.09, 0.6],
        )
        t = 3.65 + 1.34 * s
        curve = CubicSpline(
            np.arange(8),
            [
                (0.19, 0.158, 0.132),
                (0.253, 0.131, 0.155),
                (0.346, 0.117, 0.148),
                (0.394, 0.119, 0.076),
                (0.397, 0.128, -0.039),
                (0.355, 0.14, -0.125),
                (0.268, 0.155, -0.161),
                (0.19, 0.171, -0.152),
            ],
        )
        dx, _, dz = curve(t, 1).T
        outward = unit(np.c_[-dz, 0 * s, dx])
        radial = outward * np.cos(0.43 * c[:, None] + 0.32) + Y * np.sin(
            0.43 * c[:, None] + 0.32
        )
        track(["Diner handle"], (curve(t) + 0.029 * radial).T, radial.T, 0.61, [0.08])
        t = -0.21 + 0.49 * s
        track(
            ["Chipped porcelain"],
            [0.211 * np.sin(t), 0.198 + 0.211 * np.cos(t), 0.203 + 0 * c],
            [0.24 * c * np.sin(t), 0.24 * c * np.cos(t), np.sqrt(1 - (0.24 * c) ** 2)],
            0.46,
            [0.02],
        )
    elif q == 2:
        # A lateral patrol beside the front-facing steal port.
        track(
            ["Oak kernel"],
            [-0.086 + 0.017 * s, 0.283 + 0.032 * c, 0.153 + 0 * s],
            Z,
            0.58,
            [0.1],
        )
        angle = 0.04 + 0.96 * s
        rot = Rotation.from_rotvec(-0.29 * Z)
        radial = rot.apply(np.c_[np.sin(angle), 0 * s, np.cos(angle)])
        pos = (
            rot.apply(
                np.c_[0.21 * np.sin(angle), 0.111 + 0.011 * c, 0.21 * np.cos(angle)]
            )
            + 0.25 * Y
        )
        track(["scale", "wood", "Cupule"], pos.T, radial.T, 0.66, [0.12, 0.66])
        twig = groups["Oak ladder", "wood"][0]
        spine = twig.vertices[:-2].reshape(-1, 10, 3).mean(1)
        path = CubicSpline(np.arange(len(spine)), spine)
        t = 5.2 + 3.25 * s
        tangent = unit(path(t, 1))
        side = unit(np.cross(tangent, Z))
        outward = unit(np.cross(side, tangent))
        radial = outward * np.cos(0.51 * c[:, None]) + side * np.sin(0.51 * c[:, None])
        track(
            ["Oak ladder"], (path(t) + 0.018 * radial).T, radial.T, 0.51, [0.18], 0.014
        )
    else:
        track(
            ["Chimney"],
            [0.123 + 0.031 * s, 0.417 + 0.016 * c, 0.006 + 0 * s],
            Z,
            0.58,
            [0.2],
            0.01,
        )
        for side in (-1, 1):
            x = 0.133 + 0.082 * s
            track(
                ["Biscuit tiles"],
                [side * x, 0.464 - 0.853 * x, 0.202 + 0.017 * c],
                [side * 0.649, 0.761, 0],
                0.65,
                [0.11],
            )
        t = 0.37 * c
        track(
            ["icing", "candy"],
            [0.102 + 0.017 * np.sin(t), 0.119 + 0.026 * s, 0.236 + 0.017 * np.cos(t)],
            [np.sin(t), 0 * s, np.cos(t)],
            0.46,
            [0.14],
            0.009,
        )
    return result


def animate(doc, add, view, acc, scene, walks, yscale):
    clip = dict(name="Idle_Colony", channels=[], samplers=[])
    doc["animations"] = [clip]
    clock = add(
        "accessors",
        dict(
            bufferView=view(np.linspace(0, 12, N + 1, dtype="<f4").tobytes()),
            componentType=5126,
            count=N + 1,
            type="SCALAR",
            min=[0],
            max=[12],
        ),
    )

    def channel(node, path, data):
        data = np.vstack([data, data[0]])
        if path == "rotation":
            data[1:] *= np.cumprod(np.where((data[:-1] * data[1:]).sum(1) < 0, -1, 1))[
                :, None
            ]
        doc["nodes"][node][path] = data[0].tolist()
        clip["channels"].append(
            dict(sampler=len(clip["samplers"]), target=dict(node=node, path=path))
        )
        clip["samplers"].append(
            dict(input=clock, output=acc(data, "VEC" + str(data.shape[1])))
        )

    for index, node in enumerate(doc["nodes"]):
        if node["name"] != "Team_Accent":
            continue
        phase = 8 * a + 0.43 * np.sin(3 * a)
        weights = np.c_[np.sin(phase), np.cos(phase), np.sin(17 * a), np.cos(17 * a)]
        node["weights"] = weights[0].tolist()
        values = np.vstack([weights, weights[0]]).astype("<f4")
        output = add(
            "accessors",
            dict(
                bufferView=view(values.tobytes()),
                componentType=5126,
                count=values.size,
                type="SCALAR",
            ),
        )
        clip["channels"].append(
            dict(sampler=len(clip["samplers"]), target=dict(node=index, path="weights"))
        )
        clip["samplers"].append(dict(input=clock, output=output))

    # Share one native body and both articulated tripod meshes across all workers.
    meshes = []
    colors = [
        [0.0086, 0.1946, 0.0395],
        [0.00602, 0.13622, 0.02765],
        [0.068, 0.019, 0.007],
        [0.004, 0.002, 0.001],
    ]
    mats = [
        add(
            "materials",
            dict(
                name=name,
                pbrMetallicRoughness=dict(
                    baseColorFactor=rgb + [1],
                    metallicFactor=0.10,
                    roughnessFactor=rough,
                ),
            ),
        )
        for name, rgb, rough in zip(
            ["chitin_team", "chitin_gaster", "Tarsi", "Eyes"],
            colors,
            [0.22, 0.20, 0.34, 0.14],
            strict=True,
        )
    ]
    for name, keys in [
        ("Worker", ["Worker", "Worker_1", "Worker_2", "Worker_3"]),
        ("LegTripodA", ["LegTripodA"]),
        ("LegTripodB", ["LegTripodB"]),
    ]:
        prim = []
        for i, key in enumerate(keys):
            m = scene.geometry[key]
            prim.append(
                dict(
                    attributes=dict(
                        POSITION=acc(m.vertices, "VEC3"),
                        NORMAL=acc(m.vertex_normals, "VEC3"),
                    ),
                    indices=acc(m.faces.ravel(), "SCALAR"),
                    material=mats[i if len(keys) > 1 else 2],
                )
            )
        meshes.append(add("meshes", dict(name=name, primitives=prim)))
    for i, (samples, size) in enumerate(walks):
        p = samples[:, :3] * [1, yscale, 1]
        normal = unit(samples[:, 3:] / [1, yscale, 1])
        forward = unit(smooth(np.roll(p, -1, 0) - np.roll(p, 1, 0), 1.6))
        right = unit(np.cross(normal, forward))
        forward = np.cross(right, normal)
        rot = Rotation.from_matrix(np.stack([right, normal, forward], axis=2))
        name = f"Worker_{i + 1:02}"
        legs = []
        root = add(
            "nodes", dict(name=name, mesh=meshes[0], children=legs, scale=[size] * 3)
        )
        doc["scenes"][0]["nodes"].append(root)
        # Warp a closed arc-length clock, including two short exploratory stops.
        rng = np.random.default_rng(307 + i)
        speed = 1 + 0.19 * np.sin(3 * a + i) + 0.09 * np.sin(5 * a + 2 * i)
        pause = np.zeros(N)
        for center in rng.uniform(0, 2 * np.pi, 2):
            pause = np.maximum(
                pause, np.exp(-(((1 - np.cos(a - center)) / 0.006) ** 2))
            )
        speed *= 1 - 0.999 * pause
        u = np.r_[0, np.cumsum(speed[:-1])] / speed.sum()
        f = u * N
        k = f.astype(int)

        def sample(v):
            return v[k] + (f - k)[:, None] * (v[(k + 1) % N] - v[k])

        p = sample(p)
        normal = unit(sample(normal))
        from scipy.spatial.transform import Slerp

        rot = Slerp(np.arange(N + 1), Rotation.concatenate([rot, rot[0]]))(f)
        rot = rot * Rotation.from_rotvec((pause * 0.15 * np.sin(33 * a))[:, None] * Y)
        if i < 4:
            visibility = np.clip((p[:, 2] - 0.021) / 0.044, 0, 1)
            channel(root, "scale", np.repeat((size * visibility)[:, None], 3, 1))
        step = (32 + i % 4) * 2 * np.pi * u + i * 1.73
        channel(
            root,
            "translation",
            p + normal * (size * 0.00045 * (1 + np.sin(step))[:, None]),
        )
        channel(root, "rotation", rot.as_quat())
        for j in range(2):
            leg = add(
                "nodes", dict(name=name + "_LegTripod" + "AB"[j], mesh=meshes[1 + j])
            )
            legs.append(leg)
            phase = step + j * np.pi
            channel(
                leg,
                "rotation",
                Rotation.from_rotvec((0.17 * np.sin(phase))[:, None] * Y).as_quat(),
            )
            channel(
                leg,
                "translation",
                np.c_[
                    0 * a,
                    0.0018 * np.maximum(0, np.cos(phase))
                    - 0.00045 * (1 + np.sin(step)),
                    0.0025 * np.sin(phase),
                ],
            )


def cloth(q, pos, norm, faces, acc, yscale):
    """Two quadrature pairs carry primary billow and faster tip ripples."""
    x, y, z = pos.T
    y = y / yscale
    if q == 1:
        t = (0.121 - y + 0.21 * (x - 0.34)) / 0.06
    elif q == 3:
        t = (np.hypot(x, y - 0.318) - 0.013) / 0.045
    else:
        t = (x - 0.308) / 0.125 if q == 0 else (-x - 0.292) / 0.125
    t = np.clip(t, 0, 1)
    amp = [0.018, 0.010, 0.016, 0.009][q] * t**1.35
    targets = []
    for freq, strength in [(5.4, 1), (10.7, 0.25)]:
        for offset in (0, np.pi / 2):
            phase = offset - freq * t + 8 * (y - 0.3)
            delta = (
                amp[:, None]
                * strength
                * np.c_[0.09 * np.sin(phase), 0.23 * np.cos(phase), np.sin(phase)]
            )

            # Derive normal offsets from the deformed surface, preserving hard seams.
            def normals(v):
                return tr.Trimesh(v, faces, process=False).vertex_normals

            dn = (normals(pos + delta) - normals(pos - delta)) / 2
            targets.append(dict(POSITION=acc(delta, "VEC3"), NORMAL=acc(dn, "VEC3")))
    return targets
