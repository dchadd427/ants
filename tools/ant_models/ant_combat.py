"""Sculpted high-detail 3D model for the Combat Ant: an armored gorilla commando.

Built directly with `mesh_core.py` (independent of `base_ant`) to match the
original `acst` low, wide, rounded hunched gorilla silhouette (~2.5x Worker
width, ~0.98-1.02x Worker height, compact tucked depth) with smooth riveted
armor and real sculpted hardware detail:
- Wide armored heart-shield head tucked low and forward with a compact domed
  crown, crisp vertical & V-plate cranial seams with steel rivets, bold V-brow
  ridge, huge fierce 3-part eyes, plump lobster-claw mandibles with inner bite
  teeth, and short kinked dark antennae
- Pivoted `eyelid_left` / `eyelid_right` nodes with the shared glTF 2.0 "Blink"
  clip and strict radial clearance outside sclera/iris/pupil across all frames
- Smooth rounded hunched dome/egg carapace torso, overlapping curved scale-
  plated pauldrons studded with `gear_steel` rivets, wide-sweeping curved
  muscular ape arms with riveted gauntlets and dark clawed fists, short tucked
  smooth flowing dark muscular legs (zero knee glitches) grounded at Y = 0.0,
  and a compact tucked 3-step gaster
- Crossed gold straps, three clasped pockets along each front and rear diagonal
- Signature hot-magenta (`bomb_charge`) Rambo cloth strip wrapped snugly around
  the RIGHT (-X) upper arm with a tied outer knot and twin fluttering V-tails

Coordinate system (glTF 2.0 right-handed):
  +Y = up (feet grounded cleanly at Y = 0.0)
  +Z = front (South / canonical camera 301)
  +X = ant's left (viewer's right from front), -X = ant's right
"""
from __future__ import annotations

import math
from typing import List, Optional, Sequence, Tuple

import numpy as np

try:
    from .base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip
    from .hit_clips import add_combat_hit
    from .mesh_core import (
        AnimationChannel,
        MeshPart,
        SceneBuilder,
        catmull_rom_spline,
        cone,
        curved_tube,
        cylinder,
        ellipsoid,
        get_lod,
        hemisphere_shell,
        lathe,
        lod_profile,
        quat_from_axis_angle,
        quat_from_euler_xyz,
        quat_mul,
        recompute_smooth_normals,
        rounded_box,
        sphere,
        superellipsoid,
        swept_tube,
        torus_arc,
    )
    from .weather_gear import add_weather_gear
except ImportError:
    from base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip  # type: ignore
    from hit_clips import add_combat_hit  # type: ignore
    from weather_gear import add_weather_gear  # type: ignore
    from mesh_core import (  # type: ignore
        AnimationChannel,
        MeshPart,
        SceneBuilder,
        catmull_rom_spline,
        cone,
        curved_tube,
        cylinder,
        ellipsoid,
        get_lod,
        hemisphere_shell,
        lathe,
        lod_profile,
        quat_from_axis_angle,
        quat_from_euler_xyz,
        quat_mul,
        recompute_smooth_normals,
        rounded_box,
        sphere,
        superellipsoid,
        swept_tube,
        torus_arc,
    )

Vec3 = Tuple[float, float, float]

# Low, shoulder-sunk linebacker commando head tucked directly between massive squared shoulders (`acst301`/`901`).
HEAD_CENTER: Vec3 = (0.0, 0.878, 0.152)
HEAD_SCALE = 1.00
EYE_OFFSET: Vec3 = (0.098, -0.002, 0.128)  # left eye relative to head center

# Wide-sweeping curved gorilla arm path (left +X; right -X mirrors cleanly; athletic compact 1998 silhouette).
ARM_PTS_LEFT: List[Vec3] = [
    (0.282, 0.680, -0.015),   # broad muscular shoulder socket
    (0.428, 0.562, 0.025),    # muscular outer ape bicep
    (0.458, 0.376, 0.088),    # sweeping muscular outer elbow/forearm
    (0.398, 0.240, 0.176),    # heavy beveled gauntlet wrist
    (0.354, 0.194, 0.216),    # low crouched dark fist center
]


def _normalize(v: np.ndarray, fallback: Vec3 = (0.0, 1.0, 0.0)) -> np.ndarray:
    n = float(np.linalg.norm(v))
    if n > 1e-10:
        return v / n
    fb = np.asarray(fallback, dtype=np.float64)
    return fb / float(np.linalg.norm(fb))


def _frame(origin: Sequence[float], x_axis: np.ndarray, y_axis: np.ndarray, z_axis: np.ndarray) -> np.ndarray:
    mat = np.eye(4, dtype=np.float64)
    mat[:3, 0], mat[:3, 1], mat[:3, 2], mat[:3, 3] = x_axis, y_axis, z_axis, np.asarray(origin, dtype=np.float64)
    return mat


def _axis_frame(p0: Sequence[float], p1: Sequence[float]) -> Tuple[np.ndarray, float]:
    a, b = np.asarray(p0, dtype=np.float64), np.asarray(p1, dtype=np.float64)
    y = _normalize(b - a)
    ref = np.array([0.0, 0.0, 1.0]) if abs(y[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    x = _normalize(np.cross(y, ref))
    z = np.cross(x, y)
    return _frame(a, x, y, z), float(np.linalg.norm(b - a))


def _ring_on_segment(
    p0: Sequence[float],
    p1: Sequence[float],
    frac: float,
    major_r: float,
    minor_r: float,
    *,
    name: str,
    material: str,
) -> MeshPart:
    mat, length = _axis_frame(p0, p1)
    ring = torus_arc(major_r, minor_r, u_segs=18, v_segs=6, plane="xz", name=name, material=material)
    return ring.translate(0.0, frac * length, 0.0).transform(mat)


def _rivet(pos: np.ndarray, normal: np.ndarray, name: str, radius: float = 0.012, material: str = "gear_steel") -> MeshPart:
    n = _normalize(normal)
    ref = np.array([1.0, 0.0, 0.0]) if abs(n[0]) < 0.9 else np.array([0.0, 0.0, 1.0])
    x = _normalize(np.cross(ref, n))
    z = np.cross(x, n)
    dome = ellipsoid(radius, 0.56 * radius, radius, u_segs=8, v_segs=5, name=name, material=material)
    return dome.transform(_frame(pos, x, n, z))


def _super_top(rx: float, ry: float, rz: float, e1: float, e2: float, lx: float, lz: float) -> float:
    h = (abs(lx / rx) ** (2.0 / e2) + abs(lz / rz) ** (2.0 / e2)) ** (e2 / e1)
    return ry * max(0.0, 1.0 - h) ** (e1 / 2.0)


def _sculpted_ribbon_mesh(
    pts: np.ndarray,
    out_normals: np.ndarray,
    half_widths: np.ndarray,
    half_thicknesses: np.ndarray,
    *,
    lining=None,
    closed: bool = False,
    profile_segs: int = 8,
    name: str = "ribbon",
    material: str = "chitin_dark",
) -> MeshPart:
    """Sweep a smooth beveled strap or cloth band oriented flush to `out_normals`."""
    n = len(pts)
    tangents = np.zeros((n, 3), dtype=np.float64)
    for i in range(n):
        d = pts[(i + 1) % n] - pts[(i - 1) % n] if closed else pts[min(i + 1, n - 1)] - pts[max(i - 1, 0)]
        tangents[i] = _normalize(d)

    angs = np.linspace(0.0, 2.0 * math.pi, profile_segs, endpoint=False)
    cu = np.sign(np.cos(angs)) * (np.abs(np.cos(angs)) ** 0.68)
    su = np.sign(np.sin(angs)) * (np.abs(np.sin(angs)) ** 0.68)

    rings: List[np.ndarray] = []
    for i in range(n):
        t = tangents[i]
        o = _normalize(out_normals[i] - np.dot(out_normals[i], t) * t, (0.0, 0.0, 1.0))
        w = _normalize(np.cross(o, t), (1.0, 0.0, 0.0))
        o = _normalize(np.cross(t, w), (0.0, 1.0, 0.0))
        ring = pts[i] + np.outer(half_widths[i] * cu, w) + np.outer(half_thicknesses[i] * su, o)
        if lining is not None:
            ring += np.outer(np.maximum(0, -su), lining[i])
        rings.append(ring)

    blocks: List[np.ndarray] = []
    if not closed:
        blocks.append((pts[0] - half_thicknesses[0] * tangents[0])[None, :])
    ring_off = len(blocks)
    blocks.extend(rings)
    end_cap_idx = ring_off + n * profile_segs
    if not closed:
        blocks.append((pts[-1] + half_thicknesses[-1] * tangents[-1])[None, :])

    positions = np.vstack(blocks).astype(np.float32)
    tris: List[Tuple[int, int, int]] = []
    if not closed:
        tris.extend((0, ring_off + (k + 1) % profile_segs, ring_off + k) for k in range(profile_segs))
    for r in range(n if closed else n - 1):
        b0, b1 = ring_off + r * profile_segs, ring_off + ((r + 1) % n) * profile_segs
        for k in range(profile_segs):
            nk = (k + 1) % profile_segs
            tris.append((b0 + k, b0 + nk, b1 + nk))
            tris.append((b0 + k, b1 + nk, b1 + k))
    if not closed:
        b_last = ring_off + (n - 1) * profile_segs
        tris.extend((end_cap_idx, b_last + k, b_last + (k + 1) % profile_segs) for k in range(profile_segs))

    indices = np.asarray(tris, dtype=np.uint32).reshape(-1)
    return MeshPart(name, material, positions, recompute_smooth_normals(positions, indices), indices).ensure_outward()


# ---------------------------------------------------------------------------
# Rounded hunched dome torso, curved scale-plated pauldrons, compact gaster
# ---------------------------------------------------------------------------

def _upright_torso_deform(pos: np.ndarray) -> np.ndarray:
    """Round the upper back and roll the crest toward the neck."""
    p = pos.copy()
    x, y, z = p[:, 0], p[:, 1], p[:, 2]
    upper = np.clip((y + 0.04) / 0.24, 0.0, 1.0)
    lower = np.clip(-y / 0.24, 0.0, 1.0)
    p[:, 0] = x * (1.0 + 0.10 * upper - 0.16 * (lower ** 1.40))
    p[:, 2] = z * (1.0 - 0.12 * (lower ** 1.30))
    back_swell = np.clip((-z) / 0.22, 0.0, 1.0) * np.exp(-((y - 0.04) / 0.18) ** 2)
    p[:, 2] += upper * (0.070 - 0.038 * np.clip(z / 0.12, 0, 1)) - 0.030 * back_swell
    spine = np.exp(-(x / 0.024) ** 2) * np.clip((-z) / 0.18, 0.0, 1.0)
    p[:, 2] += 0.008 * spine
    return p


def _build_torso(scene: SceneBuilder) -> None:
    """Build the barrel chest, shoulder sockets, thick neck and gaster."""
    lod = get_lod()
    core = superellipsoid(0.278, 0.234, 0.214, e1=0.84, e2=0.88, u_segs=20, v_segs=14, name="thorax_core", material="chitin_dark").translate(0.0, 0.505, -0.022)
    # Keep the back full above the belt and roll the crest forward.
    dorsal = (
        superellipsoid(0.335, 0.277, 0.252, e1=0.82, e2=0.86, u_segs=26, v_segs=18, name="dorsal_carapace", material="chitin_team")
        .deform(_upright_torso_deform)
        .rotate_xyz(rx=0.08)
        .translate(0.0, 0.608, -0.048)
    )
    chest = superellipsoid(0.282, 0.192, 0.158, e1=0.82, e2=0.86, u_segs=20, v_segs=14, name="barrel_chest", material="chitin_team").rotate_xyz(rx=0.08).translate(0.0, 0.542, 0.056)
    scene.add("body", [core, dorsal, chest])
    if lod != "lod1":
        pec_l = superellipsoid(0.114, 0.094, 0.058, e1=0.82, e2=0.84, u_segs=16, v_segs=12, name="pectoral_plate", material="chitin_team").rotate_xyz(rx=0.14, ry=0.28, rz=-0.06).translate(0.104, 0.578, 0.122)
        scene.add_mirrored("body", pec_l)

    # Lean segmented lower abdominal plates tapering neatly into the crouched pelvis.
    abs_parts: List[MeshPart] = []
    if lod != "lod1":
        for i, (y, rx, rz, z) in enumerate(((0.394, 0.140, 0.088, 0.052), (0.336, 0.116, 0.074, 0.036))):
            plate = superellipsoid(rx, 0.036, rz, e1=0.76, e2=0.82, u_segs=18, v_segs=10, name=f"ab_plate_{i}", material="chitin_team").rotate_xyz(rx=0.14).translate(0.0, y, z)
            abs_parts.append(plate)
            seam = torus_arc(rx * 0.94, 0.0060, u_segs=18, v_segs=6, plane="xz", name=f"ab_seam_{i}", material="chitin_dark").scale(1.0, 1.0, rz / rx).rotate_xyz(rx=0.14).translate(0.0, y - 0.018, z)
            scene.add("body", seam)
        scene.add("body", abs_parts)

    pelvis = superellipsoid(0.190, 0.106, 0.142, e1=0.86, e2=0.88, u_segs=18, v_segs=12, name="pelvis_core", material="chitin_dark").translate(0.0, 0.300, -0.048)
    # Carry the rounded nape forward from the traps into the lower rear skull.
    # Keep the structural tier here. The web preset otherwise leaves only
    # one equator and two pointed caps on this silhouette-critical part.
    with lod_profile(lod):
        neck = superellipsoid(
            0.174, 0.185, 0.150, e1=0.68, e2=0.80, u_segs=18, v_segs=12,
            name="neck_collar", material="chitin_dark",
        ).deform(lambda v: v + v[:, 1:2] * np.array([0.0, 0.0, 0.22]))
    neck = neck.translate(0.0, 0.918, -0.015)
    scene.add("body", [pelvis, neck])
    if lod != "lod1":
        neck_ring = torus_arc(0.146, 0.013, u_segs=20, v_segs=8, plane="xz", name="neck_band", material="chitin_dark").scale(1.04, 1.0, 0.94).rotate_xyz(rx=0.32).translate(0.0, 0.817, 0.104)
        scene.add("body", neck_ring)
        sh_socket = (
            ellipsoid(0.052, 0.080, 0.080, u_segs=14, v_segs=10, name="shoulder_socket", material="chitin_dark")
            .rotate_xyz(rz=-0.24)
            .translate(0.282, 0.672, -0.014)
        )
        scene.add_mirrored("body", sh_socket)

    # Bridge the broader shoulder roots on both LODs, including the lifted fist poses.
    for sign in (-1, 1):
        scene.add("body", ellipsoid(.114, .123, .147, u_segs=12, v_segs=8,
                  name=f"shoulder_bridge_{sign}", material="chitin_team").translate(sign * .359, .681, .012))

    # Compact pointed 3-step gaster tucked tightly down-back behind the hips (keeps 901 E depth tight!).
    gaster_profile = [
        (0.000, 0.000), (0.028, 0.018), (0.064, 0.048), (0.056, 0.054),
        (0.088, 0.082), (0.098, 0.114), (0.090, 0.120),
        (0.104, 0.144), (0.100, 0.186), (0.072, 0.220), (0.000, 0.238),
    ]
    tilt = -0.34
    gaster = (
        lathe(gaster_profile, radial_segs=22, cap_bottom=False, cap_top=False, axis="z", name="gaster", material="chitin_team")
        .scale(1.36, 1.12, 1.0)
        .rotate_xyz(rx=tilt)
        .translate(0.0, 0.195, -0.305)
    )
    scene.add("gaster", gaster)
    if lod != "lod1":
        for idx, (s_local, maj_r) in enumerate(((0.120, 0.094), (0.054, 0.060))):
            ring = (
                torus_arc(maj_r, 0.0064, u_segs=24, v_segs=8, plane="xy", name=f"gaster_seam_{idx}", material="chitin_dark")
                .translate(0.0, 0.0, s_local)
                .scale(1.36, 1.12, 1.0)
                .rotate_xyz(rx=tilt)
                .translate(0.0, 0.195, -0.305)
            )
            scene.add("gaster", ring)



# ---------------------------------------------------------------------------
# Wide armored shield head, huge fierce eyes, zero-phase eyelids, lobster claws
# ---------------------------------------------------------------------------

def _commando_head_deform(pos: np.ndarray) -> np.ndarray:
    """Sculpt a compact, strong, softly-rounded boxy commando head (ZERO pointy alien chin!)."""
    p = pos.copy()
    x, y, z = pos[:, 0], pos[:, 1], pos[:, 2]
    ax = np.abs(x)
    front = np.clip((z + 0.02) / 0.18, 0.0, 1.0)

    # Wide, flattened boxy commando crown & broad temples (non-egg, non-alien!).
    crown = np.clip((y - 0.075) / 0.09, 0.0, 1.0)
    p[:, 0] *= 1.0 - 0.03 * (crown ** 1.8)
    p[:, 1] -= 0.016 * (crown ** 1.6)
    p[:, 2] *= 1.0 - 0.03 * (crown ** 1.8)

    # Crisp overhanging V-angled brow shelf sweeping across both fierce eyes.
    brow_y = 0.044 + 0.18 * np.minimum(ax, 0.21)
    brow_shelf = np.exp(-((y - brow_y) / 0.036) ** 2) * np.clip((z - 0.05) / 0.14, 0.0, 1.0)
    p[:, 2] += 0.024 * brow_shelf

    # Crisp narrow vertical center cranial seam + subtle V forehead armor-plate groove.
    v_seam = np.exp(-(x / 0.013) ** 2) * np.clip((y + 0.022) / 0.075, 0.0, 1.0) * front
    v_plate_y = 0.050 + 0.44 * ax
    plate_seam = np.exp(-((y - v_plate_y) / 0.014) ** 2) * np.clip((ax - 0.012) / 0.04, 0.0, 1.0) * np.clip((0.180 - ax) / 0.04, 0.0, 1.0) * front
    radial = p / np.maximum(1e-6, np.linalg.norm(p, axis=1, keepdims=True))
    p -= (0.012 * v_seam + 0.007 * plate_seam)[:, None] * radial

    # Deep recessed orbital hollows sized cleanly for the soulful olive-iris eyes.
    socket = np.exp(-(((ax - EYE_OFFSET[0]) / 0.074) ** 2 + ((y - EYE_OFFSET[1]) / 0.064) ** 2)) * np.clip((z - 0.04) / 0.14, 0.0, 1.0)
    p[:, 2] -= 0.040 * socket

    # Full, strong, gently-rounded commando jaw & cheeks (only subtle -14% taper, ZERO alien chin!).
    lower = np.clip((-y - 0.020) / 0.148, 0.0, 1.0)
    p[:, 0] *= 1.0 - 0.14 * (lower ** 1.45)
    p[:, 2] *= 1.0 - 0.08 * (lower ** 1.45)
    return p


# Fierce scowling upper eyelid droop tuned to reveal crisp bright white sclera around compact pupils.
COMBAT_LID_DROOP = 0.22


def _build_eyelid_shell(name: str, sign: float, r_outer: float, thickness: float) -> MeshPart:
    """Spherical upper eyelid shell with fierce inward V-scowl & menacing resting half-droop."""
    if get_lod() == "lod1":
        lid = rounded_box(r_outer * 1.4, 0.012, r_outer * 1.2, bevel=0.0, name=name, material="chitin_team").translate(0.0, r_outer * 0.84, 0.0)
    else:
        lid = hemisphere_shell(r_outer, r_outer, r_outer, thickness=thickness, start_phi=-0.12, u_segs=26, v_segs=12, name=name, material="chitin_team")
    # Tilt sharply inward toward nose bridge (`rz = +0.20 * sign`) and drop into fierce scowl rest.
    return lid.rotate_xyz(rx=-0.96, ry=0.26 * sign).rotate_xyz(rz=0.18 * sign).rotate_xyz(rx=COMBAT_LID_DROOP)


def _sculpt_head(scene: SceneBuilder, blink: float) -> None:
    hx, hy, hz = HEAD_CENTER
    lod = get_lod()
    # Wide, flat-topped boxy commando head (`e1=0.66, e2=0.76`, full rounded jaw!).
    cranium = (
        superellipsoid(0.248, 0.164, 0.184, e1=0.66, e2=0.76, u_segs=32, v_segs=24, name="cranium", material="chitin_team")
        .deform(_commando_head_deform)
        .translate(hx, hy, hz)
    )
    scene.add("head", cranium)

    # Thick, fiercely furrowed V-shaped armored brow ridge diving low toward the nose bridge!
    brow_pts = [
        (0.012, hy + 0.022, hz + 0.196),
        (0.070, hy + 0.046, hz + 0.198),
        (0.142, hy + 0.064, hz + 0.172),
        (0.208, hy + 0.070, hz + 0.118),
        (0.236, hy + 0.060, hz + 0.050),
    ]
    brow_rads = [(0.028, 0.024), (0.038, 0.029), (0.039, 0.030), (0.032, 0.024), (0.021, 0.017)]
    if lod != "lod1":
        brow = curved_tube(brow_pts, brow_rads, samples_per_seg=4, radial_segs=12, cap_rings=3, name="brow_ledge", material="chitin_team")
        scene.add_mirrored("head", brow)
        # Recessed dark center scowl furrow right where the thick V-brows collide above the nose bridge.
        scene.add("head", ellipsoid(0.015, 0.024, 0.016, u_segs=12, v_segs=8, name="brow_furrow", material="chitin_dark").translate(0.0, hy + 0.024, hz + 0.196))

    # Living, sparkling 5-part fierce eyes (ivory sclera + dark limbal ring + olive iris + obsidian
    # pupil + dual studio-aligned wet-eye catchlight glints) glaring slightly up from under the brow!
    ex, ey, ez = EYE_OFFSET
    eye_l = np.array([ex, hy + ey, hz + ez])
    lid_thick = 0.0065
    r_eye_max = 0.077
    for node, tag, sign in (("eyelid_left", "left", 1.0), ("eyelid_right", "right", -1.0)):
        eye = np.array([sign * ex, hy + ey, hz + ez])
        yaw = 0.27 * sign
        sclera = (
            superellipsoid(0.077, 0.067, 0.064, e1=0.94, e2=0.96, u_segs=24, v_segs=16, name=f"sclera_{tag}", material="eye_white")
            .rotate_xyz(rx=-0.08, ry=yaw)
            .translate(eye)
        )
        pupil = (
            ellipsoid(0.026, 0.025, 0.016, u_segs=18, v_segs=10, name=f"pupil_{tag}", material="eye_pupil")
            .translate(-0.005 * sign, 0.003, 0.0565)
            .rotate_xyz(rx=-0.10, ry=0.16 * sign)
            .translate(eye)
        )
        eye_list = [sclera, pupil]
        if lod != "lod1":
            scene.add(
                "eyes",
                torus_arc(0.080, 0.010, u_segs=26, v_segs=8, plane="xy", name=f"orbital_rim_{tag}", material="chitin_dark")
                .scale(1.02, 0.89, 0.86)
                .rotate_xyz(rx=-0.08, ry=yaw)
                .translate(eye + np.array([0.002 * sign, -0.002, 0.004])),
            )
            scene.add(
                "eyes",
                ellipsoid(0.082, 0.071, 0.046, u_segs=20, v_segs=12, name=f"orbital_socket_{tag}", material="chitin_dark")
                .rotate_xyz(rx=-0.08, ry=yaw)
                .translate(eye + np.array([0.0, 0.0, -0.016])),
            )
            limbal = (
                ellipsoid(0.032, 0.031, 0.018, u_segs=22, v_segs=12, name=f"limbal_{tag}", material="eye_limbal")
                .translate(-0.004 * sign, 0.002, 0.0520)
                .rotate_xyz(rx=-0.10, ry=0.18 * sign)
                .translate(eye)
            )
            iris = (
                ellipsoid(0.029, 0.028, 0.019, u_segs=20, v_segs=12, name=f"iris_{tag}", material="eye_iris")
                .translate(-0.004 * sign, 0.0025, 0.0525)
                .rotate_xyz(rx=-0.10, ry=0.18 * sign)
                .translate(eye)
            )
            eye_list = [sclera, limbal, iris, pupil]
        if lod != "lod1":
            glint_main = (
                ellipsoid(0.0074, 0.0080, 0.0022, u_segs=14, v_segs=10, name=f"catchlight_main_{tag}", material="eye_catchlight")
                .rotate_xyz(rx=-0.16, ry=-0.20)
                .translate(-0.010, 0.009, 0.0678)
                .rotate_xyz(rx=-0.08, ry=0.17 * sign)
                .translate(eye)
            )
            eye_list.append(glint_main)
        scene.add("eyes", eye_list)
        eye_pts = np.vstack([p.positions for p in eye_list]).astype(np.float64)
        r_eye_max = max(r_eye_max, float(np.max(np.linalg.norm(eye_pts - eye[None, :], axis=1))))

    # Spherical eyelids strictly outside max eye+catchlight radius + 0.0082 (stays >= 6.5 mm after 0.80x scale)!
    lid_outer_r = r_eye_max + 0.0082 + lid_thick
    rem = EYELID_CLOSED_ANGLE - COMBAT_LID_DROOP
    rest = quat_from_axis_angle((1.0, 0.0, 0.0), max(0.0, min(1.0, float(blink))) * rem)
    for node, sign in (("eyelid_left", 1.0), ("eyelid_right", -1.0)):
        scene.add(node, _build_eyelid_shell(f"{node}_shell", sign=sign, r_outer=lid_outer_r, thickness=lid_thick))
        scene.set_node_transform(node, translation=(sign * eye_l[0], eye_l[1], eye_l[2]), rotation=rest)
    scene.add_blink_animation(("eyelid_left", "eyelid_right"), closed_angle=rem, name="Blink")

    # Flush tapered V-chin clypeus + dark mouth recess + plump chunky lobster-claw mandibles.
    if lod != "lod1":
        scene.add(
            "head",
            superellipsoid(0.044, 0.024, 0.032, e1=0.78, e2=0.84, u_segs=16, v_segs=10, name="clypeus", material="chitin_team")
            .rotate_xyz(rx=0.34)
            .translate(0.0, hy - 0.096, hz + 0.146),
        )
        scene.add("head", ellipsoid(0.048, 0.028, 0.034, u_segs=14, v_segs=10, name="mouth_cleft", material="chitin_dark").translate(0.0, hy - 0.128, hz + 0.144))
        scene.add_mirrored(
            "head",
            ellipsoid(0.040, 0.036, 0.034, u_segs=14, v_segs=10, name="mandible_socket", material="chitin_dark")
            .translate(0.092, hy - 0.114, hz + 0.112),
        )
    # Broad roots sweep low, then turn up into separated cutting tips.
    jaw_pts = [
        (0.092, hy - 0.114, hz + 0.114),
        (0.115, hy - 0.140, hz + 0.168),
        (0.094, hy - 0.160, hz + 0.214),
        (0.049, hy - 0.157, hz + 0.242),
        (0.012, hy - 0.138, hz + 0.259),
    ]
    jaw_rads = [(0.040, 0.041), (0.050, 0.048), (0.044, 0.039), (0.020, 0.020), (0.004, 0.004)]
    if lod == "lod1":
        jaw_pts.pop(3)
        jaw_rads.pop(3)
    jaw = curved_tube(
        jaw_pts, jaw_rads, samples_per_seg=4, radial_segs=16, cap_rings=4,
        name="mandible_claw", material="chitin_dark",
    )
    scene.add_mirrored("mandibles", jaw)
    if lod != "lod1":
        for t_idx, (tx, ty, tz, rx, ry, rz, yaw_deg) in enumerate((
            (0.074, hy - 0.124, hz + 0.178, 0.015, 0.014, 0.014, 24.0),
            (0.061, hy - 0.140, hz + 0.208, 0.014, 0.013, 0.014, 10.0),
            (0.044, hy - 0.151, hz + 0.232, 0.012, 0.011, 0.012, -8.0),
        )):
            tooth = (
                superellipsoid(rx, ry, rz, e1=0.68, e2=0.72, u_segs=12, v_segs=8, name=f"mandible_tooth_{t_idx}", material="fuse_white")
                .rotate_xyz(ry=yaw_deg, degrees=True)
                .translate(tx, ty, tz)
            )
            scene.add_mirrored("mandibles", tooth)

    # Asymmetric battle-ready team-tinted dark antennae pivoted cleanly at their bases (`antenna_left`/`antenna_right`).
    ant_specs = (
        ("left",  (+0.118, hy + 0.128, hz + 0.060), (+0.136, hy + 0.194, hz + 0.072), (+0.160, hy + 0.248, hz + 0.088), (+0.188, hy + 0.266, hz + 0.146), (+0.200, hy + 0.228, hz + 0.192), -0.30),
        ("right", (-0.118, hy + 0.128, hz + 0.052), (-0.142, hy + 0.200, hz + 0.036), (-0.176, hy + 0.264, hz + 0.020), (-0.216, hy + 0.286, hz + 0.056), (-0.230, hy + 0.262, hz + 0.104), +0.34),
    )
    for tag, base, mid_a, elbow, club1, club2, rz_s in ant_specs:
        ant_node = f"antenna_{tag}"
        ant_parts: List[MeshPart] = []
        if lod == "lod1":
            ant_parts.append(swept_tube([base, elbow, club2], [0.026, 0.025, 0.048], radial_segs=12, smooth_subdiv=0, cap_rings=1, name=f"antenna_club_{tag}", material="chitin_dark"))
        else:
            ant_parts.append(swept_tube([base, mid_a, elbow], [0.026, 0.022, 0.025], radial_segs=12, smooth_subdiv=2, cap_rings=2, name=f"antenna_scape_{tag}", material="chitin_dark"))
            ant_parts.append(curved_tube([elbow, club1, club2], [0.024, 0.043, 0.052], samples_per_seg=5, radial_segs=14, cap_rings=5, name=f"antenna_club_{tag}", material="chitin_dark"))
            ant_parts.append(ellipsoid(0.039, 0.021, 0.039, u_segs=12, v_segs=8, name=f"antenna_socket_{tag}", material="chitin_dark").rotate_xyz(rx=0.20, rz=rz_s).translate(*base))
        bx_a, by_a, bz_a = base
        scene.add(ant_node, [p.translate(-bx_a, -by_a, -bz_a) for p in ant_parts])
        scene.set_node_transform(ant_node, translation=base)


def _build_head(scene: SceneBuilder, blink: float) -> None:
    head = SceneBuilder(name="combat_head")
    _sculpt_head(head, blink)
    head.translate_all(-HEAD_CENTER[0], -HEAD_CENTER[1], -HEAD_CENTER[2])
    head.scale_all(HEAD_SCALE, HEAD_SCALE, 0.84 * HEAD_SCALE)
    head.translate_all(0, HEAD_CENTER[1], HEAD_CENTER[2] - 0.025)
    scene.merge_from(head)


# ---------------------------------------------------------------------------
# Wide-sweeping curved gorilla arms, riveted gauntlets, short flowing legs
# ---------------------------------------------------------------------------

def _build_arms(scene: SceneBuilder) -> Tuple[np.ndarray, np.ndarray, List[MeshPart]]:
    """Build clean, distinct sculpted muscular ape arms (zero stacked scales, rivets, or lumpy blobs!).

    Returns `(right_bicep_center, right_bicep_tangent, right_arm_parts)`.
    """
    pts = [np.asarray(p, dtype=np.float64) for p in ARM_PTS_LEFT]
    sh, mid, el, wr, fi = pts
    pts_r = [np.array([-p[0], p[1], p[2]], dtype=np.float64) for p in pts]
    sh_r, mid_r, el_r, wr_r, fi_r = pts_r
    lod = get_lod()

    # Beefy sculpted ape upper arms (~1.24x fuller deltoid-to-bicep shoulder transition)
    # flowing smoothly into muscular forearms & cohesive sculpted green brawler fists.
    u_l_pts = [sh, mid, el] if lod == "lod1" else [sh, 0.52 * sh + 0.48 * mid, mid, el]
    u_l_rads = [0.100, 0.128, 0.092] if lod == "lod1" else [0.100, 0.126, 0.128, 0.092]
    f_l_pts = [el, wr, fi] if lod == "lod1" else [el, 0.45 * el + 0.55 * wr, wr, fi]
    f_l_rads = [0.090, 0.076, 0.064] if lod == "lod1" else [0.090, 0.098, 0.072, 0.064]
    u_r_pts = [sh_r, mid_r, el_r] if lod == "lod1" else [sh_r, 0.52 * sh_r + 0.48 * mid_r, mid_r, el_r]
    f_r_pts = [el_r, wr_r, fi_r] if lod == "lod1" else [el_r, 0.45 * el_r + 0.55 * wr_r, wr_r, fi_r]

    u_l_rads = [r * 1.13 for r in u_l_rads]
    f_l_rads = [r * 1.15 for r in f_l_rads]
    u_l_parts: List[MeshPart] = [curved_tube(u_l_pts, u_l_rads, samples_per_seg=5, radial_segs=18, cap_rings=4, name="gorilla_upper_left", material="chitin_team")]
    f_l_parts: List[MeshPart] = [curved_tube(f_l_pts, f_l_rads, samples_per_seg=5, radial_segs=16, cap_rings=4, name="gorilla_forearm_left", material="chitin_dark")]
    u_r_parts: List[MeshPart] = [curved_tube(u_r_pts, u_l_rads, samples_per_seg=5, radial_segs=18, cap_rings=4, name="gorilla_upper_right", material="chitin_team")]
    f_r_parts: List[MeshPart] = [curved_tube(f_r_pts, f_l_rads, samples_per_seg=5, radial_segs=16, cap_rings=4, name="gorilla_forearm_right", material="chitin_dark")]
    if lod != "lod1":
        u_l_parts.append(sphere(0.090, u_segs=14, v_segs=10, name="elbow_joint_left", material="chitin_dark").translate(el))
        u_r_parts.append(sphere(0.090, u_segs=14, v_segs=10, name="elbow_joint_right", material="chitin_dark").translate(el_r))

    def _add_forearm_pair(part: MeshPart) -> None:
        f_l_parts.append(part)
        f_r_parts.append(part.mirror_x(f"{part.name}_right"))

    deltoid_l = (
        superellipsoid(0.144, 0.139, 0.148, e1=0.68, e2=0.72, u_segs=18, v_segs=12, name="deltoid_cap", material="chitin_team")
        .rotate_xyz(rz=-0.46)
        .translate(0.354, 0.676, -0.004)
    )
    deltoid_r = deltoid_l.mirror_x("deltoid_cap_right")
    if lod != "lod1":
        u_l_parts.append(deltoid_l)
        u_r_parts.append(deltoid_r)
        forearm_muscle = (
            superellipsoid(0.076, 0.074, 0.104, e1=0.82, e2=0.86, u_segs=16, v_segs=12, name="forearm_muscle", material="chitin_dark")
            .rotate_xyz(rx=0.62, ry=-0.42, rz=0.16)
            .translate(0.482, 0.312, 0.136)
        )
        _add_forearm_pair(forearm_muscle)

    _add_forearm_pair(
        superellipsoid(0.085, 0.081, 0.094, e1=0.56, e2=0.62, u_segs=20, v_segs=14, name="fist_block", material="chitin_dark")
        .rotate_xyz(rx=0.20, ry=-0.44, rz=0.14)
        .translate(fi + np.array([-0.004, -0.006, 0.022])),
    )
    if lod != "lod1":
        _add_forearm_pair(
            superellipsoid(0.058, 0.064, 0.056, e1=0.58, e2=0.64, u_segs=16, v_segs=12, name="fist_knuckle_fold", material="chitin_dark")
            .rotate_xyz(rx=0.22, ry=-0.58, rz=0.12)
            .translate(fi + np.array([-0.036, -0.015, 0.048])),
        )
        _add_forearm_pair(
            superellipsoid(0.044, 0.035, 0.052, e1=0.64, e2=0.70, u_segs=14, v_segs=10, name="fist_thumb_tuck", material="chitin_dark")
            .rotate_xyz(rx=0.14, ry=-0.72, rz=0.26)
            .translate(fi + np.array([-0.039, 0.030, 0.038])),
        )

    # Sample right (-X) mid-to-lower bicep (`idx = 13`) cleanly below the smooth deltoid cap
    # and just above the elbow bend so the hot-magenta cloth strip sits at authentic `acst301`/`901` height!
    sampled = catmull_rom_spline(ARM_PTS_LEFT, samples_per_seg=10)
    idx = 13
    p_l = sampled[idx]
    t_l = _normalize(sampled[idx + 1] - sampled[idx - 1])
    right_arm_parts = u_r_parts + f_r_parts

    # Standardize arm nodes with `base_ant.py`: `arm_{left,right}` at shoulders, `forearm_{left,right}` at elbows.
    for node_n, piv, parts_list in (
        ("arm_left", sh, u_l_parts),
        ("forearm_left", el, f_l_parts),
        ("arm_right", sh_r, u_r_parts),
        ("forearm_right", el_r, f_r_parts),
    ):
        px, py, pz = float(piv[0]), float(piv[1]), float(piv[2])
        scene.add(node_n, [p.translate(-px, -py, -pz) for p in parts_list])
        scene.set_node_transform(node_n, translation=(px, py, pz))

    return np.array([-p_l[0], p_l[1], p_l[2]]), _normalize(np.array([-t_l[0], t_l[1], t_l[2]])), right_arm_parts


def _sturdy_foot(name: str) -> MeshPart:
    """Broad armored dark insect claw-foot tapering cleanly to a pointed claw on Y = 0.0."""
    prof = [(0.000, -0.048), (0.042, -0.030), (0.056, 0.004), (0.048, 0.050), (0.025, 0.088), (0.009, 0.104), (0.000, 0.110)]
    foot = lathe(prof, radial_segs=14, cap_bottom=False, cap_top=False, axis="z", name=name, material="chitin_dark").scale(1.10, 0.76, 1.0)
    foot = foot.deform(lambda p: np.column_stack([p[:, 0], np.maximum(p[:, 1], -0.022), p[:, 2]]))
    return foot.translate(0.0, -float(foot.bounds()[0][1]), 0.0)


def _build_flowing_leg(
    scene: SceneBuilder,
    node_name: str,
    ctrl: Sequence[Vec3],
    foot_yaw: float,
    side: float,
) -> None:
    """One smooth, sturdy, ball-free backwards-knee (`< \\`) commando insect leg pivoted at its planted foot."""
    pts = [np.array([side * abs(p[0]), p[1], p[2]], dtype=np.float64) for p in ctrl]
    p_hip, p_f1, p_knee, p_t1, p_ank, p_ft = pts[0], pts[1], pts[2], pts[3], pts[4], pts[5]
    pre_knee = 0.16 * p_f1 + 0.84 * p_knee
    post_knee = 0.84 * p_knee + 0.16 * p_t1
    pre_ank = 0.16 * p_t1 + 0.84 * p_ank
    lod = get_lod()
    if lod == "lod1":
        fem_pts, fem_rads = [p_hip, p_knee], [(0.064, 0.068), (0.055, 0.060)]
        tib_pts, tib_rads = [p_knee, p_ank, p_ft], [(0.047, 0.051), (0.041, 0.044), (0.043, 0.045)]
    else:
        fem_pts = [p_hip, p_f1, pre_knee, p_knee]
        fem_rads = [(0.064, 0.068), (0.068, 0.074), (0.058, 0.063), (0.055, 0.060)]
        tib_pts = [p_knee, post_knee, p_t1, pre_ank, p_ank, p_ft]
        tib_rads = [(0.047, 0.051), (0.050, 0.054), (0.048, 0.052), (0.043, 0.046), (0.041, 0.044), (0.043, 0.045)]
    fem_tube = curved_tube(
        fem_pts, fem_rads, samples_per_seg=4, radial_segs=16, cap_rings=3,
        name=f"{node_name}_limb", material="chitin_dark",
    ).deform(lambda p: np.column_stack([p[:, 0], np.maximum(p[:, 1], 0.0), p[:, 2]]))
    tib_tube = curved_tube(
        tib_pts, tib_rads, samples_per_seg=4, radial_segs=16, cap_rings=3,
        name=f"{node_name}_shin", material="chitin_dark",
    ).deform(lambda p: np.column_stack([p[:, 0], np.maximum(p[:, 1], 0.0), p[:, 2]]))
    yaw_s = side * foot_yaw
    foot_x = float(pts[-1][0])
    foot_z = float(pts[-1][2] + 0.008)
    pivot = (foot_x + 0.016 * math.sin(yaw_s), 0.0, foot_z + 0.016 * math.cos(yaw_s))
    parts_loc = [fem_tube.translate(-pivot[0], 0.0, -pivot[2]), tib_tube.translate(-pivot[0], 0.0, -pivot[2])]
    if lod != "lod1":
        foot = _sturdy_foot(f"{node_name}_tarsus").rotate_xyz(ry=yaw_s).translate(foot_x, 0.0, foot_z)
        parts_loc.append(foot.translate(-pivot[0], 0.0, -pivot[2]))
    scene.add(node_name, parts_loc, parent="legs")
    scene.set_node_transform(node_name, translation=pivot)


def _build_legs(scene: SceneBuilder) -> None:
    """4 individual digitigrade backwards-knee dark insect legs with organic non-mirrored brawler stance.

    Hip roots start deeply inside `pelvis_core` (`|x| ~ 0.092`) and sit strictly higher than the
    backwards knees so zero daylight gap ever opens during chest-heave & flex knee-bending.
    """
    scene.set_node_transform("legs", translation=(0.0, 0.0, 0.0))
    # Subtle per-leg brawler stance individuality: (outward foot dx, foot stride dz, knee dy, knee dz, dyaw).
    stance = {
        "mid_left":   (+0.010, +0.014, -0.010, -0.010, +0.06),
        "mid_right":  (-0.006, -0.012, +0.006, +0.006, -0.05),
        "rear_left":  (-0.008, -0.014, +0.008, +0.006, -0.04),
        "rear_right": (+0.012, +0.018, -0.010, -0.012, +0.07),
    }
    for side, tag in ((+1.0, "left"), (-1.0, "right")):
        dx, dz, kdy, kdz, dyaw = stance[f"mid_{tag}"]
        _build_flowing_leg(
            scene,
            f"leg_mid_{tag}",
            [
                (0.092, 0.318, +0.018),
                (0.162, 0.308, +0.028 + 0.2 * dz),
                (0.228 + 0.5 * dx, 0.280 + 0.4 * kdy, -0.028 + 0.5 * kdz),
                (0.264 + 0.8 * dx, 0.226 + kdy, -0.078 + kdz + 0.4 * dz),
                (0.248 + 0.9 * dx, 0.118 + 0.4 * kdy, -0.008 + 0.8 * dz),
                (0.232 + dx, 0.032, +0.058 + dz),
            ],
            foot_yaw=0.20 + dyaw,
            side=side,
        )
        dx, dz, kdy, kdz, dyaw = stance[f"rear_{tag}"]
        _build_flowing_leg(
            scene,
            f"leg_rear_{tag}",
            [
                (0.092, 0.298, -0.086),
                (0.158, 0.288, -0.094 + 0.2 * dz),
                (0.226 + 0.5 * dx, 0.264 + 0.4 * kdy, -0.184 + 0.5 * kdz),
                (0.262 + 0.8 * dx, 0.212 + kdy, -0.268 + kdz + 0.4 * dz),
                (0.246 + 0.9 * dx, 0.110 + 0.4 * kdy, -0.184 + 0.8 * dz),
                (0.230 + dx, 0.032, -0.098 + dz),
            ],
            foot_yaw=0.16 + dyaw,
            side=side,
        )


# ---------------------------------------------------------------------------
# Crossed gold bandoliers and utility belt
# ---------------------------------------------------------------------------

def harness_parts(studio=False, low=False, *, front=(5, 25, 31), back=(91, 73, 65)):
    """Build the whole rig in torso space. Studio and compact have different shoulder heights."""
    parts = []

    def add(part, finish):
        if finish in ("webbing", "pouch", "flap"):
            part.material = "gear_gold"
            if not studio:
                part.colors[:] = {
                    "webbing": (0.92, 0.65, 0.22),
                    "pouch": (0.48, 0.19, 0.23),
                    "flap": (0.76, 0.34, 0.38),
                }[finish]
        if finish == "webbing":
            # Darken the two outermost vertices of each swept cross section.
            stride = 4 if low else 10
            start = 0 if part.name == "waist_belt" else 1
            stop = len(part.colors) - start
            part.colors[start:stop:stride // 2] *= (0.34, 0.19, 0.10)
        parts.append((part, finish))

    def box(name, finish, size, frame, offset=(0, 0, 0)):
        metal = finish == "brushed_brass"
        bevel = 0 if low or min(size) < 0.012 else min(0.012, min(size) * 0.3)
        part = rounded_box(
            *size, bevel=bevel, segs=1, name=name, material="gear_gold_metal" if metal else "prop_brown"
        )
        if low and not studio and name.startswith(("pouch_flap_", "pouch_stud_")):
            # Only the outward face of the trim is needed on the low-poly bag.
            part = MeshPart(name, part.material, part.positions[:4], part.normals[:4],
                            part.indices[:6], uvs=part.uvs[:4])
        # Shade the turned leather edges in the bag's own frame.
        if finish in ("pouch", "flap"):
            shade = 0.48 + 0.52 * np.maximum(part.normals[:, 2], 0)
            if finish == "pouch":
                shade *= np.where(part.positions[:, 1] > 0, 0.65, 1)
        elif finish == "saddle_stitch" and not studio:
            part.colors[:] = (0.30, 0.15, 0.08)
        part = part.translate(*offset).transform(frame)
        add(part, finish)
        if finish in ("pouch", "flap"):
            part.colors *= shade[:, None]

    def pouch(label, seat, normal, uphill):
        out = _normalize(np.array(normal, dtype=float))
        across = _normalize(np.cross(uphill, out))
        frame = _frame(seat, across, np.cross(out, across), out)
        if studio and label.startswith("front"):
            frame[:3, :3] *= [0.77, 0.78, 0.62]
        else:
            frame[:3, :3] *= [0.95, 1.03 if studio else 0.94, 0.84]
        if studio:
            # Stack the leather, thread, tab and stud against the preceding
            # outer face. Keep the contact solver's translations rigid.
            box("tactical_pouch_" + label, "pouch", (0.136, 0.124, 0.060), frame, (0, 0, 0.021))
            box("pouch_flap_" + label, "flap", (0.140, 0.069, 0.026), frame, (0, 0.030, 0.0643))
            box("pouch_seam_" + label, "saddle_stitch", (0.114, 0.005, 0.005), frame, (0, 0.005, 0.0801))
            box("pouch_tab_" + label, "leather_goggle", (0.036, 0.065, 0.012), frame, (0, -0.013, 0.089))
            box("pouch_stud_" + label, "brushed_brass", (0.035, 0.029, 0.012), frame, (0, -0.024, 0.1013))
            return
        box("tactical_pouch_" + label, "pouch", (0.136, 0.124, 0.074), frame, (0, 0, 0.028))
        flat = low
        box("pouch_flap_" + label, "flap", (0.140, 0.069, 0.032), frame, (0, 0.030, 0.050 if flat else 0.064))
        if not low:
            box("pouch_seam_" + label, "saddle_stitch", (0.114, 0.005, 0.005), frame, (0, 0.005, 0.080))
            box("pouch_tab_" + label, "leather_goggle", (0.036, 0.065, 0.012), frame, (0, -0.013, 0.083))
        box(
            "pouch_stud_" + label,
            "brushed_brass",
            (0.035, 0.029, 0.012),
            frame,
            (0, -0.024, 0.061 if flat else 0.093),
        )

    # Each half-loop goes from one hip over the opposite shoulder to the same hip.
    if studio:
        # Lift the spans off the chest and back, turning only at the shoulder and hip.
        controls = np.array([
            [-0.213, 0.463, 0.275],
            [-0.136, 0.510, 0.303],
            [0, 0.574, 0.303],
            [0.267, 0.631, 0.246],
            [0.381, 0.887, 0.145],
            [0.310, 0.945, 0.031],
            [0.245, 0.898, -0.202],
            [0.149, 0.772, -0.329],
            [0, 0.633, -0.356],
            [-0.149, 0.515, -0.358],
            [-0.219, 0.462, -0.339],
        ])
    else:
        controls = np.array([
            [-0.213, 0.463, 0.204],
            [-0.136, 0.520, 0.278],
            [0, 0.634, 0.326],
            [0.221, 0.811, 0.253],
            [0.326, 0.916, 0.124],
            [0.279, 0.942, -0.042],
            [0.227, 0.866, -0.257],
            [0.139, 0.757, -0.355],
            [0, 0.632, -0.383],
            [-0.149, 0.517, -0.338],
            [-0.219, 0.462, -0.254],
        ])
    for side in range(2):
        sign = 1 - 2 * side
        pts = catmull_rom_spline(controls * [sign, 1, 1], samples_per_seg=2 if low else 5)
        # Leave the arch bare at its original width. The 0.133-wide flaps
        # need a border on both sides, including on the turns near the hips.
        station = np.arange(len(pts)) * (5 if low else 2)
        widths = np.interp(station, [35, 42, 55, 60], [0.086, 0.061, 0.061, 0.086])
        lining = None
        if studio:
            widths *= np.interp(station, [0, 16, 24, 33, 40], [0.82, 0.71, 0.71, 0.83, 1])
            # Follow the rounded back with the inside face. Keep the outside
            # on the original clasp seats and taper out before the waist.
            rear = np.interp(station, [58, 64, 70, 78, 83, 88], [0, 0.045, 0.061, 0.063, 0.036, 0])
            lining = np.column_stack((0 * rear, -rear * np.clip((76 - station) / 14, 0, 1), rear))
            if low:
                # Guide the single inward vertex between the deltoid and
                # spine, then around the flank below the rear bags.
                lining[station == 50] += [-sign * 0.045, -0.028, 0]
                lining[station == 55, 1] -= 0.023
                lining[(station >= 75) & (station <= 85)] += [sign * 0.055, -0.020, 0]
                lining[(station >= 80) & (station <= 85), 2] += 0.014
        elif not low:
            # Narrow the rear tip where it turns into the waist during Idle.
            widths[-2:] = 0.061
        if low and not studio:
            # Keep the midpoints around the shoulder where straight chords cut the shell.
            keep = np.r_[0:4:2, 4:15, 16:len(pts):2]
            pts, widths = pts[keep], widths[keep]
            station = station[keep]
        # Ease only the bare span down onto the deltoid and dorsal shell.
        # Leave the pouch frames on the original curve, including the rear seat.
        arch = np.interp(station, [32, 40, 46, 52, 59, 65], [0, 0.82, 1, 1, 0.64, 0])
        pts[:, 1] -= arch * (0.071 if studio else 0.074)
        pts[:, 2] += arch * np.interp(station, [48, 60], [0, 0.036])
        normals = pts - [0, 0.61, -0.026]
        normals[:, 1] = np.maximum(0, normals[:, 1]) * 1.5
        normals[:, 0] *= 0.58
        normals /= np.linalg.norm(normals, axis=1)[:, None]
        # Across the crown the strap faces up, rolling toward the spine
        # only as the shell falls away behind the arm.
        roll = np.interp(station, [36, 44, 52, 62], [0.35, 0, 0.05, 0.38])
        surface = np.column_stack((sign * roll, np.ones_like(roll), np.zeros_like(roll)))
        normals += arch[:, None] * (surface - normals)
        if studio and side:
            # Bridge the lower sash at both crossovers. Keep the padded
            # lining away from the crossing on the back.
            lining *= np.clip((74 - station[:, None]) / 8, 0, 1)
            pts[:, 2] += np.interp(station, [0, 10, 20, 27, 32, 65, 74, 82, 98],
                                   [0.006, 0.053, 0.059, 0.064, 0, 0, -0.064, -0.068, 0])
        elif side:
            pts += 0.038 * np.exp(-((pts[:, :1] / 0.125) ** 2)) * normals
        add(
            _sculpted_ribbon_mesh(
                pts,
                normals,
                widths,
                np.full(len(pts), 0.019),
                lining=lining,
                profile_segs=4 if low else 10,
                name=f"bandolier_strap_{side}",
                material="prop_brown",
            ),
            "webbing",
        )
        # Follow the pitch of each strap. Sample the same curve at both LODs
        # so the clasps stay put when the ribbon switches tessellation.
        curve = catmull_rom_spline(controls * [sign, 1, 1], samples_per_seg=10)
        for run, indices in (("front", front), ("back", back)):
            for slot, i in enumerate(indices):
                seat = curve[i].copy()
                if studio and run == "front":
                    seat[0] += sign * (-0.023, -0.013, -0.024)[slot]
                    seat[1] += (-0.014, 0.015, -0.018)[slot]
                out = (seat - [0, 0.61, -0.026]) * [0.58, 1.5, 1]
                if studio:
                    out[1] = np.clip(out[1], -0.025, 0.12)
                uphill = curve[i + 1] - curve[i - 1]
                if run == "back":
                    uphill = -uphill
                # Use the ribbon surface normal perpendicular to the path.
                tangent = _normalize(uphill)
                out -= np.dot(out, tangent) * tangent
                pouch(f"{run}_{side}_{slot}", seat, out, uphill)

    angle = np.linspace(0, 2 * np.pi, 16 if low else 48, endpoint=False)
    rx, rz = (0.374, 0.292) if studio else (0.342, 0.325)
    waist = 0.46 if studio else 0.453
    belt = np.column_stack((rx * np.sin(angle), np.full(len(angle), waist), rz * np.cos(angle) - 0.026))
    add(
        _sculpted_ribbon_mesh(
            belt,
            belt - [0, waist, -0.026],
            np.full(len(angle), 0.049 if studio else 0.057),
            np.full(len(angle), 0.018),
            closed=True,
            profile_segs=4 if low else 10,
            name="waist_belt",
            material="prop_brown",
        ),
        "webbing",
    )
    for label, pos, sign in (("front", [0, waist, rz - 0.006], 1), ("back", [0, 0.598, -0.378], -1)):
        if studio:
            pos[2] = 0.401 if sign > 0 else -0.466
        frame = _frame(pos, np.array([sign, 0, 0]), np.array([0, 1, 0]), np.array([0, 0, sign]))
        if sign < 0:
            frame[:3, :3] *= 0.57
        box("buckle_frame_" + label, "brushed_brass", (0.166, 0.123, 0.034), frame)
        box("buckle_recess_" + label, "leather_goggle", (0.118, 0.078, 0.017), frame, (0, 0, 0.0258 if studio else 0.017))
        box("buckle_boss_" + label, "brushed_brass", (0.076, 0.024, 0.014), frame, (0.027, 0, 0.0416 if studio else 0.028))
    return parts


# ---------------------------------------------------------------------------
# Signature hot-magenta Rambo cloth strip tied around the RIGHT (-X) arm
# ---------------------------------------------------------------------------

def _build_right_bicep_cloth(
    scene: SceneBuilder,
    center: np.ndarray,
    tangent: np.ndarray,
    right_arm_parts: Sequence[MeshPart],
) -> None:
    """Hot-magenta (`bomb_charge`) cloth band conformed snugly 360 deg around the RIGHT (-X) arm
    with a real cinched outer knot and two crisp fluttering V-angled tails (matching `acst` sprites).
    """
    cloth_mat = "bomb_charge"  # vivid hot magenta/fuchsia matching original ants.chd palette #98
    # Slight authentic Rambo wrap slant (higher on outer-rear, dipping slightly across front inner bicep).
    t = _normalize(tangent + np.array([0.14, 0.0, 0.18]))
    out_x = _normalize(np.array([-1.0, 0.0, -0.18]) - np.dot(np.array([-1.0, 0.0, -0.18]), t) * t)
    fwd = _normalize(np.cross(t, out_x))
    out_x = _normalize(np.cross(fwd, t))

    lod = get_lod()
    n_ring = 26 if lod != "lod1" else 10
    p_segs = 8 if lod != "lod1" else 4
    angs = np.linspace(0.0, 2.0 * math.pi, n_ring, endpoint=False)
    band_out = np.array([math.cos(a) * out_x + math.sin(a) * fwd for a in angs])
    # Exact ray-triangle radial cast across top/mid/bottom ribbon edges so even coarse lod1 bicep triangles never clip.
    tri_list = [p.positions.astype(np.float64)[p.indices.reshape(-1, 3)] for p in right_arm_parts]
    all_tris = np.vstack(tri_list)
    v0, e1, e2 = all_tris[:, 0], all_tris[:, 1] - all_tris[:, 0], all_tris[:, 2] - all_tris[:, 0]
    radii = np.full(n_ring, 0.118, dtype=np.float64)
    for i, d in enumerate(band_out):
        h_v = np.cross(d[None, :], e2)
        det = np.einsum("ij,ij->i", e1, h_v)
        ok = np.abs(det) > 1e-10
        inv_d = np.where(ok, 1.0 / np.where(ok, det, 1.0), 0.0)
        best_r = 0.118
        for s_ax in (-0.036, 0.0, +0.036):
            org = center + s_ax * t
            tv = org[None, :] - v0
            u = inv_d * np.einsum("ij,ij->i", tv, h_v)
            qv = np.cross(tv, e1)
            v = inv_d * (qv @ d)
            hit_t = inv_d * np.einsum("ij,ij->i", e2, qv)
            hit = ok & (u >= -1e-5) & (v >= -1e-5) & (u + v <= 1.0 + 1e-5) & (hit_t > 0.02) & (hit_t < 0.25)
            if np.any(hit):
                best_r = max(best_r, float(np.max(hit_t[hit])))
        radii[i] = best_r
    for _ in range(2):
        smooth_r = 0.25 * np.roll(radii, 1) + 0.50 * radii + 0.25 * np.roll(radii, -1)
        radii = np.maximum(radii, smooth_r)
    band_ht = 0.0075
    # Account for inner ribbon half-thickness plus exact polygonal chord sag (`1 / cos(pi / n_ring)`).
    chord_scale = 1.0 / math.cos(math.pi / n_ring)
    band_r = radii * chord_scale + band_ht + (0.020 if lod == "lod1" else 0.004)

    # Main snug flat cloth wrap + subtle taut overlapping wrap-lap cinching cleanly into the knot.
    band_pts = center[None, :] + band_r[:, None] * band_out
    band_w = 0.031 - 0.008 * np.exp(-(((angs + math.pi) % (2.0 * math.pi) - math.pi) / 0.48) ** 2)
    scene.add(
        "gear_bow",
        _sculpted_ribbon_mesh(band_pts, band_out, band_w, np.full(n_ring, band_ht), closed=True, profile_segs=p_segs, name="bicep_cloth_band", material=cloth_mat),
    )
    if lod != "lod1":
        lap_shift = (0.011 * np.sin(angs))[:, None] * t[None, :]
        lap_pts = center[None, :] + (band_r + 0.003)[:, None] * band_out + lap_shift
        scene.add(
            "gear_bow",
            _sculpted_ribbon_mesh(lap_pts, band_out, np.full(n_ring, 0.015), np.full(n_ring, 0.006), closed=True, profile_segs=8, name="bicep_cloth_lap", material=cloth_mat),
        )

    knot_dir = _normalize(0.56 * out_x - 0.83 * fwd)
    knot_idx = int(np.argmax(band_out @ knot_dir))
    # Anchor tails flush into the bicep band on lod1 where `knot_core` is omitted so tails never float detached.
    knot = band_pts[knot_idx] + (0.002 if lod == "lod1" else 0.018) * knot_dir
    up_v = _normalize(-t)
    back_dir = _normalize(-fwd)
    if lod != "lod1":
        knot_core = (
            superellipsoid(0.030, 0.026, 0.024, e1=0.68, e2=0.72, u_segs=14, v_segs=10, name="cloth_knot_core", material=cloth_mat)
            .rotate_xyz(rx=0.22, ry=0.85, rz=0.18)
            .translate(knot)
        )
        scene.add("gear_bow", knot_core)
        cinch = (
            torus_arc(0.023, 0.009, u_segs=16, v_segs=8, plane="xy", name="cloth_knot_cinch", material=cloth_mat)
            .rotate_xyz(rx=0.35, ry=1.42, rz=-0.25)
            .translate(knot - 0.004 * knot_dir)
        )
        scene.add("gear_bow", cinch)

    # Two crisp, bold, fluttering V-angled flat cloth tails streaming back toward his back & slightly out (-X).
    upper_ctrl = [
        knot - 0.005 * knot_dir,
        knot + 0.028 * out_x + 0.052 * back_dir + 0.044 * up_v,
        knot + 0.058 * out_x + 0.102 * back_dir + 0.084 * up_v,
        knot + 0.082 * out_x + 0.138 * back_dir + 0.108 * up_v,
    ]
    lower_ctrl = [
        knot - 0.005 * knot_dir,
        knot + 0.034 * out_x + 0.058 * back_dir - 0.006 * up_v,
        knot + 0.070 * out_x + 0.118 * back_dir - 0.016 * up_v,
        knot + 0.096 * out_x + 0.158 * back_dir - 0.022 * up_v,
    ]
    tail_s = 4 if lod != "lod1" else 1
    for tag, ctrl, widths, face_vec in (
        ("upper_tail", upper_ctrl, [0.013, 0.028, 0.032, 0.009], _normalize(0.82 * out_x + 0.44 * fwd + 0.36 * up_v)),
        ("lower_tail", lower_ctrl, [0.013, 0.027, 0.031, 0.009], _normalize(0.76 * out_x + 0.36 * fwd + 0.54 * up_v)),
    ):
        if lod == "lod1":
            mid = 0.5 * (ctrl[0] + ctrl[3])
            scene.add("gear_bow", rounded_box(0.04, 0.05, 0.14, bevel=0.0, name=f"cloth_{tag}", material=cloth_mat).translate(*mid))
            continue
        pts = catmull_rom_spline(ctrl, samples_per_seg=tail_s, closed=False)
        n_t = len(pts)
        w_arr = np.interp(np.linspace(0.0, 1.0, n_t), np.linspace(0.0, 1.0, len(widths)), widths)
        th_arr = np.interp(np.linspace(0.0, 1.0, n_t), [0.0, 0.75, 1.0], [0.010, 0.009, 0.005])
        scene.add(
            "gear_bow",
            _sculpted_ribbon_mesh(pts, np.repeat(face_vec[None, :], n_t, axis=0), w_arr, th_arr, closed=False, profile_segs=p_segs, name=f"cloth_{tag}", material=cloth_mat),
        )


def _quat_shortest_arc(a: np.ndarray, b: np.ndarray) -> Tuple[float, float, float, float]:
    au, bu = _normalize(a), _normalize(b)
    ang = math.acos(max(-1.0, min(1.0, float(np.dot(au, bu)))))
    return quat_from_axis_angle(tuple(np.cross(au, bu)), ang)


def _quat_rot_mat(q: Tuple[float, float, float, float]) -> np.ndarray:
    x, y, z, w = q
    return np.array([
        [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w)],
        [2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)],
        [2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y)],
    ], dtype=np.float64)


def _add_combat_idle_animation(scene: SceneBuilder) -> None:
    """Authentic `acst301` 7.82s energetic arm-bounce forward heave + right-arm flex with left hand on hip!"""
    q_id = (0.0, 0.0, 0.0, 1.0)
    sh_l = np.array(ARM_PTS_LEFT[0], dtype=np.float64)
    el_l = np.array(ARM_PTS_LEFT[2], dtype=np.float64)
    fi_l = np.array(ARM_PTS_LEFT[4], dtype=np.float64)
    sh_r = np.array([-ARM_PTS_LEFT[0][0], ARM_PTS_LEFT[0][1], ARM_PTS_LEFT[0][2]])
    el_r = np.array([-ARM_PTS_LEFT[2][0], ARM_PTS_LEFT[2][1], ARM_PTS_LEFT[2][2]])
    fi_r = np.array([-ARM_PTS_LEFT[4][0], ARM_PTS_LEFT[4][1], ARM_PTS_LEFT[4][2]])
    # Bold high-and-out right-arm-up victory flex (`+0.34 Y` shoulder lift!) + tight double-pump curl.
    q_sh_ext = _quat_shortest_arc(el_r - sh_r, np.array([-0.92, 0.34, 0.16]))
    r_sh = _quat_rot_mat(q_sh_ext)
    q_el_ext = _quat_shortest_arc(fi_r - el_r, r_sh.T @ np.array([-0.94, 0.24, 0.14]))
    z_loc = tuple(r_sh.T @ np.array([0.0, 0.0, 1.0]))
    q_el_mid = quat_mul(quat_from_axis_angle(z_loc, -1.04), q_el_ext)
    q_el_flex = quat_mul(quat_from_axis_angle(z_loc, -1.98), q_el_ext)
    q_el_hi = quat_mul(quat_from_axis_angle(z_loc, -2.18), q_el_ext)

    # Cocky left hand-on-hip bodybuilder pose (`#306`): elbow flares out akimbo, fist plants on left hip!
    q_lsh_hip = _quat_shortest_arc(el_l - sh_l, np.array([0.64, -0.76, -0.08]))
    r_lsh = _quat_rot_mat(q_lsh_hip)
    el_l_hip = sh_l + r_lsh @ (el_l - sh_l)
    q_lel_hip = _quat_shortest_arc(fi_l - el_l, r_lsh.T @ (np.array([0.285, 0.365, 0.035]) - el_l_hip))
    q_lsh_mid = _quat_shortest_arc(el_l - sh_l, np.array([0.58, -0.80, 0.10]))
    r_lmid = _quat_rot_mat(q_lsh_mid)
    q_lel_mid = _quat_shortest_arc(fi_l - el_l, r_lmid.T @ (np.array([0.34, 0.28, 0.15]) - (sh_l + r_lmid @ (el_l - sh_l))))

    rows = []
    # 5 energetic rhythmic boxer arm-bounce & forward-leaning chest heaves across [0.00, 5.90] (1.18s each)
    for b in range(5):
        t0 = b * 1.18
        rows.append((t0, 0.000, 0.000, q_id, q_id, q_id, q_id, q_id, 0.00))
        rows.append((
            t0 + 0.26, -0.020, +0.072,
            quat_from_euler_xyz(rx=-0.055),
            quat_from_euler_xyz(rx=-0.10, rz=0.14),
            quat_from_euler_xyz(rz=-0.12),
            quat_from_euler_xyz(rx=-0.10, rz=-0.14),
            quat_from_euler_xyz(rz=+0.12),
            +0.05,
        ))
        rows.append((
            t0 + 0.60, +0.056, +0.032,
            quat_from_euler_xyz(rx=-0.025),
            quat_from_euler_xyz(rx=-0.16, rz=0.23),
            quat_from_euler_xyz(rz=+0.10),
            quat_from_euler_xyz(rx=-0.16, rz=-0.23),
            quat_from_euler_xyz(rz=-0.10),
            -0.08,
        ))
        rows.append((
            t0 + 0.92, -0.010, +0.048,
            quat_from_euler_xyz(rx=-0.035),
            quat_from_euler_xyz(rx=-0.06, rz=0.08),
            quat_from_euler_xyz(rz=-0.06),
            quat_from_euler_xyz(rx=-0.06, rz=-0.08),
            quat_from_euler_xyz(rz=+0.06),
            +0.03,
        ))
    # Emote: plant left hand cockily on hip, whip right arm high up in double-pump flex, turn head to admire bicep!
    rows.extend([
        (5.90, 0.000, 0.000, q_id, q_id, q_id, q_id, q_id, 0.00),
        (6.06, +0.038, +0.056, quat_from_euler_xyz(rx=-0.04, ry=-0.26, rz=0.04), q_lsh_mid, q_lel_mid, q_sh_ext, q_el_ext, -0.05),
        (6.16, +0.054, +0.064, quat_from_euler_xyz(rx=-0.05, ry=-0.42, rz=0.08), q_lsh_hip, q_lel_hip, q_sh_ext, q_el_mid, -0.07),
        (6.28, +0.066, +0.070, quat_from_euler_xyz(rx=-0.06, ry=-0.52, rz=0.10), q_lsh_hip, q_lel_hip, q_sh_ext, q_el_flex, -0.09),
        (6.48, +0.074, +0.082, quat_from_euler_xyz(rx=-0.07, ry=-0.56, rz=0.11), q_lsh_hip, q_lel_hip, q_sh_ext, q_el_hi, -0.11),
        (6.70, +0.060, +0.064, quat_from_euler_xyz(rx=-0.05, ry=-0.50, rz=0.09), q_lsh_hip, q_lel_hip, q_sh_ext, q_el_flex, -0.08),
        (6.92, +0.074, +0.082, quat_from_euler_xyz(rx=-0.07, ry=-0.56, rz=0.11), q_lsh_hip, q_lel_hip, q_sh_ext, q_el_hi, -0.11),
        (7.16, +0.058, +0.058, quat_from_euler_xyz(rx=-0.05, ry=-0.46, rz=0.08), q_lsh_hip, q_lel_hip, q_sh_ext, q_el_flex, -0.07),
        (7.34, +0.028, +0.032, quat_from_euler_xyz(rx=-0.02, ry=-0.20, rz=0.03), q_lsh_mid, q_lel_mid, q_sh_ext, q_el_mid, -0.04),
        (7.54, +0.008, +0.012, q_id, q_id, q_id, quat_from_euler_xyz(rz=-0.22), q_id, -0.02),
        (7.82, 0.000, 0.000, q_id, q_id, q_id, q_id, q_id, 0.00),
    ])
    times = [round(r[0], 4) for r in rows]
    bx, by, bz = scene.get_node_transform("upper_body").translation
    ub_r0 = scene.get_node_transform("upper_body").rotation
    hd_r0 = scene.get_node_transform("head_group").rotation
    scene.add_animation("Idle", [
        AnimationChannel("upper_body", "translation", list(times), [(bx, by + r[1], bz) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), [quat_mul(ub_r0, quat_from_euler_xyz(rx=r[2])) for r in rows]),
        AnimationChannel("head_group", "rotation", list(times), [quat_mul(hd_r0, r[3]) for r in rows]),
        AnimationChannel("arm_left", "rotation", list(times), [r[4] for r in rows]),
        AnimationChannel("forearm_left", "rotation", list(times), [r[5] for r in rows]),
        AnimationChannel("arm_right", "rotation", list(times), [r[6] for r in rows]),
        AnimationChannel("forearm_right", "rotation", list(times), [r[7] for r in rows]),
        AnimationChannel("gaster_group", "rotation", list(times), [quat_from_euler_xyz(rx=r[8]) for r in rows]),
    ], replace=True)


def _add_combat_attack_animation(scene: SceneBuilder) -> None:
    """Authentic `acat` 0.54s (6-frame [80,100,60,80,100,120]ms) asymmetric sweeping brawler arm slap."""
    q_id = (0.0, 0.0, 0.0, 1.0)
    sh_l = np.array(ARM_PTS_LEFT[0], dtype=np.float64)
    el_l = np.array(ARM_PTS_LEFT[2], dtype=np.float64)
    fi_l = np.array(ARM_PTS_LEFT[4], dtype=np.float64)
    sh_r = np.array([-ARM_PTS_LEFT[0][0], ARM_PTS_LEFT[0][1], ARM_PTS_LEFT[0][2]])
    el_r = np.array([-ARM_PTS_LEFT[2][0], ARM_PTS_LEFT[2][1], ARM_PTS_LEFT[2][2]])
    fi_r = np.array([-ARM_PTS_LEFT[4][0], ARM_PTS_LEFT[4][1], ARM_PTS_LEFT[4][2]])

    def _aim_arm(
        sh: np.ndarray,
        el: np.ndarray,
        fi: np.ndarray,
        u_dir: Tuple[float, float, float],
        f_dir: Tuple[float, float, float],
    ) -> Tuple[Tuple[float, float, float, float], Tuple[float, float, float, float]]:
        q_sh = _quat_shortest_arc(el - sh, np.asarray(u_dir, dtype=np.float64))
        r_sh = _quat_rot_mat(q_sh)
        q_el = _quat_shortest_arc(fi - el, r_sh.T @ np.asarray(f_dir, dtype=np.float64))
        return q_sh, q_el

    def _align_quats(qs: List[Tuple[float, float, float, float]]) -> List[Tuple[float, float, float, float]]:
        out = [qs[0]]
        for q in qs[1:]:
            if sum(a * b for a, b in zip(out[-1], q)) < 0.0:
                q = (-q[0], -q[1], -q[2], -q[3])
            out.append(q)
        return out

    # f1-f2: Massive left arm (+X, viewer-right in 301 S) sweeps hard across chest/belly toward viewer-left (-X)
    # while right arm (-X, magenta bow) braces back/down as counterweight (`acat301` f1-f2).
    lsh_f1, lel_f1 = _aim_arm(sh_l, el_l, fi_l, (0.00, -0.48, 0.88), (-0.78, -0.24, 0.58))
    rsh_f1, rel_f1 = _aim_arm(sh_r, el_r, fi_r, (-0.70, -0.48, -0.53), (-0.64, -0.58, -0.50))
    lsh_f2, lel_f2 = _aim_arm(sh_l, el_l, fi_l, (-0.08, -0.50, 0.86), (-0.82, -0.32, 0.48))
    rsh_f2, rel_f2 = _aim_arm(sh_r, el_r, fi_r, (-0.76, -0.40, -0.51), (-0.70, -0.50, -0.51))
    # Mid-slap strike pass (`0.21s`): sweeping arm whips straight forward (+Z) across target, never cutting torso!
    lsh_mid, lel_mid = _aim_arm(sh_l, el_l, fi_l, (0.38, -0.06, 0.92), (0.32, -0.04, 0.95))
    rsh_mid, rel_mid = _aim_arm(sh_r, el_r, fi_r, (-0.86, -0.04, -0.51), (-0.82, -0.26, -0.51))
    # f3-f4: WHAM! Explosive counter-twist whipping slapping arm WIDE & HIGH out to viewer-right (`acat301`/`901` f3-f4).
    lsh_f3, lel_f3 = _aim_arm(sh_l, el_l, fi_l, (0.86, 0.28, 0.43), (0.92, 0.20, 0.34))
    rsh_f3, rel_f3 = _aim_arm(sh_r, el_r, fi_r, (-0.88, 0.14, -0.45), (-0.84, -0.22, -0.50))
    lsh_f4, lel_f4 = _aim_arm(sh_l, el_l, fi_l, (0.90, 0.44, -0.06), (0.92, 0.38, -0.10))
    rsh_f4, rel_f4 = _aim_arm(sh_r, el_r, fi_r, (-0.68, -0.60, -0.42), (-0.42, -0.82, 0.38))
    # f5: Asymmetric wide follow-through stretching far right while counterweight arm tucks back (`acat301` f5).
    lsh_f5, lel_f5 = _aim_arm(sh_l, el_l, fi_l, (0.94, 0.16, 0.30), (0.92, -0.08, 0.38))
    rsh_f5, rel_f5 = _aim_arm(sh_r, el_r, fi_r, (-0.54, -0.78, 0.31), (-0.34, -0.72, 0.60))

    # (t, dy, dz, ub_rx, ub_ry, head_q, lsh_q, lel_q, rsh_q, rel_q, gaster_rx)
    rows = [
        (0.00, 0.000, 0.000, 0.00, 0.00, q_id, q_id, q_id, q_id, q_id, 0.00),
        (0.08, -0.022, 0.018, 0.24, -0.32, quat_from_euler_xyz(rx=-0.14, ry=0.24), lsh_f1, lel_f1, rsh_f1, rel_f1, -0.10),
        (0.18, -0.032, 0.024, 0.30, -0.40, quat_from_euler_xyz(rx=-0.18, ry=0.30), lsh_f2, lel_f2, rsh_f2, rel_f2, -0.14),
        (0.21, 0.004, 0.064, 0.16, 0.00, quat_from_euler_xyz(rx=-0.14, ry=0.00), lsh_mid, lel_mid, rsh_mid, rel_mid, 0.06),
        (0.24, 0.024, 0.082, 0.08, 0.30, quat_from_euler_xyz(rx=-0.12, ry=-0.22), lsh_f3, lel_f3, rsh_f3, rel_f3, 0.18),
        (0.32, 0.032, 0.068, 0.00, 0.38, quat_from_euler_xyz(rx=-0.14, ry=-0.28), lsh_f4, lel_f4, rsh_f4, rel_f4, 0.20),
        (0.42, 0.012, 0.030, 0.06, 0.22, quat_from_euler_xyz(rx=-0.06, ry=-0.14), lsh_f5, lel_f5, rsh_f5, rel_f5, 0.10),
        (0.54, 0.000, 0.000, 0.00, 0.00, q_id, q_id, q_id, q_id, q_id, 0.00),
    ]
    times = [round(r[0], 4) for r in rows]
    bx, by, bz = scene.get_node_transform("upper_body").translation
    ub_r0 = scene.get_node_transform("upper_body").rotation
    hd_r0 = scene.get_node_transform("head_group").rotation
    scene.add_animation("Attack", [
        AnimationChannel("upper_body", "translation", list(times), [(bx, by + r[1], bz + r[2]) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats([quat_mul(ub_r0, quat_from_euler_xyz(rx=r[3], ry=r[4])) for r in rows])),
        AnimationChannel("head_group", "rotation", list(times), _align_quats([quat_mul(hd_r0, r[5]) for r in rows])),
        AnimationChannel("arm_left", "rotation", list(times), _align_quats([r[6] for r in rows])),
        AnimationChannel("forearm_left", "rotation", list(times), _align_quats([r[7] for r in rows])),
        AnimationChannel("arm_right", "rotation", list(times), _align_quats([r[8] for r in rows])),
        AnimationChannel("forearm_right", "rotation", list(times), _align_quats([r[9] for r in rows])),
        AnimationChannel("gaster_group", "rotation", list(times), _align_quats([quat_from_euler_xyz(rx=r[10]) for r in rows])),
    ], replace=True)


def build_combat(blink: float = 0.0, *, lod: Optional[str] = None) -> SceneBuilder:
    """Build the low, wide, rounded hunched armored Combat Ant (`blink` in [0, 1])."""
    if lod is not None:
        with lod_profile(lod):
            return build_combat(blink=blink)
    scene = SceneBuilder(name="ant_combat")
    _build_torso(scene)
    _build_head(scene, blink)
    cloth_ctr, cloth_tan, right_arm_parts = _build_arms(scene)
    _build_legs(scene)
    scene.add("gear_bandolier", [p for p, _ in harness_parts(low=get_lod() == "lod1")])
    _build_right_bicep_cloth(scene, cloth_ctr, cloth_tan, right_arm_parts)

    # Assemble clean hierarchical rig matching `base_ant.py` while keeping `legs` rooted on Y = 0.0!
    neck_pivot = (0.0, 0.768, 0.104)
    scene.set_node_transform("upper_body", translation=(0.0, 0.460, -0.025))
    scene.attach_world_node("body", "upper_body")
    scene.attach_world_node("gear_bandolier", "upper_body")

    scene.set_node_transform("gaster_group", translation=(0.0, 0.255, -0.155))
    scene.attach_world_node("gaster_group", "upper_body")
    scene.attach_world_node("gaster", "gaster_group")

    scene.set_node_transform("head_group", translation=neck_pivot)
    scene.attach_world_node("head_group", "upper_body")
    for hc_name in ("head", "mandibles", "eyes", "eyelid_left", "eyelid_right"):
        scene.attach_world_node(hc_name, "head_group")
    scene.set_node_transform("antennae", translation=neck_pivot)
    scene.attach_world_node("antennae", "head_group")
    scene.attach_world_node("antenna_left", "antennae")
    scene.attach_world_node("antenna_right", "antennae")

    scene.set_node_transform("arms", translation=(0.0, 0.0, 0.0))
    scene.attach_world_node("arms", "upper_body")
    scene.attach_world_node("arm_left", "arms")
    scene.attach_world_node("forearm_left", "arm_left")
    scene.attach_world_node("arm_right", "arms")
    scene.attach_world_node("gear_bow", "arm_right")
    scene.attach_world_node("forearm_right", "arm_right")

    # Subtle tough-guy Rambo swagger attitude + 16 deg chin-up glare from lowered linebacker stance!
    ub_xf = scene.get_node_transform("upper_body")
    scene.set_node_transform("upper_body", translation=ub_xf.translation, rotation=quat_from_euler_xyz(ry=0.042, rz=-0.024))
    hd_xf = scene.get_node_transform("head_group")
    scene.set_node_transform("head_group", translation=(hd_xf.translation[0], hd_xf.translation[1] + .228, hd_xf.translation[2] + .125), rotation=quat_from_euler_xyz(rx=-math.radians(16.0), ry=-0.058, rz=0.054))

    # Move the shoulder roots and their entire animated chains out together.
    for side, sign in (("left", 1), ("right", -1)):
        arm = "arm_" + side
        t = np.array(scene.get_node_transform(arm).translation)
        scene.set_node_transform(arm, translation=tuple(t + [sign * .204, .016, .034]))
    scene.ground_to_y(0.0)
    _add_combat_idle_animation(scene)
    _add_combat_attack_animation(scene)
    # Uniformly scale Combat Ant to 0.86x (geometry, node pivots, and Idle/Attack heave translations)
    # so the shoulder-sunk commando keeps >= 1.05 height alongside Worker while preserving every sculpt detail.
    scene.scale_all(0.86)
    scene.ground_to_y(0.0)
    # Sync all 4 individual grounded legs to Combat's final 0.86x Idle & Attack clips!
    sync_leg_flex_to_clip(scene, "Idle")
    sync_leg_flex_to_clip(scene, "Attack", swivel=0.0)
    add_combat_hit(scene)
    add_weather_gear(scene, "combat")
    # Match Worker at runtime after the 0.945 vs 1.015 class multipliers.
    # Resize after gait fitting so joints and all clip translations stay in sync.
    scene.scale_all(0.88)
    return scene


def build_ant(blink: float = 0.0, *, lod: Optional[str] = None) -> SceneBuilder:
    """Canonical module entrypoint for `build_all.py`."""
    return build_combat(blink=blink, lod=lod)


__all__ = ["build_ant", "build_combat"]
