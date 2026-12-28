"""Fit the native frosted-grain meshes to the loose rings and spilled bowl stages."""
import numpy as np
from PIL import Image

# fl01..07. Linear tint over each master's own grain, radial expansion in
# model units, horizontal stretch and shear towards the near edge (+Z).
# fl01 uses the neutral oat oval from fl03, widened into a round coral ring.
_PROFILES = {
    "fdfrl1": ((1.00, .34, .32), .025, 1.03, .12),
    "fdfrl2": ((.47, .44, 1.00), .018, .94, -.08),
    "fdfrl3": ((1.00, .96, .63), .024, .89, .26),
    "fdfrl4": ((1.00, .89, .52), .045, 1.00, .23),
    "fdfrl5": ((.43, 1.00, .30), .030, .93, .10),
    "fdfrl6": ((.40, .52, 1.00), .049, .98, .12),
    "fdfrl7": ((.45, 1.00, .34), .032, 1.00, .34),
}
RING_IDS = frozenset(_PROFILES)
BOWL_IDS = frozenset(("fdcer1", "fdcer2", "fdcer3"))


def fit_ring(doc, binary, key):
    """Keep a small aperture at gameplay pitch and retain the scanned grain."""
    data = bytearray(binary)
    bowl = key in BOWL_IDS
    grains = [p for mesh in doc["meshes"] for p in mesh["primitives"]
              if not bowl or doc["materials"][p["material"]]["name"] == "Oat"]
    if len(grains) != 1:
        raise ValueError(f"{key}: expected one grain primitive")
    prim = grains[0]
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
    material = doc["materials"][prim["material"]]
    material["name"] = "Toasted grain"
    material.get("extensions", {}).pop("KHR_materials_clearcoat", None)
    bounds = doc["accessors"][attrs["POSITION"]]
    if bowl:
        # Parallel offset around each tilted torus. Keep the lowest crumb
        # seated and leave the milk, spoon and stoneware completely alone.
        floor = pos[:, 1].min()
        pos += .0026 * normal
        pos[:, 1] += floor - pos[:, 1].min()
        bounds.update(min=pos.min(0).tolist(), max=pos.max(0).tolist())
        _dust(color, normal)
        return data

    tint, expansion, stretch, shear = _PROFILES[key]
    # Broken pieces are centered on their bounds, offset from the old hole.
    cx = {"fdfrl4": -.105, "fdfrl6": -.035}.get(key, 0.)

    def shape(p):
        x, y, z = p.T
        radial = expansion / np.hypot(x - cx, z)
        result = np.column_stack(((x + (x - cx) * radial) * stretch + shear * z,
                                  y * 1.04, z * (1 + radial)))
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
    # Larger toasted clusters survive mip filtering even on a single tile.
    x, y, z = p.T
    grain = np.sin(97*x + 41*z + 16*y) * np.cos(83*z - 49*y + 22*x)
    toast = np.clip(.48 - normal[:, 1] * .36 + grain * .58, 0, 1)
    color *= tint * (1 - toast[:, None] * np.array([.19, .29, .38]))
    color[:] = np.minimum(1, color * 1.09)
    if key in ("fdfrl2", "fdfrl6"):
        # Pink berry flecks on fl02, broad marbling across both fl06 pieces.
        phase = np.sin(43 * x + 26 * z + 9 * y) + np.cos(33 * z - 18 * x)
        mask = np.clip((phase - (1.64 if key == "fdfrl2" else .35)) * 3, 0, 1)
        color[:] += mask[:, None] * (np.array([1., .18, .67]) - color)
    doc["nodes"][0]["name"] = key
    _dust(color, normal)
    return data


def _dust(color, normal):
    # Lighten the tint on upward-facing grain so the pale flour survives
    # vertex color multiplication, including on the berry rings.
    weight = .19 * np.clip(normal[:, 1:2], 0, 1) ** 2
    color += weight * (np.array([1., .97, .90]) - color)


def bake_grain(albedo, normal, orm):
    """Add aligned air pockets and baked rims to the master's three PBR plates."""
    # Wrap the stamps across UV seams. Work at pack resolution so the small
    # cavities still have distinct slopes after texture compression.
    w, h = albedo.size
    rng = np.random.default_rng(712)
    pits = np.zeros((h, w))
    rims = np.zeros_like(pits)
    for radius, count in ((.035, 48), (.015, 220), (.007, 530)):
        size = max(2, int(radius * max(h, w) * 1.7))
        y, x = np.mgrid[-size:size+1, -size:size+1]
        for _ in range(count):
            u, v, angle, depth = rng.random(4)
            c, s = np.cos(angle * np.pi), np.sin(angle * np.pi)
            dx, dy = x / (w * radius), y / (h * radius)
            r = np.hypot(c*dx + s*dy, (c*dy - s*dx) * (1 + depth))
            idx = (y + int(v*h)) % h, (x + int(u*w)) % w
            np.maximum.at(pits, idx, np.clip((1-r)*1.6, 0, 1) * (.55 + .45*depth))
            np.maximum.at(rims, idx, np.clip(1 - abs(r-1)*4, 0, 1))

    rgb = np.asarray(albedo, dtype=float)
    rgb *= 1 - pits[..., None] * [.51, .65, .74]
    rgb += rims[..., None] * [31, 24, 14]
    # Fine flour settles on the raised grain. Leave the holes dark and
    # vary coverage at two scales so specks survive the first mip levels.
    flecks = rng.random((h, w))
    cloud = sum(np.roll(flecks, shift, axis=(0, 1))
                for shift in ((0, 0), (1, 0), (0, 1), (1, 1))) / 4
    powder = (.09 + .32 * np.clip((cloud - .48) * 4, 0, 1)
              + .52 * (flecks > .88)) * (1 - pits)**3
    rgb += powder[..., None] * ([255, 250, 235] - rgb)
    height = .24*rims - pits + .09*powder
    n = np.asarray(normal, dtype=float) / 127.5 - 1
    for channel, axis in enumerate((1, 0)):
        n[..., channel] += (np.roll(height, 1, axis) - np.roll(height, -1, axis)) * 1.25
    n /= np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-6)
    packed = np.asarray(orm, dtype=float)
    packed[..., 0] *= 1 - .44*pits
    packed[..., 1] = 226 + 16*pits - 8*rims + 14*powder
    packed[..., 2] = 0
    return [Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
            for a in (rgb, (n+1)*127.5, packed)]
