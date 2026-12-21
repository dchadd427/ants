"""Rebuild the draped Combat pickup with Python + bpy 4.3 (module invocation)."""

from collections import defaultdict
from math import atan, pi, radians

import bpy  # noqa: F401  Initialize Blender before importing bmesh.
import bmesh
import numpy as np
from mathutils import Matrix, Vector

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

    def strip(x, width, height, depth, material):
        bm = bmesh.new()
        # Sample the rolled tips more densely than the gentle central arch.
        for k, t in enumerate([0.447 * i / 9 for i in range(10)] + [0.465, 0.483, 0.501, LENGTH]):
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

    strip(0, 0.185, -0.0305, 0.061, EDGE)
    strip(0, 0.179, -0.007, 0.017, HIDE)
    strip(0, 0.184, -0.057, 0.009, BRASS)
    for sign in (-1, 1):
        strip(sign * 0.085, 0.007, 0.001, 0.005, THREAD)
    frame = drape(0.509)
    box((0, 0, -0.0305), (0.19, 0.021, 0.069), BRASS, 0.005)
    box((0, 0, 0.004), (0.146, 0.009, 0.005), BRASS, 0.002)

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

    arm = pieces
    pieces = []
    for angle in (-131, -49, 49, 131):
        rotate = Matrix.Rotation(radians(angle), 4, "Z")
        pieces.extend((bm, m, rotate @ local) for bm, m, local in arm)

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
    return pieces


def build():
    register_item_materials()
    pieces = sculpt()
    points = np.array([transform @ v.co for bm, _, transform in pieces for v in bm.verts])
    # Match item 62's original XZ bounds, leave the approved rise intact.
    fit = Matrix.Diagonal((0.4413442 / max(points[:, 0]), 0.39425093 / max(points[:, 1]), 1, 1))
    fit[2][3] = -min(points[:, 2])
    groups = defaultdict(list)
    for bm, material, transform in pieces:
        world = fit @ transform
        normal_matrix = world.to_3x3().inverted().transposed()
        for face in bm.faces:
            corners = []
            for v in face.verts:
                x, y, z = world @ v.co
                nx, ny, nz = (normal_matrix @ v.normal).normalized()
                # Oblique projection keeps the grain continuous across bevels.
                u, w = v.co.x + 0.42 * v.co.z, v.co.y + 0.58 * v.co.z
                corners.append((x, z, -y, nx, nz, -ny, u * 5, w * 5))
            # BMesh can change the start loop and face order between processes.
            start = corners.index(min(corners))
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
                material,
                data[:, :3],
                data[:, 3:6],
                triangles[order].flatten().astype(np.uint32),
                uvs=data[:, 6:8],
                colors=np.tile(np.asarray(TINT[material], dtype=np.float32), (len(data), 1)),
            )
        )
    scene.add("pu_comb", parts)
    textures = {}
    glb = scene_to_glb_bytes(scene, embed_textures=False, texture_registry=textures, tag_team_slot=True)
    print(validate_glb(glb, texture_registry=textures))
    (SCULPTED_DIR / "pu_comb.glb").write_bytes(glb)


if __name__ == "__main__":
    build()
