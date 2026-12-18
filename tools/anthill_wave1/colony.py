"""Surface-following colony loops, local +Y dorsal, +Z forward as in Greenhill."""

import manifold3d as md
import numpy as np
import trimesh as tr
from scipy.interpolate import CubicSpline
from scipy.ndimage import gaussian_filter1d
from scipy.spatial.transform import Rotation

N = 180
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

    z = 0.238 + 0.135 * c
    track(
        ["Forest floor", "Main Entry Tunnel"],
        [0.028 * np.tanh(3 * s), 0.024 + 0 * c, z],
        Y,
        0.78,
        [0.015, 0.22, 0.48, 0.79],
        0.024,
    )
    if q == 0:
        track(
            ["Fired clay"], [0.081 * s, 0.408 + 0 * s, 0.081 * c], Y, 0.59, [0.14, 0.63]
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
            bufferView=view(np.linspace(0, 6, N + 1, dtype="<f4").tobytes()),
            componentType=5126,
            count=N + 1,
            type="SCALAR",
            min=[0],
            max=[6],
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
        if node["name"] == "Team_Accent" and "translation" in node:
            wave = 0.12 * np.sin(3 * a) + 0.034 * np.sin(7 * a)
            channel(
                index, "rotation", Rotation.from_rotvec(wave[:, None] * Y).as_quat()
            )

    # Share one native body and both articulated tripod meshes across all workers.
    meshes = []
    colors = [
        [0.24, 0.042, 0.012],
        [0.039, 0.012, 0.007],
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
                    metallicFactor=0.06,
                    roughnessFactor=rough,
                ),
            ),
        )
        for name, rgb, rough in zip(
            ["Russet chitin", "Gaster", "Tarsi", "Eyes"],
            colors,
            [0.29, 0.21, 0.34, 0.14],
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
        step = 18 * a + i * 1.73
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
