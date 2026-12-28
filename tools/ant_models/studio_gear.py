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


def _subdivide(attrs, faces):
    """Split long edges of the flat webbing before bending it around the body."""
    while True:
        edges = faces[:, [[0, 1], [1, 2], [2, 0]]]
        v = attrs["POSITION"][edges]
        lengths = np.linalg.norm(v[:, :, 0] - v[:, :, 1], axis=-1)
        split = lengths.max(1) > 0.079
        if not split.any():
            return attrs, faces
        j = lengths[split].argmax(1)
        a, b, c = np.take_along_axis(
            faces[split], (j[:, None] + np.arange(3)) % 3, axis=1
        ).T
        pairs, rev = np.unique(
            np.sort(np.column_stack((a, b)), axis=1), axis=0, return_inverse=True
        )
        mid = len(attrs["POSITION"]) + rev.ravel()
        attrs = {k: np.vstack([v, v[pairs].mean(1)]) for k, v in attrs.items()}
        faces = np.vstack(
            (faces[~split], np.column_stack((a, mid, c)), np.column_stack((mid, b, c)))
        )


def _wrap(points, rear=False):
    # The two straps lie at +/-40 degrees on the XZ plane of the pickup.
    # Ease each diagonal into a horizontal run under the deltoid.
    x, h, z = points.T
    run = 0.766044 * abs(x) + 0.642788 * abs(z)
    blend = rig._smooth((run - 0.14) / 0.35)
    angle = (1 - blend) * 2.45 * x + blend * np.sign(x) * run * (np.pi / 0.98)
    height = 0.426 - (0.58 - 0.12 * blend) * z + 0.093 * np.sign(z) * blend - 0.21 * h
    side_fit = rig._smooth((run - 0.17) / 0.25)
    height = 0.431 + (0.087 - 0.034 * side_fit) * np.tanh((height - 0.425) / 0.078)
    # Clear the raised middle knee during Stunned, tapering back to the buckle.
    height += (
        0.024 * rig._smooth((run - 0.12) / 0.13) * rig._smooth((0.44 - height) / 0.068)
    )
    if rear:
        height += 0.026 * rig._smooth((0.49 - run) / 0.15)
    depth = (0.63 - 0.52 * side_fit) * h
    if rear:
        depth += 0.004 * rig._smooth((0.49 - run) / 0.12)
    rx = 0.261 + 0.55 * (height - 0.4) + depth
    rz = 0.206 + 0.32 * (height - 0.4) + depth
    side = -1 if rear else 1
    return np.column_stack(
        (0.005 + side * rx * np.sin(angle), height, -0.021 + side * rz * np.cos(angle))
    )


def _shoulder_straps(doc, binary, parts, world):
    """Trim the old bandolier at the pickup belt, retaining both shoulder loops."""
    straps = []
    for part in parts:
        material = part["material"]
        attrs = {
            k: rig._view(doc, binary, v).astype(float)
            for k, v in part["attributes"].items()
        }
        faces = rig._view(doc, binary, part["indices"]).reshape(-1, 3)
        x, height, _ = rig._apply(world, attrs["POSITION"]).T
        if doc["materials"][material]["name"] == "cloth_felt":
            # Clip triangles rather than dropping them. LOD1 has long diagonals
            # spanning the entire chest. Bury the cut just behind the new buckle.
            level = 0.465
            above = height[faces] >= level
            kept = faces[above.all(1)].tolist()
            edges = {}
            for face in faces[above.any(1) & ~above.all(1)]:
                polygon = []
                for a, b in zip(face, np.roll(face, -1)):
                    if height[a] >= level:
                        polygon.append(a)
                    if (height[a] >= level) != (height[b] >= level):
                        edge = tuple(sorted((a, b)))
                        polygon.append(edges.setdefault(edge, len(height) + len(edges)))
                for i in range(2, len(polygon)):
                    kept.append([polygon[0], polygon[i - 1], polygon[i]])
            if edges:
                a, b = np.array(list(edges)).T
                t = ((level - height[a]) / (height[b] - height[a]))[:, None]
                for key, values in attrs.items():
                    cut = values[a] + t * (values[b] - values[a])
                    if key in ("NORMAL", "TANGENT"):
                        cut[:, :3] = rig._unit(cut[:, :3])
                    if key == "TANGENT":
                        cut[:, 3] = values[a, 3]
                    attrs[key] = np.vstack((values, cut))
            faces = np.asarray(kept)
        else:
            # Leave the old chest buckle and lower pockets off the new belt.
            shoulder = (height > 0.56) & (np.abs(x) > 0.08)
            faces = faces[shoulder[faces].all(1)]
        if len(faces):
            ids, indices = np.unique(faces, return_inverse=True)
            trimmed = {key: values[ids] for key, values in attrs.items()}
            straps.append(_primitive(doc, binary, material, trimmed, indices))
    return straps


def belt(ant, pickup):
    doc, binary, _ = rig._split(ant)
    src, buf, _ = rig._split(pickup)
    # Copy the actual pickup plates and PBR bindings, including shared maps.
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
    for image in src["images"]:
        view = src["bufferViews"][image["bufferView"]]
        offset = view.get("byteOffset", 0)
        binary.extend(bytes(-len(binary) % 4))
        image["bufferView"] = len(doc["bufferViews"])
        doc["bufferViews"].append(
            {"buffer": 0, "byteOffset": len(binary), "byteLength": view["byteLength"]}
        )
        binary.extend(buf[offset : offset + view["byteLength"]])
    doc["images"].extend(src["images"])
    doc["extensionsUsed"] = sorted(
        set(doc.get("extensionsUsed", [])) | set(src.get("extensionsUsed", []))
    )

    names = [n["name"] for n in doc["nodes"]]
    node = names.index(rig.BANDOLIER_NAME)
    world = rig._world_matrices(doc)[node]
    inverse = np.linalg.inv(world)
    parts = doc["meshes"][doc["nodes"][node]["mesh"]]["primitives"]
    parts[:] = _shoulder_straps(doc, binary, parts, world)
    for p in src["meshes"][0]["primitives"]:
        attrs = {
            k: rig._view(src, buf, v).astype(float) for k, v in p["attributes"].items()
        }
        faces = rig._view(src, buf, p["indices"]).reshape(-1, 3).astype(int)
        attrs, faces = _subdivide(attrs, faces)
        points = attrs["POSITION"]
        # Continue the crossed straps around the back without a second buckle.
        for rear in (
            [False, True]
            if src["materials"][p["material"]]["name"] == "webbing"
            else [False]
        ):

            def bend(v, rear=rear):
                return rig._apply(inverse, _wrap(v, rear))

            mapped = bend(points)
            jac = np.stack(
                [
                    (bend(points + e) - bend(points - e)) / 2e-5
                    for e in np.eye(3) * 1e-5
                ],
                axis=2,
            )
            normal = rig._unit(
                np.einsum("ni,nij->nj", attrs["NORMAL"], np.linalg.inv(jac))
            )
            tangent = rig._unit(np.einsum("nij,nj->ni", jac, attrs["TANGENT"][:, :3]))
            result = dict(
                attrs,
                POSITION=mapped,
                NORMAL=normal,
                TANGENT=np.column_stack((tangent, attrs["TANGENT"][:, 3])),
            )
            parts.append(_primitive(doc, binary, first + p["material"], result, faces))
    return _finish(doc, binary)
