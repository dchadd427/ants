"""Fit the Studio pickup and dispensing tip after mesh simplification."""

import numpy as np

if __package__:
    from . import combat_neck_stocky as rig
else:
    import combat_neck_stocky as rig


def _primitive(doc, binary, material, attributes, faces):
    def append(values, indices=False):
        data = np.asarray(values, dtype="<u4" if indices else "<f4")
        binary.extend(bytes(-len(binary) % 4))
        view = len(doc["bufferViews"])
        doc["bufferViews"].append(
            {
                "buffer": 0,
                "byteOffset": len(binary),
                "byteLength": data.nbytes,
                "target": 34963 if indices else 34962,
            }
        )
        binary.extend(data.tobytes())
        acc = {
            "bufferView": view,
            "count": len(data),
            "componentType": 5125 if indices else 5126,
            "type": "SCALAR" if indices else f"VEC{data.shape[1]}",
        }
        if values is attributes["POSITION"]:
            acc.update(min=data.min(0).tolist(), max=data.max(0).tolist())
        doc["accessors"].append(acc)
        return len(doc["accessors"]) - 1

    refs = {key: append(values) for key, values in attributes.items()}
    return {
        "material": material,
        "attributes": refs,
        "indices": append(faces.ravel(), True),
    }


def _finish(doc, binary):
    doc["buffers"][0]["byteLength"] = len(binary)
    return rig._join(doc, binary)


def nozzle(blob):
    doc, binary, _ = rig._split(blob)
    parts = doc["meshes"][0]["primitives"]
    (tip,) = [p for p in parts if doc["materials"][p["material"]]["name"] == "Ivory"]
    # Section runs from the buried socket around the rolled lip and down
    # inside the bore. Four V cuts interrupt the rim without capping the outlet.
    count = 64
    a = np.arange(count + 1) * (2 * np.pi / count)
    slot = np.maximum(0, 1 - np.abs(np.sin(2 * a)) / 0.57)
    e = 0.485 - 0.018 * slot
    r = 0.015 + 0.004 * slot
    profile = [
        (0.427, 0.024),
        (0.431, 0.026),
        (0.434, 0.026),
        (0.436, 0.024),
        (0.438, 0.022),
        (0.462, 0.020),
        (e - 0.001, r + 0.0005),
        (e, r),
        (e, r - 0.003),
        (e - 0.001, r - 0.0035),
        (0.462, 0.015),
        (0.427, 0.016),
    ]
    rows = [
        np.column_stack((-x + 0 * a, 0.19 + y * np.cos(a), y * np.sin(a)))
        for x, y in profile
    ]
    pos = np.array(rows)
    along = np.gradient(pos, axis=0)
    around = np.roll(pos[:, :-1], -1, 1) - np.roll(pos[:, :-1], 1, 1)
    tangent = rig._unit(np.concatenate([around, around[:, :1]], axis=1))
    normal = rig._unit(np.cross(along, tangent))
    uv = np.stack(np.meshgrid(a / (2 * np.pi), np.linspace(0, 1, len(rows))), -1)
    color = np.ones_like(pos)
    color[9:] *= np.array([0.72, 0.27, 0.07])[:, None, None]
    attrs = {
        "POSITION": pos.reshape(-1, 3),
        "NORMAL": normal.reshape(-1, 3),
        "TANGENT": np.column_stack((tangent.reshape(-1, 3), -np.ones(pos.size // 3))),
        "TEXCOORD_0": uv.reshape(-1, 2),
        "COLOR_0": color.reshape(-1, 3),
    }
    step = count + 1
    i = np.arange((len(rows) - 1) * step).reshape(-1, step)[:, :-1].ravel()
    faces = i[:, None] + [0, step, 1, 1, step, step + 1]
    parts[parts.index(tip)] = _primitive(doc, binary, tip["material"], attrs, faces)
    return _finish(doc, binary)


def _brawler(doc, binary, names):
    """Hike the back above the shoulders while keeping the gaze pivot level."""

    def barrel(points):
        x, y, z = points.T
        upper = rig._smooth((y - 0.43) / 0.37)
        back = rig._smooth((0.12 - z) / 0.30)
        return np.column_stack(
            (
                x * (1.24 + 0.18 * (1 - upper)),
                y + upper * (0.025 + 0.075 * back)
                - 0.17 * upper * rig._smooth((z + 0.075) / 0.17),
                z * 1.27 + 0.030 * upper - 0.020 * back * upper,
            )
        )

    for p in rig._prims(doc, rig.BODY):
        rig._deform(doc, binary, p, barrel)
    for side, sign in (("left", 1), ("right", -1)):
        arm = doc["nodes"][names.index("Arm breadth " + side)]
        arm["translation"][0] += sign * 0.095
        arm["translation"][2] += 0.046
        arm["scale"] = (np.array(arm.get("scale", [1] * 3)) * [1.08, 1, 1.18]).tolist()
        for p in rig._prims(doc, "Body_Deltoid_" + side):
            rig._deform(
                doc,
                binary,
                p,
                lambda v: v * [1.22, 1.18, 1.32] + [sign * 0.009, -0.077, 0.053],
            )
    # Roll the knot around the bicep, out of the hand's path in the recoil.
    axis = np.array([-0.42, 0.58, 0.06])
    half_roll = np.deg2rad(-75) / 2
    roll = rig._quat_matrix([np.sin(half_roll), 0, 0, np.cos(half_roll)])
    for part in rig._prims(doc, "Body_gear_bow"):
        rig._deform(doc, binary, part, lambda v: (
            ((v - axis) * [0.44, 0.76, 0.76]) @ roll.T + axis + [0.012, 0, 0]
        ))
    for p in rig._prims(doc, "Body_gaster"):
        rig._deform(doc, binary, p, lambda v: v * [1.35, 1.10, 1.12])
    seat = doc["nodes"][names.index(rig.SEAT_NAME)]
    # Option D keeps the walking gaze but tucks the pivot down and back.
    half_pitch = np.deg2rad(-18) / 2
    seat["rotation"] = [np.sin(half_pitch), 0, 0, np.cos(half_pitch)]
    seat["translation"] = list(BRAWLER_SEAT)


BRAWLER_SCALE = 0.84
BRAWLER_SEAT = (0.0, -0.074, 0.271)


def _tangents(mesh):
    # Accumulate the UV derivatives before fitting. Contact corrections rotate
    # the tangent frames along with the normals at each patch of leather.
    faces = mesh.indices.reshape(-1, 3)
    a, b, c = faces.T
    uv = mesh.uvs
    du, dv = uv[b] - uv[a], uv[c] - uv[a]
    det = du[:, 0] * dv[:, 1] - dv[:, 0] * du[:, 1]
    edges = mesh.positions[b] - mesh.positions[a], mesh.positions[c] - mesh.positions[a]
    tangent = np.zeros_like(mesh.positions)
    bitangent = np.zeros_like(tangent)
    for axis, result in ((1, tangent), (0, bitangent)):
        direction = edges[0] * dv[:, axis, None] - edges[1] * du[:, axis, None]
        direction *= np.sign(det[:, None]) * (1 if axis else -1)
        for ids in (a, b, c):
            np.add.at(result, ids, direction)
    normal = mesh.normals
    tangent -= normal * (normal * tangent).sum(1, keepdims=True)
    missing = np.linalg.norm(tangent, axis=1) < 1e-9
    tangent[missing] = np.cross(
        normal[missing], np.eye(3)[np.abs(normal[missing]).argmin(1)]
    )
    tangent = rig._unit(tangent)
    flip = (np.cross(normal, tangent) * bitangent).sum(1) < 0
    return np.column_stack((tangent, np.where(flip, -1, 1)))


def _round_nape(doc, binary):
    """Loft the bulldog collar from the traps to the underside of the skull."""
    from scipy.interpolate import CubicHermiteSpline

    # Height, half width, rear edge and throat. Roll the hidden front edge
    # back below the moving sockets in BlownUp and Drown.
    stations = np.array([
        [0.630, 0.100, -0.040, 0.200],
        [0.755, 0.175, -0.040, 0.260],
        [0.830, 0.159, 0.034, 0.224],
        [0.917, 0.112, 0.119, 0.206],
        [0.965, 0.072, 0.185, 0.227],
    ])
    heights, profile = stations[:, 0], stations[:, 1:]
    curve = CubicHermiteSpline(heights, profile, np.gradient(profile, heights, axis=0))

    def loft(points):
        u, v, h = points.T
        y = heights[0] + np.ptp(heights) * (h + 1) / 2
        width, rear, front = curve(y).T
        # Preserve the station widths except at the rounded caps.
        # Smooth the transition to the caps so the latitude rings do not kink.
        r2 = 1 - h * h
        radius = np.sqrt(0.5 * (r2 + 0.16 + np.hypot(r2 - 0.16, 0.055)))
        return np.column_stack((
            0.016 + u * width / radius, y,
            (rear + front - v * (front - rear) / radius) / 2,
        ))

    collar = rig._prims(doc, rig.COLLAR_NAME)[0]
    rig._surface(doc, binary, collar, [0, 0, 0], [1, 1, 1], segments=64, rings=48)
    rig._deform(doc, binary, collar, loft)


def _bulldog_skull(doc, binary, names):
    """Relax the rear rim in the original study frame, welding UV seams."""
    world = rig._world_matrices(doc)
    frame = world[names.index(rig.HEAD_NAME)].copy()
    frame[:3, 3] += world[names.index("Move_body")][:3, :3] @ [0, 0.074, 0.097]
    frame[:3] *= BRAWLER_SCALE
    inverse = np.linalg.inv(frame)

    def soften(points):
        q = rig._apply(frame, points)
        high = rig._smooth((q[:, 1] - 0.84) / 0.105)
        q[:, 2] += 0.033 * high * rig._smooth((0.245 - q[:, 2]) / 0.11)
        return rig._apply(inverse, q)

    def catchlight(points):
        # Fit both highlights between the pupil cap and the rotating lid.
        radius = np.linalg.norm(points, axis=1, keepdims=True)
        return rig._unit(points) * (0.0805 + 0.22 * (radius - 0.078))

    for name in names:
        if name.startswith("glints"):
            for part in rig._prims(doc, name):
                rig._deform(doc, binary, part, catchlight)

    shell = rig._prims(doc, rig.HEAD_NAME)
    for part in shell:
        rig._deform(doc, binary, part, soften)

    def recess(points):
        # Keep the inner corners of the eyes clear during a sideways glance.
        x, y, z = points.T
        result = points.copy()
        for center in rig.EYES:
            radius = np.hypot(x - center, y - rig.EYE_Y)
            result[:, 2] -= (0.081 * rig._smooth((0.141 - radius) / 0.060)
                             * rig._smooth((z - 0.25) / 0.16))
        return result

    rig._deform(doc, binary, shell[0], recess)
    attrs = shell[0]["attributes"]
    pos = rig._view(doc, binary, attrs["POSITION"])
    points, remap = np.unique(pos.round(5), axis=0, return_inverse=True)
    remap = remap.ravel()
    triangles = remap[rig._view(doc, binary, shell[0]["indices"]).reshape(-1, 3)]
    edges = np.vstack([triangles[:, [i, (i + 1) % 3]] for i in range(3)])
    i, j = np.unique(edges, axis=0).T
    degree = np.maximum(1, np.bincount(i, minlength=len(points)))[:, None]
    xyz = rig._apply(frame, points)
    weight = (rig._smooth((0.252 - xyz[:, 2]) / 0.067)
              * rig._smooth((xyz[:, 1] - 0.79) / 0.08))[:, None]
    for _ in range(9):
        mean = np.zeros_like(points)
        np.add.at(mean, i, points[j])
        points += 0.45 * weight * (mean / degree - points)
    blend = weight[remap]
    pos[:] = pos * (1 - blend) + points[remap] * blend
    doc["accessors"][attrs["POSITION"]].update(min=pos.min(0).tolist(), max=pos.max(0).tolist())
    a, b, c = points[triangles].transpose(1, 0, 2)
    normals = np.zeros_like(points)
    for ids in triangles.T:
        np.add.at(normals, ids, np.cross(b - a, c - a))
    normal = rig._view(doc, binary, attrs["NORMAL"])
    normal[:] = rig._unit(normal * (1 - blend) + rig._unit(normals)[remap] * blend)
    tangent = rig._view(doc, binary, attrs["TANGENT"])[:, :3]
    tangent[:] = rig._unit(tangent - normal * (normal * tangent).sum(1, keepdims=True))


def _jaw_planes(doc, binary, names):
    """Sweep each mandible independently with its parent nod in the torso frame."""
    from scipy.spatial.transform import Rotation, Slerp

    world = rig._world_matrices(doc)
    pivot = names.index(rig.PIVOT_NAME)
    base = world[names.index(rig.SEAT_NAME)].copy()
    base[:3, 3] = world[pivot][:3, 3]
    for side in "LR":
        joint = names.index("Move_jaw" + side)
        jaw = names.index("Mandible." + side)
        face = np.linalg.inv(world[pivot]) @ world[names.index("Compact face")]
        vertices = np.vstack(rig._node_prim_views(doc, binary, jaw))
        swept = [rig._apply(world[jaw], vertices)]
        for clip in doc["animations"]:
            tracks = {}
            for channel in clip["channels"]:
                target = channel["target"]
                node, path = target["node"], target["path"]
                if node in (pivot, joint) and path in ("translation", "rotation"):
                    sampler = clip["samplers"][channel["sampler"]]
                    tracks[node, path] = (rig._view(doc, binary, sampler["input"]).ravel(),
                                          rig._view(doc, binary, sampler["output"]))
            if not tracks:
                continue
            keys = np.unique(np.concatenate([t for t, _ in tracks.values()]))
            times = np.sort(np.r_[keys, (keys[:-1] + keys[1:]) / 2])

            def rotation(node):
                if (node, "rotation") not in tracks:
                    return rig._local_matrix(doc["nodes"][node])[:3, :3]
                t, q = tracks[node, "rotation"]
                if len(t) == 1:
                    return rig._quat_matrix(q[0])
                return Slerp(t, Rotation.from_quat(q))(times.clip(t[0], t[-1])).as_matrix()

            points = vertices @ rotation(joint).swapaxes(-1, -2)
            if (joint, "translation") in tracks:
                t, xyz = tracks[joint, "translation"]
                points = points + np.column_stack([np.interp(times, t, v) for v in xyz.T])[:, None]
            points = points @ face[:3, :3].T + face[:3, 3]
            points = points @ rotation(pivot).swapaxes(-1, -2)
            swept.append(rig._apply(base, points.reshape(-1, 3)))
        planes = rig._hull(np.vstack(swept))
        yield "jaw" + side, planes[np.unique(planes[:, :3].round(1), axis=0, return_index=True)[1]]


def _seat_pockets(vertices, ribbon, groups, bags):
    """Slide each rigid bag out to the highest webbing point under its footprint."""
    for label, ids in groups.items():
        if label not in bags:
            continue
        bag = vertices[bags[label]]
        center = bag.mean(0)
        # The shortest principal axis of the rounded box points out of the sash.
        axes = np.linalg.svd(bag - center, full_matrices=False)[2].T
        if (axes[2, 2] > 0) != label.startswith("front"):
            axes[:, 2] *= -1
        extent = np.abs((bag - center) @ axes).max(0)
        triangles = (vertices[ribbon] - center) @ axes
        near = (triangles.min(1)[:, :2] <= extent[:2]).all(1)
        near &= (triangles.max(1)[:, :2] >= -extent[:2]).all(1)
        top = -np.inf
        for polygon in triangles[near]:
            # Clip each triangle to the four sides of the bag before measuring.
            for axis, sign in ((0, 1), (0, -1), (1, 1), (1, -1)):
                if not len(polygon):
                    break
                clipped = []
                a = polygon[-1]
                for b in polygon:
                    da, db = sign * a[axis] - extent[axis], sign * b[axis] - extent[axis]
                    if (da > 0) != (db > 0):
                        clipped.append(a + (b - a) * da / (da - db))
                    if db <= 0:
                        clipped.append(b)
                    a = b
                polygon = clipped
            top = max(top, max((v[2] for v in polygon), default=-np.inf))
        vertices[ids] += axes[:, 2] * max(0, top + extent[2] + 0.0005)


def _leather_roughness(data):
    """Lift the worn leather's roughness while retaining the pickup's grain."""
    from io import BytesIO
    from PIL import Image

    with Image.open(BytesIO(data)) as image:
        # The glTF roughness multiplier is already at its maximum of one.
        channels = list(image.split())
        channels[1] = channels[1].point(lambda g: 1.12 * g)
        output = BytesIO()
        Image.merge(image.mode, channels).save(output, format="PNG")
        return output.getvalue()


def belt(ant, pickup, *, low=False):
    doc, binary, _ = rig._split(ant)
    src, buf, _ = rig._split(pickup)
    # Copy the actual pickup plates and PBR bindings, including shared maps.
    pouch = next(m for m in src["materials"] if m["name"] == "pouch")
    leather = pouch["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"]
    leather_image = src["textures"][leather]["source"]
    first = len(doc["materials"])
    for mat in src["materials"]:
        for block in (mat, mat["pbrMetallicRoughness"]):
            for key, value in block.items():
                if key.endswith("Texture"):
                    value["index"] += len(doc["textures"])
    doc["materials"].extend(src["materials"])
    for texture in src["textures"]:
        texture["source"] += len(doc["images"])
    doc["textures"].extend(src["textures"])
    for index, image in enumerate(src["images"]):
        view = src["bufferViews"][image["bufferView"]]
        offset = view.get("byteOffset", 0)
        data = buf[offset : offset + view["byteLength"]]
        if index == leather_image:
            data = _leather_roughness(data)
        binary.extend(bytes(-len(binary) % 4))
        image["bufferView"] = len(doc["bufferViews"])
        doc["bufferViews"].append(
            {"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)}
        )
        binary.extend(data)
    doc["images"].extend(src["images"])
    doc["extensionsUsed"] = sorted(
        set(doc.get("extensionsUsed", [])) | set(src.get("extensionsUsed", []))
    )

    names = [n["name"] for n in doc["nodes"]]
    _brawler(doc, binary, names)
    # Compress the entire face about its rear edge under the animated pivot.
    # The feelers, eyes and lid hinges share the same depth correction.
    face = doc["nodes"][names.index("Move_face")]
    doc["nodes"].append({
        "name": "Compact face",
        "children": face["children"],
        "translation": [0, 0.168, 0.045],
        "scale": [1, 1, 0.84],
    })
    face["children"] = [len(doc["nodes"]) - 1]
    names.append("Compact face")

    def hook(v):
        x, y, z = v.T
        reach = np.clip((z - 0.36) / 0.16, 0, 1)
        bend = 4 * reach * (1 - reach)
        return np.column_stack((
            0.03 + (x - 0.03) * (1 + 0.10 * bend - 0.28 * reach**4),
            y + (y - 0.64) * 0.08 * bend - 0.024 * bend,
            z + 0.090 * reach**1.7,
        ))

    for jaw in ("Mandible.L", "Mandible.R"):
        for primitive in rig._prims(doc, jaw):
            rig._deform(doc, binary, primitive, hook)
    if __package__:
        from .ant_combat import harness_parts
        from .mesh_core import merge_parts
    else:
        from ant_combat import harness_parts
        from mesh_core import merge_parts

    node = names.index(rig.BANDOLIER_NAME)
    parts = doc["meshes"][doc["nodes"][node]["mesh"]]["primitives"]
    parts.clear()
    pieces = harness_parts(studio=True, low=low)
    groups = {}
    bags = {}
    ribbon = []
    offset = 0
    for i, material in enumerate(src["materials"]):
        name = material["name"]
        pbr = material["pbrMetallicRoughness"]
        if name in ("pouch", "flap"):
            # Retain the pickup leather maps, with stronger grain and a cognac dye.
            dye = [0.46, 0.132, 0.035] if name == "pouch" else [0.78, 0.26, 0.072]
            pbr["baseColorFactor"] = [*dye, 1]
            material["normalTexture"]["scale"] = 1.05
        elif name == "brushed_brass":
            pbr["baseColorFactor"] = [1, 0.76, 0.30, 1]
            pbr["roughnessFactor"] = 0.72
        elif name == "saddle_stitch":
            pbr["baseColorFactor"] = [0.115, 0.032, 0.009, 1]
        meshes = [p for p, finish in pieces if finish == name]
        for mesh in meshes:
            if mesh.name.startswith("bandolier") or mesh.name == "waist_belt":
                ribbon.append(mesh.indices.reshape(-1, 3).astype(int) + offset)
            if mesh.name.startswith("tactical_pouch_"):
                bags[mesh.name.split("_", 2)[-1]] = slice(offset, offset + len(mesh.positions))
            # A single rigid correction for each pouch including its flap, trim and stud.
            if not mesh.name.startswith(("bandolier", "waist_belt")):
                label = mesh.name.split("_", 2)[-1]
                groups.setdefault(label, []).extend(
                    range(offset, offset + len(mesh.positions))
                )
            offset += len(mesh.positions)
        mesh = merge_parts(meshes)
        attrs = {
            "TANGENT": _tangents(mesh),
            "POSITION": mesh.positions,
            "NORMAL": mesh.normals,
            "TEXCOORD_0": mesh.uvs,
            "COLOR_0": mesh.colors,
        }
        parts.append(_primitive(doc, binary, first + i, attrs, mesh.indices))
    _bulldog_skull(doc, binary, names)
    _round_nape(doc, binary)
    matrix, obstacles = rig._clearances(doc, binary, names)
    obstacles.update(_jaw_planes(doc, binary, names))
    original, faces = rig._geometry(doc, binary, matrix)

    def seat_pockets(vertices):
        _seat_pockets(vertices, np.vstack(ribbon), groups, bags)

    rig._resolve_contacts(
        doc,
        binary,
        matrix,
        obstacles,
        original,
        faces,
        original.copy(),
        [np.asarray(ids) for ids in groups.values()],
        # Reserve a small allowance for float32 output and the scaled hull.
        margin=(rig.MARGIN + 0.0001) / BRAWLER_SCALE,
        seat_pockets=seat_pockets,
    )

    # Scale all roots together so skinned legs, torso and gear share the same ground pivot.
    scene = doc["scenes"][doc.get("scene", 0)]
    doc["nodes"].append({
        "name": "Combat stature",
        "children": scene["nodes"],
        "scale": [BRAWLER_SCALE] * 3,
    })
    scene["nodes"] = [len(doc["nodes"]) - 1]
    return _finish(doc, binary)
