"""Rebuild the draped Combat pickup with Python + bpy 4.3 (module invocation)."""

from collections import defaultdict
from math import atan, pi, radians

import bpy  # noqa: F401  Initialize Blender before importing bmesh.
import bmesh
import numpy as np
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

from .combat_harness import finish_harness
from .gltf_writer import scene_to_glb_bytes, validate_glb
from .map_items.item_materials import register_item_materials
from .mesh_core import MeshPart, SceneBuilder
from .sculpted_powerups import SCULPTED_DIR

EDGE, HIDE, FLAP = "leather_goggle", "webbing", "flap"
LINING, THREAD, BRASS = "pouch", "saddle_stitch", "brushed_brass"
LENGTH = 0.518

# Modulate the shared linear PBR factors to match the Round 2 leather palette.
TINT = {
    EDGE: (0.108 / 0.26, 0.027 / 0.083, 0.011 / 0.032),
    HIDE: (0.46 / 0.915, 0.137 / 0.467, 0.033 / 0.086),
    FLAP: (0.79, 0.307 / 0.525, 0.056 / 0.134),
    LINING: (0.225 / 0.569, 0.065 / 0.232, 0.021 / 0.047),
    THREAD: (0.98, 0.63 / 0.68, 0.24 / 0.292),
    BRASS: (1, 1, 1),
}


def drape(t):
    # Parabolic fall with a short upturn under the brass end cap.
    roll = max(0, t - 0.447)
    z = -0.234 * (t / LENGTH) ** 2 + 0.028 * (roll / 0.071) ** 2
    slope = -0.468 * t / LENGTH**2 + 0.056 * roll / 0.071**2
    return Matrix.Translation((0, t, z)) @ Matrix.Rotation(atan(slope), 4, "X")


def sculpt():
    # Each component is built once in local Blender space. Repeat the entire
    # arm, including its UVs, around the buckle before converting to glTF.
    pieces = []
    frame = Matrix.Identity(4)

    def add(bm, material, bevel=0):
        if bevel:
            bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=1, affect="EDGES")
        bm.normal_update()
        pieces.append((bm, material, frame))

    def box(center, size, material, bevel=0):
        bm = bmesh.new()
        bmesh.ops.create_cube(bm, size=1, matrix=Matrix.Translation(center) @ Matrix.Diagonal((*size, 1)))
        add(bm, material, bevel)

    def stud(center, radius, depth, side=False, material=BRASS):
        bm = bmesh.new()
        matrix = Matrix.Translation(center) @ Matrix.Rotation(pi / 2 if side else 0, 4, "X")
        bmesh.ops.create_cone(
            bm,
            cap_ends=True,
            segments=16 if radius > 0.02 else 8,
            radius1=radius,
            radius2=radius,
            depth=depth,
            matrix=matrix,
        )
        add(bm, material, depth * 0.22 if radius > 0.02 else 0)

    def strip(x, width, height, depth, material, end):
        bm = bmesh.new()
        # Sample the rolled tips more densely than the gentle central arch.
        for k, t in enumerate([0.447 * i / 9 for i in range(10)] + [0.465, 0.483, 0.501, end]):
            transform = drape(t)
            ring = [
                bm.verts.new(transform @ Vector((x + u * width / 2, 0, height + v * depth / 2)))
                for u, v in ((-1, -1), (1, -1), (1, 1), (-1, 1))
            ]
            if k == 0:
                bm.faces.new(ring)
            else:
                for j in range(4):
                    bm.faces.new((previous[j - 1], ring[j - 1], ring[j], previous[j]))
            previous = ring
        bm.faces.new(ring[::-1])
        add(bm, material)

    # Leave 0.004 between the leather underside and the brass sole.
    # Stagger the closing faces inside the cap, clear of its beveled nose.
    strip(0, 0.185, -0.02875, 0.0575, EDGE, 0.509)
    strip(0, 0.179, -0.007, 0.017, HIDE, 0.507)
    strip(0, 0.184, -0.057, 0.009, BRASS, 0.511)
    for sign in (-1, 1):
        strip(sign * 0.085, 0.007, 0.001, 0.005, THREAD, 0.505)
    frame = drape(0.509)
    box((0, 0, -0.0305), (0.19, 0.021, 0.069), BRASS, 0.005)
    box((0, 0, 0.004), (0.146, 0.009, 0.005), BRASS, 0.002)

    strap = pieces
    pieces = []
    for i, t in enumerate((0.202, 0.324, 0.439)):
        frame = drape(t)
        length = 0.119 + i * 0.004
        h = 0.122
        box((0, 0, 0.012), (0.151, length - 0.003, 0.032), EDGE, 0.01)
        box((0, 0, h * 0.45), (0.143, length - 0.012, h * 0.85), LINING, 0.014)
        box((0, 0, h * 0.50), (0.14, length - 0.004, h * 0.70), HIDE, 0.013)
        box((0, 0, h - 0.018), (0.151, length, 0.023), EDGE, 0.01)
        box((0, -0.005, h - 0.004), (0.151, length - 0.008, 0.028), FLAP, 0.011)
        box((0, length * 0.36, h - 0.026), (0.15, 0.022, 0.056), FLAP, 0.009)
        box((0, length * 0.31, h + 0.008), (0.048, 0.054, 0.014), LINING, 0.006)
        box((0, length * 0.48, h - 0.017), (0.048, 0.014, 0.06), LINING, 0.006)
        stud((0, length * 0.25, h + 0.017), 0.011, 0.008)
        stud((0, length * 0.55, h - 0.029), 0.009, 0.006, side=True)
        for sign in (-1, 1):
            for n in range(3):
                box((sign * (0.033 + n * 0.013), length * 0.23, h + 0.010), (0.009, 0.003, 0.003), THREAD)

    pouches = pieces
    pieces = []
    # Local Z is the outward normal at each seat. Turn the lower pouches
    # around it before applying the drape, keeping their hinges above the snaps.
    lower = set()
    for angle in (-131, -49, 49, 131):
        rotate = Matrix.Rotation(radians(angle), 4, "Z")
        pieces.extend((bm, m, rotate @ local) for bm, m, local in strap)
        for bm, material, seat in pouches:
            if abs(angle) > 90:
                lower.add(len(pieces))
            pieces.append((bm, material, rotate @ seat))

    frame = Matrix.Identity(4)
    box((0, 0, 0.037), (0.216, 0.212, 0.125), EDGE, 0.024)
    box((0, 0, 0.093), (0.211, 0.207, 0.04), BRASS, 0.014)
    box((0, 0, 0.113), (0.17, 0.166, 0.014), HIDE, 0.006)
    for sign in (-1, 1):
        box((0, sign * 0.091, 0.118), (0.204, 0.022, 0.026), BRASS, 0.009)
        box((sign * 0.093, 0, 0.118), (0.022, 0.194, 0.026), BRASS, 0.009)
    stud((0, 0, 0.122), 0.059, 0.014, material=LINING)
    stud((0, 0, 0.131), 0.052, 0.017)
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(
        bm,
        u_segments=16,
        v_segments=8,
        radius=1,
        matrix=Matrix.Translation((0, 0, 0.138)) @ Matrix.Diagonal((0.042, 0.042, 0.025, 1)),
    )
    add(bm, BRASS)
    return pieces, lower


def unwrap(bm, material):
    """Map local surfaces before repeating the arm. Keep gutters around all tiles."""
    coords = np.array([v.co for v in bm.verts])
    center = Vector((coords.min(0) + coords.max(0)) / 2)
    extent = np.ptp(coords, axis=0)
    strip = extent[1] > 0.4
    tile_x = 0 if material in (THREAD, HIDE) else 256
    tile_y = 256 if material in (THREAD, HIDE, BRASS) else 0
    axis = int(np.argmin(extent))
    a, b = [i for i in range(3) if i != axis]

    def uv(face, v):
        q = v.co - center
        if strip:
            # Unroll the strap cross section along the sampled drape.
            k, j = divmod(v.index, 4)
            # Keep the original UV span even for ends buried in the cap.
            t = 0.447 * k / 9 if k < 10 else (0.465, 0.483, 0.501, LENGTH)[k - 10]
            if abs(face.normal.x) > 0.9:
                u = (0.04, 0.96, 0.86, 0.14)[j]
            else:
                u = (0.14, 0.86, 0.86, 0.14)[j]
            w = 0.08 + 0.84 * t / LENGTH
            if k in (0, 13) and j < 2:
                w += -0.04 if k == 0 else 0.04
        elif material == FLAP and axis == 2 and face.normal.z > 0.99:
            # The top face spans the seam tile, with bevels in plain leather.
            return (
                (128 + 111 * q.x / (extent[0] / 2 - 0.011)) / 512,
                (128 + 111 * q.y / (extent[1] / 2 - 0.011)) / 512,
            )
        else:
            # Expand the silhouette to unfold side walls around the broad face.
            side = face.normal[axis] < -0.01
            depth = q[axis] / extent[axis] * (-1 if side else 1)
            scale = (0.73 - 0.37 * depth) / max(extent)
            u, w = 0.5 + scale * q[a], 0.5 + scale * q[b]
        return ((tile_x + 256 * u) / 512, (tile_y + 256 * w) / 512)

    return uv


def build():
    register_item_materials()
    pieces, lower = sculpt()
    points = np.array([transform @ v.co for bm, _, transform in pieces for v in bm.verts])
    # Match item 62's original XZ bounds, leave the approved rise intact.
    fit = Matrix.Diagonal((0.4413442 / max(points[:, 0]), 0.39425093 / max(points[:, 1]), 1, 1))
    fit[2][3] = -min(points[:, 2])
    groups = defaultdict(list)
    # Short hemisphere rays darken recesses without baking a light direction.
    polygons = []
    offset = 0
    for bm, _, _ in pieces:
        bm.verts.index_update()
        polygons.extend([[offset + v.index for v in f.verts] for f in bm.faces])
        offset += len(bm.verts)
    tree = BVHTree.FromPolygons(points.tolist(), polygons)
    rays = [Vector((np.cos(i * 2.4), np.sin(i * 2.4), (i + 1) / 14)).normalized() for i in range(32)]
    for index, (bm, material, transform) in enumerate(pieces):
        uv = unwrap(bm, material)
        shade = {}
        for v in bm.verts:
            n = transform.to_3x3() @ v.normal
            origin = transform @ v.co + 0.0003 * n
            rotate = n.to_track_quat("Z", "Y")
            hits = [tree.ray_cast(origin, rotate @ ray, 0.045)[3] for ray in rays]
            shade[v] = 1 - 0.76 * sum(1 - d / 0.045 for d in hits if d is not None) / len(rays)
        # Preserve the original baked tint and triangle diagonals on rotated parts.
        original = fit @ transform
        world = original @ Matrix.Diagonal((-1, -1, 1, 1)) if index in lower else original
        normal_matrix = world.to_3x3().inverted().transposed()
        for face in bm.faces:
            corners = []
            for v in face.verts:
                x, y, z = world @ v.co
                nx, ny, nz = (normal_matrix @ v.normal).normalized()
                corners.append((x, z, -y, nx, nz, -ny, *uv(face, v), shade[v]))
            # BMesh can change the start loop and face order between processes.
            start = corners.index(min(corners))
            if index in lower:
                keys = [(x, z, -y) for x, y, z in (original @ v.co for v in face.verts)]
                start = keys.index(min(keys))
            corners = corners[start:] + corners[:start]
            for i in range(2, len(corners)):
                groups[material].extend((corners[0], corners[i - 1], corners[i]))
    scene = SceneBuilder(name="item_pu_comb")
    parts = []
    for material, rows in groups.items():
        data, indices = np.unique(np.asarray(rows, dtype=np.float32), axis=0, return_inverse=True)
        triangles = indices.reshape(-1, 3)
        order = np.lexsort(triangles.T[::-1])
        parts.append(
            MeshPart(
                material,
                "combat_" + material,
                data[:, :3],
                data[:, 3:6],
                triangles[order].flatten().astype(np.uint32),
                uvs=data[:, 6:8],
                colors=data[:, 8:] * np.asarray(TINT[material], dtype=np.float32),
            )
        )
    scene.add("pu_comb", parts)
    glb = scene_to_glb_bytes(scene, embed_textures=True, tag_team_slot=True)
    glb = finish_harness(glb)
    print(validate_glb(glb))
    (SCULPTED_DIR / "pu_comb.glb").write_bytes(glb)


if __name__ == "__main__":
    build()
