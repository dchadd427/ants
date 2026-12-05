"""Voxel-distressed letter geometry, 3D cookie-cutter ant carver, and sculpted dirt crumbs.

Companion module for `tools.ant_models.build_ants_logo`:
  - Pure 3D cookie-cutter ant stencil carved straight through the solid chunky `'n'` block:
    1. Single-loop watertight `BOOLEAN DIFFERENCE` (`EXACT`) punches the full 6-legged ant
       body silhouette (curved clubbed antennae, broad heart-shield head, 3 pairs of
       articulated bent insect legs — raised front forelegs, angled middle legs, and
       downward-stepping hind legs — slim pinched petiole waist, and plump oval lower
       abdomen opening cleanly into the `'n'` baseline arch) with `RawCarvedDirtWall`
       dark muddy 3D inner walls.
    2. Flush-aligned, voxel-distressed dirty-letter stencil eye rings (with punched-through
       `alpha == 0` pupil holes!) and twin curved floating caliper mandible pincer islands
       (framing a sharp V-bite gap beneath the eyes) share the exact same world-space
       weathered cobalt/mud `'n'` shader and dark packed-mud extruded walls, so the ant's
       eyes, mandibles, body, and 6 bent legs read unmistakably as a stamped 3D cookie cutout!
  - Sculpted faceted 3D soil clods, dry clay crumbs, and chipped paint flecks.
"""
from __future__ import annotations

import math
from typing import Dict, List, Sequence, Tuple

from tools.ant_models.logo_grunge_shaders import build_crumb_material

PointSpec = Tuple[float, float, str]  # (x, z, handle_type: "AUTO" or "VECTOR")


# ---------------------------------------------------------------------------
# Cookie-cutter ant stencil loops in `'n'`-local (x, z) coordinates
# ---------------------------------------------------------------------------

def _ellipse_loop(
    cx: float,
    cz: float,
    rx: float,
    rz: float,
    *,
    rot_deg: float = 0.0,
    n_pts: int = 16,
) -> List[PointSpec]:
    """Generate a smooth closed Bezier oval loop in (x, z)."""
    ang0 = math.radians(rot_deg)
    ca, sa = math.cos(ang0), math.sin(ang0)
    pts: List[PointSpec] = []
    for i in range(n_pts):
        t = (2.0 * math.pi * i) / n_pts
        lx = rx * math.cos(t)
        lz = rz * math.sin(t)
        px = cx + lx * ca - lz * sa
        pz = cz + lx * sa + lz * ca
        pts.append((px, pz, "AUTO"))
    return pts


def _make_symmetric_body(
    right_side_bottom_to_top: Sequence[PointSpec],
    crown_mid: PointSpec,
) -> List[PointSpec]:
    """Build a single clean CCW closed symmetric loop from right-half points + center crown."""
    right = list(right_side_bottom_to_top)
    left = [(-x, z, h) for (x, z, h) in reversed(right)]
    return right + [crown_mid] + left


def cookie_cutter_ant_loops() -> Dict[str, List[List[PointSpec]]]:
    """Return bespoke cookie-cutter ant stencil loops in `'n'`-local (x, z) space.

    `'n'` spans X in [-0.70, +0.70], Z in [0.00, 1.29].
    All cutout limb & mandible channels are >= 0.072 wide to remain clearly open
    (`alpha == 0`) through the full 3D extruded thickness with rich muddy inner walls,
    and all solid `'n'` dividers stay chunky (>= 0.056) under voxel distressing.
    """
    # Right-half contour for locked M3 (`Floating Caliper Pincer Islands` + 6 bent ant legs):
    # bottom-right open `'n'` arch -> plump oval abdomen -> pinched petiole waist ->
    # 3 pairs of wide-daylight articulated bent insect legs -> broad heart-shield head
    # (generous halo around eye rings & twin floating caliper pincer mandibles) -> curved antenna.
    right_half: List[PointSpec] = [
        # Open `'n'` bottom arch framing a plump oval ant abdomen (gaster)
        (0.145, -0.20, "VECTOR"),
        (0.145, 0.025, "AUTO"),
        (0.218, 0.112, "AUTO"),   # plump oval gaster bulge
        (0.165, 0.190, "AUTO"),
        (0.088, 0.222, "AUTO"),   # crisp pinched ant petiole waist!
        # Pair 3 (Hind leg): wide-daylight 0.088 femur -> sharp knee -> steep downward shin & foot
        (0.250, 0.185, "VECTOR"), # inner hind femur
        (0.358, 0.202, "VECTOR"), # inner hind knee crook
        (0.402, 0.072, "VECTOR"), # inner hind tibia stepping steeply down
        (0.502, 0.072, "AUTO"),   # hind foot tip (sturdy >=0.07 blue floor, >=0.20 outer `'n'` pillar)
        (0.498, 0.155, "AUTO"),   # outer hind tibia
        (0.452, 0.282, "VECTOR"), # SHARP pointed outer hind knee!
        (0.245, 0.275, "AUTO"),   # upper hind femur (0.090 vertical opening -> clear alpha=0 daylight!)
        (0.105, 0.275, "AUTO"),   # lower thorax
        # Pair 2 (Middle leg): wide-daylight 0.084 femur -> sharp knee -> angled downward shin
        (0.132, 0.335, "AUTO"),   # mid thorax
        (0.295, 0.342, "VECTOR"), # inner mid femur
        (0.398, 0.368, "VECTOR"), # inner mid knee crook
        (0.462, 0.278, "VECTOR"), # inner mid tibia
        (0.550, 0.292, "AUTO"),   # tapered mid foot tip (>=0.15 outer `'n'` pillar!)
        (0.532, 0.375, "AUTO"),   # outer mid tibia
        (0.450, 0.454, "VECTOR"), # SHARP pointed outer mid knee!
        (0.260, 0.425, "AUTO"),   # upper mid femur (0.083 vertical opening!)
        (0.102, 0.410, "AUTO"),   # upper thorax waist
        # Pair 1 (Front leg / raised foreleg): wide-daylight femur -> sharp elbow -> raised claw tip
        (0.120, 0.448, "AUTO"),   # shoulder
        (0.295, 0.452, "VECTOR"), # lower front femur
        (0.448, 0.506, "VECTOR"), # SHARP outer front elbow!
        (0.538, 0.684, "AUTO"),   # outer forearm
        (0.478, 0.748, "AUTO"),   # raised front leg claw/tip
        (0.420, 0.684, "AUTO"),   # inner forearm
        (0.372, 0.562, "VECTOR"), # inner front elbow crook
        (0.318, 0.490, "AUTO"),   # crisp armpit cleanly separated from wide lower cheek
        # Wide lower jaw & broad heart-shield head (generous 3D-safe halo around floating
        # caliper mandible pincers and both dirty-blue eye rings!)
        (0.182, 0.468, "AUTO"),   # generous lower jaw floor clearing mandible 3D walls!
        (0.354, 0.568, "AUTO"),   # wide lower cheek (crisp 360-deg halo around both mandibles!)
        (0.358, 0.682, "AUTO"),   # mid cheek
        (0.330, 0.790, "AUTO"),   # temple
        (0.272, 0.928, "AUTO"),   # upper brow
        (0.162, 0.970, "AUTO"),   # outer base of right antenna
        # Curved right antenna with plump clubbed tip (safely clear of top-left `'n'` dip!)
        (0.218, 1.028, "AUTO"),
        (0.286, 1.058, "AUTO"),
        (0.294, 1.128, "AUTO"),
        (0.220, 1.148, "AUTO"),
        (0.166, 1.080, "AUTO"),
        (0.124, 1.016, "AUTO"),
        (0.086, 0.982, "AUTO"),   # inner base of right antenna
    ]
    ant_body_outer = _make_symmetric_body(right_half, (0.00, 0.958, "AUTO"))

    # Chunky dirty-blue eye islands with punched-through pupil holes & full transparent halo!
    # Quirky asymmetric sizes echoing our Worker Ant's unmistakable personality, sized
    # boldly so ring walls (~0.045 thick) and punched pupils (~0.080 wide) pop at 300px!
    eye_left_outer = _ellipse_loop(-0.121, 0.826, 0.082, 0.088, rot_deg=6.0, n_pts=18)
    pupil_left = _ellipse_loop(-0.107, 0.814, 0.039, 0.044, rot_deg=4.0, n_pts=14)

    eye_right_outer = _ellipse_loop(0.119, 0.819, 0.077, 0.083, rot_deg=-5.0, n_pts=18)
    pupil_right = _ellipse_loop(0.106, 0.808, 0.036, 0.041, rot_deg=-4.0, n_pts=14)

    # Twin floating curved caliper mandible pincer islands (M3):
    # High inner jaw shoulder arching outward & downward then hooking sharply inward
    # toward a crisp, unmistakably open V-bite pincer gap between facing tips!
    mandible_right: List[PointSpec] = [
        (0.116, 0.684, "VECTOR"), # upper inner jaw crest (inverted arch -> zero smile!)
        (0.204, 0.660, "AUTO"),   # muscular outer mandible shoulder
        (0.224, 0.596, "AUTO"),   # outer convex caliper curve (360-deg halo clearance!)
        (0.168, 0.550, "AUTO"),   # lower blade corner
        (0.064, 0.568, "VECTOR"), # SHARP inward-pointing pincer fang tip (crisp open V-gap!)
        (0.150, 0.598, "AUTO"),   # deep concave inner bite scoop!
        (0.150, 0.646, "AUTO"),   # inner mandible throat
    ]
    mandible_left: List[PointSpec] = [(-x, z, h) for (x, z, h) in reversed(mandible_right)]

    return {
        "body_outer": [ant_body_outer],
        "eye_left_outer": [eye_left_outer],
        "pupil_left": [pupil_left],
        "eye_right_outer": [eye_right_outer],
        "pupil_right": [pupil_right],
        "mandible_left": [mandible_left],
        "mandible_right": [mandible_right],
    }


# ---------------------------------------------------------------------------
# Voxel-distressed rough-hewn geometry & 3D Boolean cookie-cutter carver
# ---------------------------------------------------------------------------

def _hash_noise3(x: float, y: float, z: float, seed: float = 0.0) -> float:
    """Fast deterministic aperiodic multi-octave noise in [-1, 1] for organic chipping."""
    v1 = math.sin(x * 6.13 + y * 4.71 + z * 5.89 + seed) * math.cos(x * 4.37 - y * 3.19 - z * 7.61 + seed * 1.7)
    v2 = math.sin(x * 13.73 - y * 11.41 + z * 14.29 + seed * 2.3) * math.cos(x * 9.83 + y * 12.17 + seed * 0.9) * 0.62
    v3 = math.cos(x * 29.17 + y * 24.73 - z * 27.91 + seed * 3.1) * 0.34
    return (v1 + v2 + v3) / 1.96


def blender_distress_letter_mesh(
    bpy_mod,
    obj,
    *,
    voxel_size: float = 0.0098,
    seed: float = 1.0,
    face_wobble: float = 0.0075,
    edge_chip: float = 0.022,
    bottom_gnaw: float = 0.016,
) -> None:
    """Voxel-remesh into fine quads, lightly relax voxel terraces, then carve
    rough-hewn chipped bevels, subtle uneven faces, and dirt-scuffed bottom edges.
    """
    import bmesh

    bpy_mod.context.view_layer.objects.active = obj
    obj.select_set(True)
    rem = obj.modifiers.new(name="VoxelGrunge", type="REMESH")
    rem.mode = "VOXEL"
    rem.voxel_size = voxel_size
    rem.adaptivity = 0.0
    rem.use_smooth_shade = True
    bpy_mod.ops.object.modifier_apply(modifier=rem.name)
    obj.select_set(False)

    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bm.verts.ensure_lookup_table()
    for _ in range(2):
        bmesh.ops.smooth_vert(bm, verts=bm.verts, factor=0.38, use_axis_x=True, use_axis_y=True, use_axis_z=True)
    bm.normal_update()

    for v in bm.verts:
        co = v.co
        n = v.normal
        nz_abs = abs(n.z)
        bevel_w = max(0.0, 1.0 - abs(nz_abs - 0.52) / 0.52)
        side_w = max(0.0, 1.0 - nz_abs * 1.45)
        bottom_w = max(0.0, 1.0 - max(0.0, co.y) / 0.26)

        n_macro = _hash_noise3(co.x * 1.2, co.y * 1.2, co.z * 1.2, seed=seed)
        n_chip = _hash_noise3(co.x * 2.8, co.y * 2.8, co.z * 2.8, seed=seed + 13.7)
        chip_nick = (n_chip - 0.24 * abs(n_chip)) * edge_chip
        disp = (
            n_macro * face_wobble
            + chip_nick * (0.24 + 1.08 * bevel_w + 0.52 * side_w)
            + _hash_noise3(co.x * 4.2, co.y * 4.2, co.z * 4.2, seed=seed + 29.1) * bottom_gnaw * bottom_w
        )
        v.co += n * disp

    bm.normal_update()
    bm.to_mesh(obj.data)
    bm.free()
    obj.data.update()


def _build_single_loop_prism(
    bpy_mod,
    name: str,
    loop: Sequence[PointSpec],
    *,
    template_obj,
    extrude: float,
    bevel_depth: float,
    material,
    chip_amp: float = 0.0,
    seed: float = 1.0,
):
    """Build a strictly watertight single-loop extruded 2D-Bezier solid aligned to `template_obj`."""
    import bmesh

    curve_data = bpy_mod.data.curves.new(name=f"{name}_curve", type="CURVE")
    curve_data.dimensions = "2D"
    curve_data.fill_mode = "BOTH"
    curve_data.resolution_u = 36
    curve_data.extrude = extrude
    curve_data.bevel_depth = bevel_depth
    curve_data.bevel_resolution = 8 if bevel_depth > 0.0 else 0

    sp = curve_data.splines.new(type="BEZIER")
    sp.use_cyclic_u = True
    sp.bezier_points.add(len(loop) - 1)
    for i, (px, pz, htype) in enumerate(loop):
        bp = sp.bezier_points[i]
        bp.co = (float(px), float(pz), 0.0)
        bp.handle_left_type = htype
        bp.handle_right_type = htype

    obj = bpy_mod.data.objects.new(name, curve_data)
    bpy_mod.context.collection.objects.link(obj)
    obj.location = template_obj.location
    obj.rotation_euler = template_obj.rotation_euler
    obj.scale = template_obj.scale

    bpy_mod.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy_mod.ops.object.convert(target="MESH")
    obj.select_set(False)

    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.normal_update()
    if chip_amp > 0.0:
        for v in bm.verts:
            if abs(v.normal.z) < 0.5 and v.co.y > -0.02:
                jitter = _hash_noise3(v.co.x * 5.2, v.co.y * 5.2, v.co.z * 3.1, seed=seed) * chip_amp
                v.co.x += v.normal.x * jitter
                v.co.y += v.normal.y * jitter
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(obj.data)
    bm.free()

    for poly in obj.data.polygons:
        poly.use_smooth = True
    obj.data.materials.append(material)
    obj.data.update()
    return obj


def _apply_boolean_diff(bpy_mod, target_obj, cutter_obj, mod_name: str) -> None:
    """Apply an EXACT Boolean DIFFERENCE modifier and clean up `cutter_obj`."""
    mesh_ref = cutter_obj.data
    bpy_mod.context.view_layer.objects.active = target_obj
    target_obj.select_set(True)
    bool_mod = target_obj.modifiers.new(name=mod_name, type="BOOLEAN")
    bool_mod.operation = "DIFFERENCE"
    bool_mod.solver = "EXACT"
    bool_mod.use_self = True
    bool_mod.object = cutter_obj
    bpy_mod.ops.object.modifier_apply(modifier=bool_mod.name)
    target_obj.select_set(False)
    bpy_mod.data.objects.remove(cutter_obj, do_unlink=True)
    bpy_mod.data.meshes.remove(mesh_ref, do_unlink=True)


def blender_carve_cookie_cutter_ant_in_n(
    bpy_mod,
    letter_n_obj,
    cavity_mat,
    *,
    letter_n_mat,
    extrude: float = 0.25,
) -> None:
    """Punch the pure 3D cookie-cutter ant (6-legged segmented body + solid dirty-blue eye
    rings with punched-through pupil holes + twin curved floating caliper mandible pincers)
    cleanly through `Letter_n`!

    Uses strictly single-loop watertight solids for every Boolean pass so there are
    zero hollow shell artifacts:
      1. Punch `ant_body_outer` straight through `Letter_n` (`RawCarvedDirtWall` inside).
      2. Build solid flush-aligned dirty-blue `CookieEyeLeft`, `CookieEyeRight`,
         `CookieMandibleLeft`, and `CookieMandibleRight` meshes with the EXACT same
         `letter_n_mat` (continuous world-space weathered cobalt-cerulean + mud splatters +
         rough packed-mud extruded walls!), voxel-distress them subtly, and Boolean-punch
         clean `pupil_left` & `pupil_right` holes straight through the eyes
         (`RawCarvedDirtWall` inside each pupil!).
    """
    stencil = cookie_cutter_ant_loops()
    letter_n_obj.data.materials.append(cavity_mat)

    # 1. Single-loop watertight ant-body cutout straight through Letter_n!
    body_cutter = _build_single_loop_prism(
        bpy_mod, "AntBodyCookieCutter", stencil["body_outer"][0],
        template_obj=letter_n_obj,
        extrude=0.85,
        bevel_depth=0.0,
        material=cavity_mat,
        chip_amp=0.0036,
        seed=2.3,
    )
    _apply_boolean_diff(bpy_mod, letter_n_obj, body_cutter, "Bool_AntBodyCutout")
    for poly in letter_n_obj.data.polygons:
        poly.use_smooth = True
    letter_n_obj.data.update()

    # 2. Flush-aligned dirty weathered `'n'` eye rings (with punched-through pupils!)
    #    and twin curved floating caliper mandible pincer islands (M3)!
    # Extrude + bevel matches Letter_n's front plane (`extrude + 0.034 = 0.284`) cleanly!
    island_specs = (
        ("CookieEyeLeft", "eye_left_outer", "pupil_left", 19.1, 0.014, 0.0056, 0.0090),
        ("CookieEyeRight", "eye_right_outer", "pupil_right", 23.7, 0.014, 0.0056, 0.0090),
        ("CookieMandibleLeft", "mandible_left", None, 31.3, 0.011, 0.0048, 0.0072),
        ("CookieMandibleRight", "mandible_right", None, 37.9, 0.011, 0.0048, 0.0072),
    )

    for tag, outer_key, pupil_key, seed, island_bevel, vox_sz, chip_sz in island_specs:
        island_extrude = extrude + 0.034 - island_bevel
        island = _build_single_loop_prism(
            bpy_mod, tag, stencil[outer_key][0],
            template_obj=letter_n_obj,
            extrude=island_extrude,
            bevel_depth=island_bevel,
            material=letter_n_mat,
            chip_amp=0.0,
            seed=seed,
        )
        blender_distress_letter_mesh(
            bpy_mod, island,
            voxel_size=vox_sz,
            seed=seed,
            face_wobble=0.0038,
            edge_chip=chip_sz,
            bottom_gnaw=0.0,
        )
        if pupil_key is not None:
            island.data.materials.append(cavity_mat)
            pupil_cutter = _build_single_loop_prism(
                bpy_mod, f"{tag}_PupilPunch", stencil[pupil_key][0],
                template_obj=letter_n_obj,
                extrude=0.85,
                bevel_depth=0.0,
                material=cavity_mat,
                chip_amp=0.0018,
                seed=seed + 5.1,
            )
            _apply_boolean_diff(bpy_mod, island, pupil_cutter, f"Bool_{tag}_Pupil")
        for poly in island.data.polygons:
            poly.use_smooth = True
        island.data.update()


# ---------------------------------------------------------------------------
# Sculpted 3D dirt crumbs, soil clods & chipped paint flecks
# ---------------------------------------------------------------------------

def blender_scatter_dirt_crumbs(bpy_mod) -> None:
    """Sculpt ~60 irregular faceted 3D soil clods, dry earth crumbs & chipped paint flecks
    shedding cleanly OUTWARD from the silhouette edges, beneath the carved `'n'` cookie-cutter
    ant opening, and trailing dynamically off `!` — never pasted on flat letter centers!
    """
    import bmesh

    mat_dark_mud = build_crumb_material(bpy_mod, "CrumbDarkMud", (0.085, 0.046, 0.020), rough=0.96)
    mat_dry_clay = build_crumb_material(bpy_mod, "CrumbDryClay", (0.25, 0.15, 0.072), rough=0.94)
    mat_sand_grit = build_crumb_material(bpy_mod, "CrumbSandGrit", (0.39, 0.27, 0.145), rough=0.92)
    mat_blue_chip = build_crumb_material(bpy_mod, "CrumbPaintChip", (0.032, 0.115, 0.30), rough=0.86)
    mats = [mat_dark_mud, mat_dry_clay, mat_sand_grit, mat_blue_chip]

    crumbs: List[Tuple[float, float, float, float, int, float]] = [
        # Cluster 1: Fresh soil crumbs & chipped blue flecks falling from the carved `'n'` cookie-cutout!
        (-0.90, -0.22, -0.07, 0.028, 0, 0.75), (-0.79, -0.25, -0.14, 0.022, 1, 0.80),
        (-0.68, -0.24, -0.10, 0.031, 1, 0.72), (-0.56, -0.25, -0.15, 0.020, 2, 0.82),
        (-0.45, -0.23, -0.08, 0.026, 0, 0.75), (-0.34, -0.24, -0.12, 0.017, 3, 0.42),
        (-0.98, -0.24, -0.13, 0.016, 2, 0.82), (-0.61, -0.20, 0.01, 0.017, 0, 0.80),
        (-0.75, -0.19, 0.04, 0.015, 2, 0.82), (-0.96, -0.22, 0.06, 0.015, 1, 0.78),
        (-0.40, -0.22, 0.08, 0.015, 2, 0.80), (-1.18, -0.20, 1.26, 0.018, 1, 0.78),
        (-0.52, -0.20, 1.35, 0.019, 0, 0.78), (-0.28, -0.22, 1.30, 0.015, 2, 0.82),
        (-0.91, -0.20, 1.31, 0.015, 3, 0.45),
        # Cluster 2: Shedding off outer & bottom curves of `'a'`!
        (-2.52, -0.18, 0.26, 0.022, 1, 0.75), (-2.54, -0.16, 0.58, 0.016, 2, 0.82),
        (-2.46, -0.18, 0.90, 0.015, 0, 0.80), (-2.36, -0.22, -0.08, 0.030, 0, 0.72),
        (-2.16, -0.24, -0.14, 0.021, 2, 0.80), (-1.94, -0.23, -0.11, 0.027, 1, 0.74),
        (-1.72, -0.24, -0.13, 0.019, 0, 0.80), (-1.52, -0.22, -0.09, 0.024, 3, 0.44),
        (-2.24, -0.20, 1.20, 0.017, 1, 0.78), (-1.80, -0.20, 1.22, 0.014, 2, 0.82),
        # Cluster 3: Flaking off gaps & lower edges of `'t'` and `'s'`!
        (0.13, -0.22, 0.48, 0.015, 2, 0.82), (0.17, -0.22, 0.14, 0.021, 0, 0.76),
        (0.34, -0.24, -0.10, 0.028, 1, 0.74), (0.58, -0.24, -0.14, 0.020, 2, 0.82),
        (0.82, -0.23, -0.10, 0.025, 0, 0.74), (0.26, -0.20, 1.18, 0.016, 1, 0.78),
        (0.84, -0.20, 1.12, 0.017, 3, 0.44), (0.96, -0.22, 0.56, 0.014, 2, 0.82),
        (1.04, -0.22, -0.07, 0.022, 1, 0.76), (1.24, -0.24, -0.13, 0.027, 0, 0.72),
        (1.48, -0.24, -0.12, 0.020, 2, 0.80), (1.72, -0.23, -0.08, 0.025, 1, 0.74),
        (1.14, -0.20, 1.20, 0.015, 2, 0.82), (1.68, -0.20, 1.21, 0.018, 1, 0.76),
        (1.92, -0.22, 0.52, 0.015, 0, 0.80),
        # Cluster 4: Kinetic dirt clods & chips trailing tightly off the leaning `!`!
        (2.06, -0.24, -0.10, 0.024, 0, 0.74), (2.28, -0.25, -0.14, 0.020, 2, 0.82),
        (2.52, -0.24, -0.09, 0.027, 1, 0.72), (2.68, -0.22, 0.14, 0.021, 0, 0.76),
        (2.74, -0.20, 0.42, 0.017, 2, 0.80), (2.62, -0.22, 0.54, 0.022, 1, 0.74),
        (2.78, -0.19, 0.78, 0.023, 0, 0.72), (2.82, -0.18, 1.06, 0.019, 1, 0.76),
        (2.80, -0.17, 1.32, 0.016, 2, 0.82), (2.68, -0.18, 1.50, 0.020, 3, 0.45),
        (2.46, -0.19, 1.56, 0.015, 2, 0.80), (2.12, -0.20, 1.44, 0.017, 1, 0.78),
        # Tiny dry dust flecks nestled in the gaps between letters for gritty motion!
        (-1.42, -0.22, 0.86, 0.014, 2, 0.84), (-1.40, -0.22, 0.36, 0.014, 1, 0.82),
        (0.07, -0.22, 0.82, 0.014, 1, 0.82), (1.01, -0.22, 0.86, 0.013, 2, 0.84),
        (1.98, -0.22, 0.94, 0.014, 2, 0.84), (2.03, -0.22, 0.24, 0.014, 1, 0.82),
        (0.54, -0.20, 1.42, 0.015, 1, 0.82), (-1.44, -0.20, 1.18, 0.014, 2, 0.84),
    ]

    for idx, (cx, cy, cz, rad, mat_idx, flat_y) in enumerate(crumbs):
        mesh = bpy_mod.data.meshes.new(f"DirtCrumb_{idx:02d}")
        bm = bmesh.new()
        bmesh.ops.create_icosphere(bm, subdivisions=2, radius=rad)
        seed = 3.7 * idx + 1.1
        sx = 0.78 + 0.48 * abs(math.sin(seed * 1.3))
        sy = flat_y * (0.72 + 0.40 * abs(math.cos(seed * 1.9)))
        sz = 0.74 + 0.50 * abs(math.sin(seed * 2.7 + 0.6))
        for v in bm.verts:
            d = 1.0 + 0.34 * _hash_noise3(v.co.x * 45.0, v.co.y * 45.0, v.co.z * 45.0, seed=seed)
            v.co.x *= sx * d
            v.co.y *= sy * d
            v.co.z *= sz * d
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.to_mesh(mesh)
        bm.free()

        for poly in mesh.polygons:
            poly.use_smooth = False
        mesh.materials.append(mats[mat_idx])

        obj = bpy_mod.data.objects.new(f"DirtCrumb_{idx:02d}", mesh)
        bpy_mod.context.collection.objects.link(obj)
        obj.location = (cx, cy, cz)
        obj.rotation_euler = (seed * 0.9, seed * 1.4, seed * 2.1)
