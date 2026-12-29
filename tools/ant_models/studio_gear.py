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
                y + upper * (0.025 + 0.075 * back),
                z * 1.27 + 0.030 * upper - 0.020 * back * upper,
            )
        )

    for p in rig._prims(doc, rig.BODY):
        rig._deform(doc, binary, p, barrel)
    for side, sign in (("left", 1), ("right", -1)):
        arm = doc["nodes"][names.index("Arm breadth " + side)]
        arm["translation"][0] += sign * 0.074
        arm["translation"][2] += 0.046
        arm["scale"] = (np.array(arm.get("scale", [1] * 3)) * [1.08, 1, 1.18]).tolist()
        for p in rig._prims(doc, "Body_Deltoid_" + side):
            rig._deform(
                doc,
                binary,
                p,
                lambda v: v * [1.22, 1.18, 1.32] + [sign * 0.009, -0.077, 0.053],
            )
    for p in rig._prims(doc, "Body_gaster"):
        rig._deform(doc, binary, p, lambda v: v * [1.35, 1.10, 1.12])
    rig._surface(
        doc,
        binary,
        rig._prims(doc, rig.COLLAR_NAME)[0],
        [0.01, 0.710, 0.155],
        [0.199, 0.169, 0.235],
        tilt=-0.30,
    )
    seat = doc["nodes"][names.index(rig.SEAT_NAME)]
    # Raise the gaze above the chest. Offset the seat for rotation around
    # the rig origin so the animated neck pivot stays between the shoulders.
    half_pitch = np.deg2rad(-18) / 2
    seat["rotation"] = [np.sin(half_pitch), 0, 0, np.cos(half_pitch)]
    seat["translation"] = list(BRAWLER_SEAT)


BRAWLER_SCALE = 0.84
BRAWLER_SEAT = (0.0, 0.0, 0.368)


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
    """Sweep a broad, rounded column forward into the underside of the skull."""
    collar = rig._prims(doc, rig.COLLAR_NAME)[0]
    rig._surface(doc, binary, collar, [0, 0, 0], [1, 1, 1], tilt=-np.pi / 2, rings=24)

    def nape(v):
        x, height, z = v.T
        # Ease the top backward to clear the sockets during BlownUp and Drown.
        center_z = 0.187 + 0.065 * height - 0.030 * height**2
        return np.column_stack((
            0.012 + 0.182 * x * (1.0 + 0.28 * height**2),
            0.845 + 0.249 * height,
            center_z + 0.140 * z,
        ))

    rig._deform(doc, binary, collar, nape)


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
            z + 0.094 * reach**1.7,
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
    # Freeze the waist and buckle against the original contact field.
    # Wider ribbons and shallower bags otherwise alter their shading.
    reference = harness_parts(studio=True, low=low, front=(30, 40, 50), back=(72, 64, 56), waist_reference=True)
    drape = []
    fixed = []
    groups = {}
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
        drape.extend(p.positions for p, finish in reference if finish == name)
        for mesh in meshes:
            if mesh.name.startswith(("waist_belt", "buckle_")):
                fixed.extend(range(offset, offset + len(mesh.positions)))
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
    matrix, obstacles = rig._clearances(doc, binary, names)
    original, faces = rig._geometry(doc, binary, matrix)
    rig._resolve_contacts(
        doc,
        binary,
        matrix,
        obstacles,
        original,
        faces,
        original.copy(),
        [np.asarray(ids) for ids in groups.values()],
        margin=rig.MARGIN / BRAWLER_SCALE,
        drape=(rig._apply(matrix, np.vstack(drape).astype("<f4")), fixed),
    )
    # Shape the nape after fitting so the shoulder arches retain their exact drape.
    _round_nape(doc, binary)

    # Scale all roots together so skinned legs, torso and gear share the same ground pivot.
    scene = doc["scenes"][doc.get("scene", 0)]
    doc["nodes"].append({
        "name": "Combat stature",
        "children": scene["nodes"],
        "scale": [BRAWLER_SCALE] * 3,
    })
    scene["nodes"] = [len(doc["nodes"]) - 1]
    return _finish(doc, binary)
