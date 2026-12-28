"""Fit the native frosted-grain meshes to the seven single-tile cereal sprites."""
import numpy as np

# fl01..07. Linear tint over each master's own grain, radial expansion in
# model units, horizontal stretch and shear towards the near edge (+Z).
# fl01 uses the neutral oat oval from fl03, widened into a round coral ring.
_PROFILES = {
    "fdfrl1": ((1.00, .34, .32), .092, 1.03, .12),
    "fdfrl2": ((.47, .44, 1.00), .085, .94, -.08),
    "fdfrl3": ((1.00, .96, .63), .095, .89, .26),
    "fdfrl4": ((1.00, .89, .52), .135, 1.00, .23),
    "fdfrl5": ((.43, 1.00, .30), .084, .93, .10),
    "fdfrl6": ((.40, .52, 1.00), .104, .98, .12),
    "fdfrl7": ((.45, 1.00, .34), .090, 1.00, .34),
}
RING_IDS = frozenset(_PROFILES)


def fit_ring(doc, binary, key):
    """Open the hole at gameplay zoom without losing the scanned surface or UVs."""
    tint, expansion, stretch, shear = _PROFILES[key]
    data = bytearray(binary)
    if len(doc["meshes"]) != 1 or len(doc["meshes"][0]["primitives"]) != 1:
        raise ValueError(f"{key}: expected one frosted-grain primitive")
    prim = doc["meshes"][0]["primitives"][0]
    attrs = prim["attributes"]

    def attribute(name, width):
        acc = doc["accessors"][attrs[name]]
        view = doc["bufferViews"][acc["bufferView"]]
        if acc["componentType"] != 5126 or acc["type"] != f"VEC{width}" or "sparse" in acc:
            raise ValueError(f"{key}: expected float VEC{width} for {name}")
        return np.ndarray((acc["count"], width), "<f4", data,
                          offset=view.get("byteOffset", 0) + acc.get("byteOffset", 0),
                          strides=(view.get("byteStride", width * 4), 4))

    pos = attribute("POSITION", 3)
    normal = attribute("NORMAL", 3)
    tangent = attribute("TANGENT", 4)[:, :3]
    color = attribute("COLOR_0", 3)
    # Broken pieces are centered on their bounds, offset from the old hole.
    cx = {"fdfrl4": -.105, "fdfrl6": -.035}.get(key, 0.)

    def shape(p):
        x, y, z = p.T
        radial = expansion / np.hypot(x - cx, z)
        result = np.column_stack(((x + (x - cx) * radial) * stretch + shear * z,
                                  y * .91, z * (1 + radial)))
        if key == "fdfrl6":
            # The isolated lower-left crumb in fl06 is a diagonal sliver.
            crumb = (x < -.08) & (z > 0)
            result[crumb, 0] = -.18 + 1.35 * (x[crumb] + .17) - .69 * (z[crumb] - .15)
            result[crumb, 2] = .17 + 1.74 * (z[crumb] - .15)
        return result

    p = pos.astype(np.float64)
    if np.hypot(p[:, 0] - cx, p[:, 2]).min() < 1e-4:
        raise ValueError(f"{key}: cereal master has no clear center")
    fitted = shape(p)
    # Retain the original placement span so the packer's footprint refit
    # still sees the same tile size. Recenter the open arcs independently.
    scale = np.ptp(p, axis=0).max() / np.ptp(fitted, axis=0).max()
    center = (fitted.min(0) + fitted.max(0)) / 2
    center[1] = fitted[:, 1].min()
    pos[:] = (fitted - center) * scale
    bounds = doc["accessors"][attrs["POSITION"]]
    bounds.update(min=pos.min(0).tolist(), max=pos.max(0).tolist())

    # Transport both tangent directions through the deformation. Rebuild
    # the normal from their cross product, retaining the tangent handedness.
    def derivative(direction):
        step = direction * 1e-5
        return shape(p + step) - shape(p - step)

    def unit(v):
        return v / np.linalg.norm(v, axis=1, keepdims=True)

    t = derivative(tangent)
    normal[:] = unit(np.cross(t, derivative(np.cross(normal, tangent))))
    tangent[:] = unit(t)
    color *= tint
    if key in ("fdfrl2", "fdfrl6"):
        # Pink berry flecks on fl02, broad marbling across both fl06 pieces.
        x, y, z = p.T
        phase = np.sin(43 * x + 26 * z + 9 * y) + np.cos(33 * z - 18 * x)
        mask = np.clip((phase - (1.64 if key == "fdfrl2" else .35)) * 3, 0, 1)
        color[:] += mask[:, None] * (np.array([1., .18, .67]) - color)
    doc["nodes"][0]["name"] = key
    material = doc["materials"][prim["material"]]
    material["name"] = "Toasted grain"
    coat = material.get("extensions", {}).get("KHR_materials_clearcoat")
    if coat is not None:
        coat.update(clearcoatFactor=.04, clearcoatRoughnessFactor=.72)
    return data
