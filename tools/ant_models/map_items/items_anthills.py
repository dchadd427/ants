"""Canonical 1998-aligned 3D sculptors and shared helpers for all 4 team anthills.

Coordinate contract (locked to 53-deg oblique Game Camera, kLift = 0.7535541):
- Origin `(0, 0, 0)` = center of the 4x4 anthill footprint `(bx + 2.0, 0.0, by + 2.0)`
  (which is anchor cell `(bx + 1, by + 1)` plus `ox = 1.0, oz = 1.0`).
- Scale: `1.0` model unit = `4.0` world tiles (`scale = 4.0` in `item_metrics.json`),
  so the 4x4 footprint spans `x in [-0.50, +0.50]` and `z in [-0.50, +0.50]`.
- Main crater hole projects onto `(bx + 1.44, by + 1.72)` inside `(bx + 1, by + 1)`.
- Bottlecap secret hatch sits squarely inside `(bx + 3, by + 2)` projecting onto
  `(bx + 3.46, by + 2.53)` with right edge at `bx + 3.92`, leaving `east_tiles`
  `(bx + 4, by + 1..3)` completely clear so fire walls sit cleanly right in front!
"""
from __future__ import annotations

import math
from typing import Callable, List, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

# Exact canonical 4x4-tile anthill landmark coordinates (1.0 model unit = 4.0 tiles).
HILL_CRATER_X: float = -0.140
HILL_CRATER_Z: float = +0.122
HILL_CAP_X: float = +0.365
HILL_CAP_Y: float = 0.032
HILL_CAP_Z: float = +0.158
HILL_CAP_RAD: float = 0.112

if np is not None:
    try:
        from ..lod_profiles import is_showcase, lod_profile
        from ..mesh_core import (
            AnimationChannel,
            MeshPart,
            SceneBuilder,
            curved_tube,
            cylinder,
            ellipsoid,
            lathe,
            quat_from_euler_xyz,
            recompute_smooth_normals,
            rounded_box,
            torus_arc,
            _rotation_matrix_xyz,
        )
        from .item_materials import register_item_materials, tint_part
    except ImportError:
        from lod_profiles import is_showcase, lod_profile  # type: ignore
        from map_items.item_materials import register_item_materials, tint_part  # type: ignore
        from mesh_core import (  # type: ignore
            AnimationChannel,
            MeshPart,
            SceneBuilder,
            curved_tube,
            cylinder,
            ellipsoid,
            lathe,
            quat_from_euler_xyz,
            recompute_smooth_normals,
            rounded_box,
            torus_arc,
            _rotation_matrix_xyz,
        )


def _ground_anthill_scene(scene: SceneBuilder) -> SceneBuilder:
    """Seat anthill flush at Y = 0 without shifting canonical X/Z or rescaling 4x4 footprint."""
    bmin, _ = scene.bounds()
    if abs(float(bmin[1])) > 1e-6:
        scene.translate_all(0.0, -float(bmin[1]), 0.0)
    return scene


def _build_anthill_base(
    sc: SceneBuilder,
    *,
    soil_mat: str,
    seed: int,
    loam_lo: Tuple[float, float, float],
    loam_hi: Tuple[float, float, float],
    pebble_count: int = 28,
    crater_scale: float = 0.92,
) -> Callable[[float, float], float]:
    """Build 1998-aligned asymmetric earthen volcano mound + east thief-tunnel shoulder + pebbles.

    Returns `_surface_y(x, z)` in canonical 4x4 model space (`x, z in [-0.50, +0.50]`).
    """
    sc.set_node_transform("anthill", translation=(0.0, 0.0, 0.0))
    mx, mz = HILL_CRATER_X, HILL_CRATER_Z
    ang_cap = math.atan2(HILL_CAP_Z - mz, HILL_CAP_X - mx)  # ~ +0.071 rad (due east-southeast)

    # Smooth volcanic crater profile (1.0 unit = 4.0 tiles -> peak y = 0.256 => 1.02 tiles high).
    # Note: outer skirt ends cleanly at y=0 with a gentle flared foot and separate bottom cap
    # (cap_top=True) so rim vertex normals point upward/outward instead of dark-shading downward!
    mound_prof = [
        (0.000, 0.062),
        (0.066 * crater_scale, 0.064),
        (0.076 * crater_scale, 0.168),
        (0.095 * crater_scale, 0.242),
        (0.124 * crater_scale, 0.256),  # sculpted volcanic ant-burrow peak lip
        (0.172, 0.214),
        (0.200, 0.175),
        (0.214, 0.1555),
        (0.228, 0.136),
        (0.242, 0.116),
        (0.256, 0.096),
        (0.270, 0.076),
        (0.284, 0.056),
        (0.304, 0.0355),
        (0.324, 0.015),
        (0.344, 0.000),
    ]
    slope_stations = mound_prof[4:]
    ph_a = 0.4 + 0.7 * (seed % 7)
    ph_b = -0.8 + 0.5 * (seed % 5)

    def _ang_delta(ang: float, target: float) -> float:
        return math.atan2(math.sin(ang - target), math.cos(ang - target))

    def _shoulder_wobble(ang: float, r_orig: float) -> float:
        # Keep the volcano peak circular around (mx, mz) and smoothly extend a broad, natural
        # earthen shoulder eastward & southeastward under the bottlecap in tile (bx+3, by+2),
        # staying strictly inside x <= +0.478 (X_w <= 3.91) so east_tiles fire walls never clip!
        u = max(0.0, min(1.0, (r_orig - 0.112) / (0.280 - 0.112)))
        sw = u * u * (3.0 - 2.0 * u)
        d_cap = _ang_delta(ang, ang_cap)
        d_ne = _ang_delta(ang, -0.82)
        d_se = _ang_delta(ang, +0.62)
        east_lobe = 0.72 * math.exp(-((d_cap / 0.44) ** 2)) * sw
        se_blend = 0.25 * math.exp(-((d_se / 0.44) ** 2)) * sw
        ne_trim = -0.05 * math.exp(-((d_ne / 0.46) ** 2)) * sw
        organic = (0.024 * math.sin(ang * 3.0 + ph_a) + 0.015 * math.cos(ang * 5.0 + ph_b)) * (0.35 + 0.65 * sw)
        return 1.0 + east_lobe + se_blend + ne_trim + organic

    def _shoulder_y_scale(ang: float, r_orig: float) -> float:
        # Gently flatten the extended eastern thief-tunnel doorstep so the bottlecap sits low and flush.
        u = max(0.0, min(1.0, (r_orig - 0.160) / (0.305 - 0.160)))
        sw = u * u * (3.0 - 2.0 * u)
        d_cap = _ang_delta(ang, ang_cap)
        return 1.0 - 0.38 * math.exp(-((d_cap / 0.42) ** 2)) * sw

    def _surface_y(x: float, z: float) -> float:
        dx, dz = x - mx, z - mz
        r_world = math.hypot(dx, dz)
        ang = math.atan2(dz, dx)
        # Invert strictly monotone r_world = r_orig * _shoulder_wobble(ang, r_orig) by exact 16-step bisection.
        r_max = 0.344 * _shoulder_wobble(ang, 0.344)
        if r_world >= r_max:
            return 0.0
        lo_r, hi_r = 0.0, 0.344
        for _ in range(16):
            mid_r = 0.5 * (lo_r + hi_r)
            if mid_r * _shoulder_wobble(ang, mid_r) < r_world:
                lo_r = mid_r
            else:
                hi_r = mid_r
        r_orig = 0.5 * (lo_r + hi_r)
        if r_orig <= slope_stations[0][0]:
            return slope_stations[0][1]
        for (r0, y0), (r1, y1) in zip(slope_stations[:-1], slope_stations[1:]):
            if r_orig <= r1:
                t = (r_orig - r0) / max(1e-5, r1 - r0)
                return (y0 * (1.0 - t) + y1 * t) * _shoulder_y_scale(ang, r_orig)
        return 0.0

    def _sculpt(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        ang = np.arctan2(p[:, 2], p[:, 0])
        r = np.hypot(p[:, 0], p[:, 2])
        u = np.clip((r - 0.112) / (0.280 - 0.112), 0.0, 1.0)
        sw = u * u * (3.0 - 2.0 * u)
        d_cap = np.arctan2(np.sin(ang - ang_cap), np.cos(ang - ang_cap))
        d_ne = np.arctan2(np.sin(ang + 0.82), np.cos(ang + 0.82))
        d_se = np.arctan2(np.sin(ang - 0.62), np.cos(ang - 0.62))
        east_lobe = 0.72 * np.exp(-((d_cap / 0.44) ** 2)) * sw
        se_blend = 0.25 * np.exp(-((d_se / 0.44) ** 2)) * sw
        ne_trim = -0.05 * np.exp(-((d_ne / 0.46) ** 2)) * sw
        organic = (0.024 * np.sin(ang * 3.0 + ph_a) + 0.015 * np.cos(ang * 5.0 + ph_b)) * (0.35 + 0.65 * sw)
        wobble = 1.0 + east_lobe + se_blend + ne_trim + organic
        p[:, 0] *= wobble
        p[:, 2] *= wobble

        uy = np.clip((r - 0.160) / (0.305 - 0.160), 0.0, 1.0)
        sy_w = uy * uy * (3.0 - 2.0 * uy)
        y_flat = 1.0 - 0.38 * np.exp(-((d_cap / 0.42) ** 2)) * sy_w
        p[:, 1] *= y_flat

        # Subtle rain-erosion gullies + crumbly soil texture down the mound flanks.
        mid_slope = np.clip((r - 0.10) / 0.09, 0.0, 1.0) * np.clip((0.33 - r) / 0.08, 0.0, 1.0)
        gullies = (0.010 * np.sin(ang * 9.0 + ph_a) + 0.006 * np.cos(ang * 15.0 - ph_b)) * mid_slope
        clods = 0.008 * np.sin(p[:, 0] * 38.0 + p[:, 2] * 34.0 + seed) * np.cos(p[:, 1] * 42.0)
        p[:, 1] = np.maximum(0.0, p[:, 1] + (gullies + clods) * np.clip(p[:, 1] / 0.028, 0.0, 1.0))

        # Carve a clean circular pocket centered at (HILL_CAP_X, HILL_CAP_Z) so ZERO mound dirt
        # protrudes through the open round bottlecap hatch shaft under vertical or 53-deg rays.
        d_pkt = np.hypot((p[:, 0] + mx) - HILL_CAP_X, (p[:, 2] + mz) - HILL_CAP_Z)
        pkt_in = 1.00 * HILL_CAP_RAD
        pkt_out = 1.40 * HILL_CAP_RAD
        t_pkt = np.clip((d_pkt - pkt_in) / (pkt_out - pkt_in), 0.0, 1.0)
        w_pkt = t_pkt * t_pkt * (3.0 - 2.0 * t_pkt)
        pkt_floor = np.minimum(p[:, 1], 0.001)
        p[:, 1] = pkt_floor + (p[:, 1] - pkt_floor) * w_pkt
        return p

    def _tint(pos: np.ndarray, nrm: np.ndarray) -> np.ndarray:
        r = np.hypot(pos[:, 0] - mx, pos[:, 2] - mz)
        ang = np.arctan2(pos[:, 2] - mz, pos[:, 0] - mx)
        hole_dark = np.clip((r - 0.076) / 0.062, 0.045, 1.0)[:, None]
        hw = np.clip(pos[:, 1] / 0.22, 0.0, 1.0)[:, None]
        runnel = (0.5 + 0.5*np.cos(13*ang + ph_b + 3*r + 0.7*np.sin(5*ang)))**4
        gully_shade = (0.98 + 0.06*np.sin(ang*9 + ph_a) - 0.22*runnel)[:, None]
        gully_shade *= 0.68 + 0.32*np.clip(pos[:, 1:2] / 0.058, 0, 1)
        mottle = (0.05 * np.sin(pos[:, 0] * 34.0 + pos[:, 2] * 30.0 + seed) + 0.03 * np.cos(pos[:, 0] * 56.0 - pos[:, 2] * 52.0))[:, None]
        rim_sun = 1.0 + np.clip(nrm[:, 1:2], 0, 1) * hw * np.array([0.18, 0.11, 0.04])
        lo = np.asarray(loam_lo, dtype=np.float64)[None, :]
        hi = np.asarray(loam_hi, dtype=np.float64)[None, :]
        return np.clip(((lo * (1.0 - hw) + hi * hw) * gully_shade + mottle) * hole_dark * rim_sun, 0.05, 1.0)

    # Keep hero 4x4 anthill mound smoothly rounded (56 radial segs so pocket ring around hatch is crisp).
    mound_segs = 56
    with lod_profile("showcase"):
        mound = (
            lathe(mound_prof, radial_segs=mound_segs, cap_bottom=False, cap_top=True, axis="y", name="hill_mound", material=soil_mat)
            .deform(_sculpt)
            .translate(mx, 0.0, mz)
        )
    mound = tint_part(mound, _tint)
    hole = cylinder(0.076 * crater_scale, 0.076 * crater_scale, 0.022, radial_segs=24, axis="y", name="hill_hole_dark", material="item_soil_hole").translate(mx, 0.075, mz)
    sc.add("anthill", [mound, hole])

    # Scattered soil pebbles & gravel on the mound skirt + outer 4x4 dirt perimeter (strictly inside [-0.47, +0.46]).
    rng = np.random.default_rng(seed)
    for k in range(pebble_count):
        ang = 2.0 * math.pi * k / float(pebble_count) + float(rng.uniform(-0.18, 0.18))
        r_base = float(rng.uniform(0.22, 0.34))
        rad = r_base * _shoulder_wobble(ang, r_base)
        px, pz = mx + rad * math.cos(ang), mz + rad * math.sin(ang)
        if math.hypot(px - HILL_CAP_X, pz - HILL_CAP_Z) < HILL_CAP_RAD * 1.32:
            continue
        if px < -0.465 or px > +0.455 or pz < -0.420 or pz > +0.465:
            continue
        pr = float(rng.uniform(0.012, 0.028))
        mat = "item_stone_granite" if (k % 3 != 0) else soil_mat
        peb_rot = ellipsoid(pr * 1.24, pr * 0.56, pr * 0.96, u_segs=10, v_segs=6, name=f"hill_pebble_{k}", material=mat).rotate_xyz(
            rx=float(rng.uniform(-0.22, 0.22)), ry=ang, rz=float(rng.uniform(-0.22, 0.22))
        )
        py = max(-float(peb_rot.bounds()[0][1]) + 0.0022, _surface_y(px, pz) + pr * 0.10)
        peb = tint_part(
            peb_rot.translate(px, py, pz),
            lambda pos, _n, shade=float(rng.uniform(0.64, 1.02)): np.full((len(pos), 3), shade, dtype=np.float64),
        )
        if math.hypot(px - HILL_CAP_X, pz - HILL_CAP_Z) >= HILL_CAP_RAD * 1.40 + pr * 1.25:
            sc.add("anthill", peb)

    # Authentic scattered northern/southeastern soil clods inside the 4x4 dirt pad (matching 1998 sprite corners!).
    corner_pebbles = (
        (-0.26, -0.34, 0.028), (-0.40, -0.22, 0.020), (+0.16, -0.32, 0.018),
        (+0.30, -0.26, 0.016), (+0.26, +0.40, 0.024), (+0.36, +0.36, 0.022),
    )
    for idx, (cx, cz, cr) in enumerate(corner_pebbles):
        jx = cx + float(rng.uniform(-0.025, 0.025))
        jz = cz + float(rng.uniform(-0.025, 0.025))
        if math.hypot(jx - HILL_CAP_X, jz - HILL_CAP_Z) < HILL_CAP_RAD * 1.32:
            continue
        mat = "item_stone_granite" if (idx % 2 == 0) else soil_mat
        peb_rot = ellipsoid(cr * 1.20, cr * 0.42, cr * 0.95, u_segs=10, v_segs=6, name=f"hill_pad_peb_{idx}", material=mat).rotate_xyz(ry=idx * 1.1)
        py = max(-float(peb_rot.bounds()[0][1]) + 0.0022, _surface_y(jx, jz) + cr * 0.08)
        peb = tint_part(
            peb_rot.translate(jx, py, jz),
            lambda pos, _n, shade=float(rng.uniform(0.62, 0.92)): np.full((len(pos), 3), shade, dtype=np.float64),
        )
        if math.hypot(jx - HILL_CAP_X, jz - HILL_CAP_Z) >= HILL_CAP_RAD * 1.40 + cr * 1.25:
            sc.add("anthill", peb)

    # Seat small fragments on the deformed triangles, including erosion
    # relief that can exceed the diameter of a loose grain.
    triangles = mound.positions[mound.indices.reshape(-1, 3)].astype(np.float64)
    origin, b, c = triangles.transpose(1, 0, 2)
    e, f = b - origin, c - origin
    det = e[:, 0]*f[:, 2] - e[:, 2]*f[:, 0]
    inv = np.divide(1, det, out=np.zeros_like(det), where=np.abs(det) > 1e-10)

    def _seat(x, z):
        dx, dz = x - origin[:, 0], z - origin[:, 2]
        u = (dx*f[:, 2] - dz*f[:, 0])*inv
        v = (dz*e[:, 0] - dx*e[:, 2])*inv
        inside = (inv != 0) & (u >= 0) & (v >= 0) & (u+v <= 1)
        return float(np.max((origin[:, 1] + u*e[:, 1] + v*f[:, 1])[inside], initial=0))

    # Staggered clusters of spoil at the lip and sorted gravel at the foot.
    mineral = {245: (0.36, 0.38, 0.43), 246: (0.68, 0.77, 0.86)}
    for k in range(16):
        collar = k < 9
        a = k * 2.39996 + rng.uniform(-0.13, 0.13)
        radius = rng.uniform(0.158, 0.19) if collar else rng.uniform(0.244, 0.313)
        for j in range(3):
            r = rng.uniform(0.014, 0.022) if not j else rng.uniform(0.006, 0.013)
            t = a + (0, -0.15, 0.16)[j]
            d = radius + rng.uniform(-0.014, 0.014)
            x, z = mx + d*math.cos(t), mz + d*math.sin(t)
            if d < 0.13 + 1.4*r or x + 1.4*r > 0.485 or math.hypot(x-HILL_CAP_X, z-HILL_CAP_Z) < 1.4*(HILL_CAP_RAD+r):
                continue
            stone = not collar and (j != 2 or k % 2)
            mat = "item_stone_granite" if stone else soil_mat
            color = mineral.get(seed, (0.82, 0.76, 0.65)) if stone else loam_hi
            if seed == 247 and collar:
                color = (1.0, 0.57, 0.36)
            shade = np.array(color) * rng.uniform(0.74, 1.0)
            chip = ellipsoid(1.16*r, 0.68*r, 0.89*r, u_segs=6, v_segs=4,
                             name=f"hill_spoil_{k}_{j}", material=mat)
            def _chip(p):
                p[:, 0] += 0.24*p[:, 1]
                p[:, 1] = np.minimum(p[:, 1], 0.48*r if stone else 0.61*r)
                return p
            chip = chip.deform(_chip).rotate_xyz(ry=t).translate(x, max(0.0022 + 0.69*r, _seat(x, z) + 0.13*r), z)
            sc.add("anthill", tint_part(chip, lambda p, n: shade * (0.80 + 0.20*n[:, 1:2])))
    return _surface_y


def _cloth_flag_segment(
    name: str,
    *,
    length: float,
    h0: float,
    h1: float,
    mat: str,
    thickness: float = 0.008,
    u0: float = 0.0,
    u1: float = 1.0,
    droop_y: float = 0.0,
) -> MeshPart:
    """Build one tapered 3D cloth pennant segment extending along local +X from x=-0.008 to x=length."""
    nx, ny = 8, 5
    verts: List[Tuple[float, float, float]] = []
    uvs: List[Tuple[float, float]] = []
    tris: List[Tuple[int, int, int]] = []
    cols: List[Tuple[float, float, float]] = []

    for side_sign in (+1.0, -1.0):
        base_v = len(verts)
        for ix in range(nx + 1):
            t = ix / float(nx)
            x = -0.008 + (length + 0.008) * t
            u_tot = u0 + (u1 - u0) * t
            half_h = 0.5 * (h0 * (1.0 - t) + h1 * t)
            y_mid = droop_y * t
            fold_z = 0.009 * math.sin(u_tot * math.pi * 2.5)
            for iy in range(ny + 1):
                v = iy / float(ny)
                y = y_mid + (v - 0.5) * 2.0 * half_h
                edge_t = math.sin(v * math.pi)
                z = fold_z + side_sign * (0.5 * thickness * (0.35 + 0.65 * edge_t))
                verts.append((x, y, z))
                uvs.append((u_tot * 1.4, v))
                shade = 0.86 + 0.14 * (0.5 + 0.5 * math.cos(u_tot * math.pi * 2.5)) * (0.85 + 0.15 * v)
                cols.append((shade, shade, shade))
        stride = ny + 1
        for ix in range(nx):
            for iy in range(ny):
                a = base_v + ix * stride + iy
                b = base_v + (ix + 1) * stride + iy
                c = base_v + (ix + 1) * stride + (iy + 1)
                d = base_v + ix * stride + (iy + 1)
                if side_sign > 0:
                    tris.append((a, b, c))
                    tris.append((a, c, d))
                else:
                    tris.append((a, c, b))
                    tris.append((a, d, c))

    pos = np.asarray(verts, dtype=np.float32)
    idx = np.asarray(tris, dtype=np.uint32).reshape(-1)
    nrm = recompute_smooth_normals(pos, idx)
    part = MeshPart(name, mat, pos, nrm, idx, uvs=np.asarray(uvs, dtype=np.float32))
    c_arr = np.clip(np.asarray(cols, dtype=np.float32), 0.12, 1.0)
    part.colors = c_arr
    part._base_tint = c_arr.copy()
    return part


def _add_waving_flag(
    sc: SceneBuilder,
    *,
    prefix: str,
    anchor: Tuple[float, float, float],
    yaw_deg: float,
    pitch_deg: float,
    roll_deg: float,
    length: float,
    base_height: float,
    mat: str,
    period_sec: float,
    wave_amp: float = 0.24,
    droop: float = -0.018,
) -> None:
    """Attach a 3-segment articulated waving cloth pennant parented to `anthill` with an authentic `Idle` wave clip."""
    root_node = f"{prefix}_flag_root"
    sc.set_node_parent(root_node, "anthill")
    sc.set_node_transform(
        root_node,
        translation=anchor,
        rotation=quat_from_euler_xyz(rx=pitch_deg, ry=yaw_deg, rz=roll_deg, degrees=True),
    )

    seg_len = length / 3.0
    heights = (base_height, base_height * 0.68, base_height * 0.34, 0.008)
    seg_nodes = [f"{prefix}_flag_s0", f"{prefix}_flag_s1", f"{prefix}_flag_s2"]
    for i, node_nm in enumerate(seg_nodes):
        parent_nm = root_node if i == 0 else seg_nodes[i - 1]
        sc.set_node_parent(node_nm, parent_nm)
        sc.set_node_transform(node_nm, translation=(0.0 if i == 0 else seg_len, 0.0 if i == 0 else droop, 0.0))
        seg = _cloth_flag_segment(
            f"{prefix}_cloth_{i}",
            length=seg_len,
            h0=heights[i],
            h1=heights[i + 1],
            mat=mat,
            u0=i / 3.0,
            u1=(i + 1) / 3.0,
            droop_y=droop,
        )
        sc.add(node_nm, seg)

    n_steps = 8
    times = [period_sec * (k / float(n_steps)) for k in range(n_steps + 1)]
    channels: List[AnimationChannel] = []
    for i, node_nm in enumerate(seg_nodes):
        phase = -1.15 * i
        amp_y = wave_amp * (0.72 + 0.34 * i)
        amp_z = wave_amp * (0.28 + 0.16 * i)
        rots = []
        for k in range(n_steps + 1):
            ang = 2.0 * math.pi * (k / float(n_steps))
            ry = amp_y * math.sin(ang + phase)
            rz = amp_z * math.cos(ang + phase - 0.5)
            rx = 0.08 * math.sin(ang * 2.0 + phase)
            rots.append(quat_from_euler_xyz(rx=rx, ry=ry, rz=rz))
        channels.append(AnimationChannel(node_nm, "rotation", times, rots))
    sc.add_animation("Idle", channels, replace=True)


def _crimped_bottle_cap(prefix: str, top_mat: str, *, radius: float = HILL_CAP_RAD, planar_top_uv: bool = False) -> List[MeshPart]:
    """Reusable realistic 21-crimp rounded metallic soda bottle cap with optional crisp planar printed-logo UVs."""
    def _crimp(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        ang = np.arctan2(p[:, 2], p[:, 0])
        bot = np.clip((0.011 - p[:, 1]) / 0.026, 0.0, 1.0)
        flute = 1.0 + 0.048 * np.cos(ang * 21.0) * bot
        p[:, 0] *= flute
        p[:, 2] *= flute
        return p

    cap_segs = 48 if is_showcase() else 36
    top_segs = 28 if is_showcase() else 24
    with lod_profile("showcase"):
        metal = cylinder(radius, radius * 1.06, 0.032, radial_segs=cap_segs, bevel=0.003, axis="y", name=f"{prefix}_metal", material="item_tin_aluminum").deform(_crimp)
        top_r = radius * 0.88
        top = cylinder(top_r, top_r, 0.013, radial_segs=top_segs, bevel=0.003, axis="y", name=f"{prefix}_top", material=top_mat).translate(0.0, 0.014, 0.0)
    if planar_top_uv:
        u = np.clip(0.5 + top.positions[:, 0] / (2.0 * top_r * 1.05), 0.0, 1.0)
        v = np.clip(0.5 + top.positions[:, 2] / (2.0 * top_r * 1.05), 0.0, 1.0)
        top.uvs = np.column_stack([u, v]).astype(np.float32)
    liner = cylinder(radius * 0.84, radius * 0.84, 0.006, radial_segs=18, bevel=0.002, axis="y", name=f"{prefix}_liner", material="item_aluminum").translate(0.0, -0.014, 0.0)
    return [metal, top, liner]


def _add_hatch_bottle_cap(
    sc: SceneBuilder,
    *,
    prefix: str,
    cap_parts: List[MeshPart],
    pos: Tuple[float, float, float],
    rot_rad: Tuple[float, float, float],
    radius: float,
    soil_mat: str,
) -> None:
    """Mount a hinged bottle-cap secret tunnel hatch + recessed circular shaft on the anthill slope (`Raid` 3.60s)."""
    hole_node = f"{prefix}_hatch_hole"
    hinge_node = f"{prefix}_cap_hinge"
    rot_m = _rotation_matrix_xyz(rot_rad[0], rot_rad[1], rot_rad[2])
    pos_vec = np.array([float(pos[0]), float(pos[1]), float(pos[2])], dtype=np.float64)
    # Seat tilted closed bottlecap strictly above y=0 so `_ground_anthill_scene` never lifts the mound.
    if cap_parts:
        cap_min_y = min(float(((p.positions.astype(np.float64) @ rot_m.T)[:, 1] + pos_vec[1]).min()) for p in cap_parts)
        if cap_min_y < 0.0015:
            pos_vec[1] += 0.0015 - cap_min_y

    sc.set_node_parent(hole_node, "anthill")
    sc.set_node_transform(
        hole_node,
        translation=(float(pos_vec[0]), float(pos_vec[1]), float(pos_vec[2])),
        rotation=quat_from_euler_xyz(rx=rot_rad[0], ry=rot_rad[1], rz=rot_rad[2]),
    )

    def _clamp_local_world_y(part_pos: np.ndarray, *, y_hi_floor: float, y_lo_floor: float, split_y: float, max_wx: float = 0.492) -> np.ndarray:
        w = part_pos @ rot_m.T + pos_vec[None, :]
        floors = np.where(part_pos[:, 1] >= split_y, y_hi_floor, y_lo_floor)
        w[:, 1] = np.maximum(w[:, 1], floors)
        w[:, 0] = np.minimum(w[:, 0], max_wx)
        return (w - pos_vec[None, :]) @ rot_m

    # Sculpted 32-segment circular earthen burrow collar whose outer skirt merges smoothly into the mound pocket
    # while clamping cleanly above y=0 and inside x<=+0.492 (preserving east fire-wall clearance).
    # Closed CCW profile in (r, y) so outer skirt & top lip normals strictly face outward/upward (positive volume).
    rim_prof = [
        (radius * 0.85, -0.072),
        (radius * 1.34, -0.072),
        (radius * 1.24, -0.044),
        (radius * 1.09, -0.020),
        (radius * 0.96, -0.008),
        (radius * 0.87, -0.003),
        (radius * 0.81, -0.007),
        (radius * 0.81, -0.024),
        (radius * 0.85, -0.072),
    ]
    # Recessed watertight dark cylindrical tunnel shaft + sunken floor inside `rim` (positive outward volume ->
    # inner cylindrical wall normals point inward and sunken floor normals point upward).
    pit_prof = [
        (0.000, -0.048),
        (radius * 0.75, -0.048),
        (radius * 0.80, -0.026),
        (radius * 0.82, -0.007),
        (radius * 0.86, -0.007),
        (radius * 0.85, -0.052),
        (0.000, -0.052),
    ]

    def _rim_tint(p: np.ndarray, _n: np.ndarray) -> np.ndarray:
        rr = np.hypot(p[:, 0], p[:, 2])
        t = np.clip((rr - radius * 0.82) / max(1e-4, radius * 0.42), 0.0, 1.0)
        shade = 0.36 + 0.42 * (t * t * (3.0 - 2.0 * t))
        return np.repeat(shade[:, None], 3, axis=1)

    with lod_profile("showcase"):
        rim = tint_part(
            lathe(rim_prof, radial_segs=32, cap_bottom=False, cap_top=False, axis="y", name=f"{prefix}_hatch_rim", material=soil_mat)
            .deform(lambda p: _clamp_local_world_y(p, y_hi_floor=0.0025, y_lo_floor=0.0005, split_y=-0.058)),
            _rim_tint,
        )
        pit_core = (
            lathe(pit_prof, radial_segs=32, cap_bottom=False, cap_top=False, axis="y", name=f"{prefix}_hatch_pit", material="item_soil_hole")
            .deform(lambda p: _clamp_local_world_y(p, y_hi_floor=0.0038, y_lo_floor=0.0018, split_y=-0.050))
        )
    sc.add(hole_node, [rim, pit_core])

    hx, hy, hz = -radius * 0.96, 0.010, -radius * 0.22
    sc.set_node_parent(hinge_node, hole_node)
    sc.set_node_transform(hinge_node, translation=(hx, hy, hz))
    sc.add(hinge_node, [p.translate(-hx, -hy, -hz) for p in cap_parts])

    raid_dur = 3.60
    raid_channels: List[AnimationChannel] = []
    idle_clip = next((c for c in sc.animations if c.name == "Idle"), None)
    if idle_clip is not None:
        idle_dur = max((ch.times[-1] for ch in idle_clip.channels if ch.times), default=0.70)
        idle_clip.channels.append(
            AnimationChannel(hinge_node, "rotation", [0.0, idle_dur], [quat_from_euler_xyz(), quat_from_euler_xyz()])
        )
        reps = max(1, int(round(raid_dur / max(0.15, idle_dur))))
        for ch in idle_clip.channels:
            if ch.target_node == hinge_node or not ch.times:
                continue
            t_out: List[float] = []
            v_out: List[Tuple[float, ...]] = []
            for rep in range(reps):
                t_off = rep * (raid_dur / float(reps))
                t_scale = (raid_dur / float(reps)) / max(1e-4, ch.times[-1])
                start_idx = 0 if rep == 0 else 1
                for ti, vi in zip(ch.times[start_idx:], ch.values[start_idx:]):
                    t_out.append(t_off + ti * t_scale)
                    v_out.append(vi)
            raid_channels.append(AnimationChannel(ch.target_node, ch.path, t_out, v_out))

    cap_kfs = [
        (0.00, 0.0), (1.30, 0.0), (1.42, 16.0), (1.50, 5.0), (1.62, 26.0),
        (1.86, 156.0), (1.98, 146.0), (2.74, 146.0), (2.85, 153.0), (2.96, 145.0),
        (3.38, 146.0), (3.52, 0.0), (3.56, 7.0), (3.60, 0.0),
    ]
    raid_channels.append(
        AnimationChannel(
            hinge_node,
            "rotation",
            [t for t, _ in cap_kfs],
            [quat_from_euler_xyz(rz=deg, degrees=True) for _, deg in cap_kfs],
        )
    )
    sc.add_animation("Raid", raid_channels, replace=True)


def _paperclip(name: str, material: str = "item_aluminum", scale: float = 1.0) -> MeshPart:
    """Sculpted realistic looped wire paperclip."""
    s = scale
    pts = [
        (-0.075 * s, 0.0, +0.024 * s),
        (+0.085 * s, 0.0, +0.024 * s),
        (+0.112 * s, 0.0, 0.0),
        (+0.085 * s, 0.0, -0.024 * s),
        (-0.085 * s, 0.0, -0.024 * s),
        (-0.110 * s, 0.0, -0.004 * s),
        (-0.082 * s, 0.0, +0.014 * s),
        (+0.055 * s, 0.0, +0.014 * s),
    ]
    return curved_tube(pts, [0.0072 * s] * len(pts), samples_per_seg=3, radial_segs=8, cap_rings=2, name=name, material=material)


def build_blackhill() -> SceneBuilder:
    """Black Team Anthill with waving black nail-flag, Phillips screws, hex nut, washers & silver cap (`245:BLACKHILL`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_blackhill")
    mx, mz = HILL_CRATER_X, HILL_CRATER_Z
    surf_y = _build_anthill_base(sc, soil_mat="item_soil_grey", seed=245, loam_lo=(0.72, 0.70, 0.66), loam_hi=(1.02, 0.99, 0.92), pebble_count=28)

    # 1. Iconic giant slanted steel carpentry nail driven into the upper-left crater shoulder (`245:BLACKHILL`)!
    nx, nz = mx - 0.145, mz - 0.035
    ny = surf_y(nx, nz) + 0.006
    nail_shaft = curved_tube(
        [(nx + 0.02, ny - 0.02, nz + 0.015), (nx - 0.05, ny + 0.09, nz - 0.03), (nx - 0.12, ny + 0.19, nz - 0.07)],
        [0.014, 0.016, 0.018],
        samples_per_seg=4,
        radial_segs=14,
        name="bh_nail_shaft",
        material="item_steel_dark",
    )
    nail_head = cylinder(0.052, 0.048, 0.018, radial_segs=20, bevel=0.004, axis="y", name="bh_nail_head", material="item_machined_steel").rotate_xyz(rx=-0.38, rz=0.52).translate(nx - 0.125, ny + 0.20, nz - 0.075)
    nail_slot = rounded_box(0.068, 0.008, 0.011, bevel=0.002, segs=1, name="bh_nail_slot", material="item_steel_dark").rotate_xyz(rx=-0.38, rz=0.52).translate(nx - 0.130, ny + 0.209, nz - 0.078)
    collar = cylinder(0.046, 0.029, 0.014, radial_segs=20, bevel=0.003, axis="y",
                      name="bh_nail_collar", material="item_tin_aluminum")
    collar = collar.translate(0, -0.013, 0).rotate_xyz(rx=-0.38, rz=0.52).translate(nx - 0.125, ny + 0.20, nz - 0.075)
    sc.add("anthill", [nail_shaft, nail_head, nail_slot, collar])

    _add_waving_flag(
        sc,
        prefix="bh",
        anchor=(nx - 0.080, ny + 0.145, nz - 0.040),
        yaw_deg=-26.0,
        pitch_deg=12.0,
        roll_deg=-26.0,
        length=0.28,
        base_height=0.118,
        mat="item_flag_black",
        period_sec=0.70,
        wave_amp=0.28,
        droop=-0.018,
    )

    # 2. Left slanted nail + matte-black hardware washers along lower-left skirt!
    ln_x, ln_z = mx - 0.245, mz + 0.110
    ln_y = max(0.025, surf_y(ln_x, ln_z) + 0.016)
    sc.add("anthill", [
        cylinder(0.011, 0.008, 0.12, radial_segs=10, axis="y", name="bh_left_nail", material="item_machined_steel").rotate_xyz(rx=0.45, rz=-0.55).translate(ln_x, ln_y + 0.03, ln_z),
        cylinder(0.032, 0.028, 0.013, radial_segs=14, bevel=0.003, axis="y", name="bh_left_nail_h", material="item_machined_steel").rotate_xyz(rx=0.45, rz=-0.55).translate(ln_x + 0.03, ln_y + 0.075, ln_z + 0.02),
    ])
    for idx, (wx, wz, rz) in enumerate(((mx - 0.215, mz + 0.220, 0.38), (mx - 0.125, mz + 0.290, 0.22))):
        wy = max(0.018, surf_y(wx, wz) + 0.014)
        disc = cylinder(0.048, 0.052, 0.020, radial_segs=20, bevel=0.004, axis="y", name=f"bh_washer_{idx}", material="item_rubber_dark").rotate_xyz(rx=0.36, rz=rz).translate(wx, wy, wz)
        hole = cylinder(0.018, 0.018, 0.024, radial_segs=14, axis="y", name=f"bh_washer_h_{idx}", material="item_soil_hole").rotate_xyz(rx=0.36, rz=rz).translate(wx, wy, wz)
        sc.add("anthill", [disc, hole])

    # 3. Three machined steel Phillips-head screws + chunky steel hex nut cradling the front center screw!
    screw_specs = (
        (mx - 0.165, mz + 0.195, 0.044, 0.40, +0.34, False),
        (mx - 0.045, mz + 0.285, 0.042, 0.50, +0.12, False),
        (mx + 0.095, mz + 0.230, 0.050, 0.38, -0.14, True),
    )
    for idx, (sx, sz, rad, rx, rz, with_nut) in enumerate(screw_specs):
        sy = max(0.026, surf_y(sx, sz) + 0.020)
        shaft = cylinder(rad * 0.40, rad * 0.36, 0.065, radial_segs=12, axis="y", name=f"bh_screw_s_{idx}", material="item_steel_dark").rotate_xyz(rx=rx, rz=rz).translate(sx, sy - 0.020, sz)
        head = cylinder(rad, rad * 0.92, 0.026, radial_segs=20, bevel=0.004, axis="y", name=f"bh_screw_h_{idx}", material="item_machined_steel").rotate_xyz(rx=rx, rz=rz).translate(sx, sy + 0.008, sz)
        slot_a = rounded_box(rad * 1.18, 0.009, 0.012, bevel=0.002, segs=1, name=f"bh_slot_a_{idx}", material="item_steel_dark").rotate_xyz(rx=rx, rz=rz).translate(sx, sy + 0.021, sz)
        slot_b = rounded_box(0.012, 0.009, rad * 1.18, bevel=0.002, segs=1, name=f"bh_slot_b_{idx}", material="item_steel_dark").rotate_xyz(rx=rx, rz=rz).translate(sx, sy + 0.021, sz)
        sc.add("anthill", [shaft, head, slot_a, slot_b])
        collar = cylinder(rad*0.92, rad*0.57, 0.012, radial_segs=20, bevel=0.003, axis="y",
                          name=f"bh_collar_{idx}", material="item_tin_aluminum")
        sc.add("anthill", collar.translate(0, -0.016, 0).rotate_xyz(rx=rx, rz=rz).translate(sx, sy+0.008, sz))
        thread = [(rad*0.39*math.cos(t), 0.009 - 0.0015*t, rad*0.39*math.sin(t))
                  for t in np.linspace(0, math.tau*3, 19)]
        ridge = curved_tube(thread, [0.002]*len(thread), samples_per_seg=1, radial_segs=5,
                            name=f"bh_thread_{idx}", material="item_machined_steel")
        sc.add("anthill", ridge.rotate_xyz(rx=rx, rz=rz).translate(sx, sy-0.020, sz))
        if with_nut:
            nut = cylinder(0.076, 0.080, 0.032, radial_segs=6, bevel=0.006, axis="y", name="bh_center_nut", material="item_machined_steel").rotate_xyz(rx=rx, rz=rz).translate(sx, sy - 0.008, sz)
            sc.add("anthill", nut)

    # 4. Matte-black cylindrical rod angled cleanly along the lower-right rim (inside 4x4 footprint!).
    rod_a = (+0.04, max(0.022, surf_y(+0.04, +0.43) + 0.018), +0.43)
    rod_b = (+0.34, max(0.028, surf_y(+0.34, +0.29) + 0.022), +0.29)
    rod_mid = (0.5 * (rod_a[0] + rod_b[0]), 0.5 * (rod_a[1] + rod_b[1]) + 0.008, 0.5 * (rod_a[2] + rod_b[2]))
    rod = curved_tube([rod_a, rod_mid, rod_b], [0.018, 0.025, 0.032], samples_per_seg=4, radial_segs=14, cap_rings=3, name="bh_black_rod", material="item_rubber_dark")
    sc.add("anthill", rod)

    # 5. Hinged silver crimped metal bottle-cap secret hatch locked to exact 1998 tile `(bx+3, by+2)`!
    gy = max(HILL_CAP_Y, surf_y(HILL_CAP_X, HILL_CAP_Z) + 0.006)
    cap_parts = _crimped_bottle_cap("bh_silver_cap", "item_machined_steel", radius=HILL_CAP_RAD)
    cap_rim = torus_arc(HILL_CAP_RAD * 0.82, 0.0045, u_segs=28, v_segs=8, plane="xz", name="bh_cap_rim", material="item_tin_aluminum").translate(0.0, 0.019, 0.0)
    _add_hatch_bottle_cap(sc, prefix="bh", cap_parts=cap_parts + [cap_rim], pos=(HILL_CAP_X, gy, HILL_CAP_Z), rot_rad=(0.24, 0.0, -0.26), radius=HILL_CAP_RAD, soil_mat="item_soil_grey")
    return _ground_anthill_scene(sc)


def build_bluehill() -> SceneBuilder:
    """Blue Team Anthill with cocktail-sword waving blue flag, H2O cap, rubber skirt, paperclips & pushpins (`246:BLUEHILL`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bluehill")
    mx, mz = HILL_CRATER_X, HILL_CRATER_Z
    surf_y = _build_anthill_base(sc, soil_mat="item_soil_mound", seed=246, loam_lo=(0.74, 0.70, 0.64), loam_hi=(1.02, 0.96, 0.88), pebble_count=26)

    # 1. Iconic sky-blue plastic cocktail sword plunged blade-down into front-center right crater lip (`246:BLUEHILL`)!
    sx, sz = mx + 0.055, mz + 0.120
    sy = surf_y(sx, sz) + 0.010
    sword_blade = rounded_box(0.024, 0.17, 0.008, bevel=0.002, segs=2, name="bl_sword_blade", material="item_sword_blue").rotate_xyz(rx=0.18, ry=0.20, rz=-0.10).translate(sx, sy + 0.05, sz)
    sword_hilt = cylinder(0.014, 0.014, 0.075, radial_segs=12, bevel=0.003, axis="y", name="bl_sword_hilt", material="item_sword_blue").rotate_xyz(rx=0.18, ry=0.20, rz=-0.10).translate(sx + 0.012, sy + 0.16, sz + 0.020)
    sword_guard = torus_arc(0.032, 0.008, u_segs=18, v_segs=8, plane="xy", name="bl_sword_guard", material="item_sword_blue").rotate_xyz(rx=0.18, ry=0.20, rz=-0.10).translate(sx - 0.015, sy + 0.140, sz + 0.016)
    sc.add("anthill", [sword_blade, sword_hilt, sword_guard])
    grip = [ellipsoid(0.022, 0.014, 0.022, u_segs=14, v_segs=8, name="bl_pommel",
                      material="item_sword_blue").translate(0, 0.039, 0)]
    for k in range(5):
        grip.append(torus_arc(0.014, 0.0025, u_segs=14, v_segs=6, plane="xz",
                              name=f"bl_grip_{k}", material="item_sword_blue").translate(0, 0.012*k-0.024, 0))
    for part in grip:
        sc.add("anthill", part.rotate_xyz(rx=0.18, ry=0.20, rz=-0.10).translate(sx+0.012, sy+0.16, sz+0.020))

    _add_waving_flag(
        sc,
        prefix="bl",
        anchor=(sx + 0.015, sy + 0.125, sz + 0.018),
        yaw_deg=-18.0,
        pitch_deg=6.0,
        roll_deg=-24.0,
        length=0.26,
        base_height=0.102,
        mat="item_flag_blue",
        period_sec=0.40,
        wave_amp=0.24,
        droop=-0.018,
    )

    # 2. Thick scalloped dark-indigo rubber collar hugging the front horseshoe skirt (inside 4x4 bounds!).
    hose_pts = [
        (mx - 0.285, max(0.022, surf_y(mx - 0.285, mz + 0.070) + 0.020), mz + 0.070),
        (mx - 0.230, max(0.026, surf_y(mx - 0.230, mz + 0.205) + 0.022), mz + 0.205),
        (mx - 0.080, max(0.026, surf_y(mx - 0.080, mz + 0.305) + 0.022), mz + 0.305),
        (mx + 0.115, max(0.026, surf_y(mx + 0.115, mz + 0.305) + 0.022), mz + 0.305),
        (mx + 0.285, max(0.024, surf_y(mx + 0.285, mz + 0.220) + 0.020), mz + 0.220),
        (mx + 0.350, max(0.022, surf_y(mx + 0.350, mz + 0.130) + 0.018), mz + 0.130),
    ]
    hose = curved_tube(hose_pts, [0.024, 0.030, 0.033, 0.033, 0.028, 0.022], samples_per_seg=5, radial_segs=14, cap_rings=3, name="bl_rubber_skirt", material="item_rubber_blue")
    sc.add("anthill", hose)

    # 3. Hinged metallic silver & royal-blue "H2O" soda bottle cap secret hatch locked to `(bx+3, by+2)`!
    cy = max(HILL_CAP_Y, surf_y(HILL_CAP_X, HILL_CAP_Z) + 0.008)
    _add_hatch_bottle_cap(
        sc,
        prefix="bl",
        cap_parts=_crimped_bottle_cap("bl_h2o_cap", "item_cap_h2o", radius=HILL_CAP_RAD, planar_top_uv=True),
        pos=(HILL_CAP_X, cy, HILL_CAP_Z),
        rot_rad=(0.28, -0.10, -0.24),
        radius=HILL_CAP_RAD,
        soil_mat="item_soil_mound",
    )

    # 4. Six vivid colored office thumbtacks / pushpins jammed into the mound (`246:BLUEHILL`)!
    pin_specs = (
        (mx - 0.235, mz + 0.095, "item_plastic_pink", +1.15, +0.15),
        (mx - 0.105, mz + 0.240, "item_plastic_blue", +0.32, +0.62),
        (mx + 0.025, mz + 0.255, "item_pin_green", -0.10, +0.58),
        (mx + 0.125, mz + 0.115, "item_plastic_red", -0.45, +0.25),
        (mx - 0.215, mz - 0.145, "item_bottle_teal", +0.85, -0.45),
        (mx + 0.175, mz - 0.115, "item_plastic_blue", -0.82, -0.35),
    )
    for idx, (tx, tz, mat, rz, rx) in enumerate(pin_specs):
        ty = surf_y(tx, tz) + 0.018
        pin = cylinder(0.006, 0.003, 0.082, radial_segs=8, axis="y", name=f"bl_pin_s_{idx}", material="item_aluminum").rotate_xyz(rx=rx, rz=rz).translate(tx, ty + 0.015, tz)
        knob = cylinder(0.032, 0.024, 0.021, radial_segs=16, bevel=0.004, axis="y", name=f"bl_pin_h_{idx}", material=mat).rotate_xyz(rx=rx, rz=rz).translate(tx - 0.036 * math.sin(rz), ty + 0.038 * math.cos(rz), tz + 0.028 * math.sin(rx))
        fleck = ellipsoid(0.008, 0.0015, 0.003, u_segs=8, v_segs=6,
                          name=f"bl_polish_{idx}", material="eye_catchlight").translate(-0.009, 0.0105, 0.009)
        fleck = fleck.rotate_xyz(rx=rx, rz=rz).translate(tx - 0.036*math.sin(rz), ty + 0.038*math.cos(rz), tz + 0.028*math.sin(rx))
        sc.add("anthill", [pin, knob, fleck])

    # 5. Gleaming silver bent wire paperclips hooked cleanly across the front rubber collar (`246:BLUEHILL`)!
    for idx, (px, pz, ry, sc_clip) in enumerate(((mx + 0.030, mz + 0.325, 0.06, 1.12), (mx + 0.220, mz + 0.265, -0.42, 0.85), (mx - 0.270, mz + 0.195, 1.35, 0.72))):
        py = max(0.034, surf_y(px, pz) + 0.032)
        sc.add("anthill", _paperclip(f"bl_clip_{idx}", "item_aluminum", scale=sc_clip).rotate_xyz(rx=0.42, ry=ry).translate(px, py, pz))

    return _ground_anthill_scene(sc)


def build_redhill() -> SceneBuilder:
    """Red Team Anthill with warm clay crater, waving crimson pennant, 4 'soda' caps, giant paperclip & fork tines (`247:REDHILL`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_redhill")
    mx, mz = HILL_CRATER_X, HILL_CRATER_Z
    surf_y = _build_anthill_base(sc, soil_mat="item_soil_pink", seed=247, loam_lo=(0.82, 0.70, 0.66), loam_hi=(1.06, 0.94, 0.90), pebble_count=26)

    # 1. Bent silver spoon/pin flagpole sticking out right-rear crater rim + waving crimson streamer (`247:REDHILL`, 500 ms)!
    fx, fz = mx + 0.195, mz + 0.005
    fy = surf_y(fx, fz) + 0.008
    pole = curved_tube(
        [(fx - 0.015, fy - 0.02, fz + 0.020), (fx + 0.035, fy + 0.095, fz - 0.018), (fx + 0.075, fy + 0.185, fz - 0.055)],
        [0.013, 0.015, 0.018],
        samples_per_seg=4,
        radial_segs=12,
        name="rd_flag_pole",
        material="item_steel_dark",
    )
    pole_head = ellipsoid(0.036, 0.044, 0.016, u_segs=16, v_segs=10, name="rd_pole_head", material="item_aluminum").rotate_xyz(rx=0.25, ry=-0.45, rz=-0.35).translate(fx + 0.084, fy + 0.205, fz - 0.066)
    sc.add("anthill", [pole, pole_head])

    # Crimson pennant draping down-left across the pink clay slope toward the front-center (matching 1998 REDHILL!).
    _add_waving_flag(
        sc,
        prefix="rd",
        anchor=(fx + 0.045, fy + 0.130, fz - 0.022),
        yaw_deg=218.0,
        pitch_deg=8.0,
        roll_deg=-26.0,
        length=0.31,
        base_height=0.105,
        mat="item_flag_red",
        period_sec=0.50,
        wave_amp=0.26,
        droop=-0.022,
    )

    # 2. Four iconic crimped crimson "soda" bottle caps framing the base (east cap locked to exact 1998 tile `(bx+3, by+2)`!)
    cap_specs = (
        (mx - 0.235, mz + 0.235, 0.092, 0.36, +0.22, +0.46),
        (mx - 0.080, mz + 0.305, 0.096, 0.34, +0.16, +0.18),
        (HILL_CAP_X, HILL_CAP_Z, HILL_CAP_RAD, 0.26, -0.12, -0.26),
        (mx - 0.195, mz - 0.265, 0.086, -0.24, +0.25, +0.28),
    )
    for idx, (cx, cz, rad, rx, ry, rz) in enumerate(cap_specs):
        cy = max(HILL_CAP_Y if idx == 2 else 0.028, surf_y(cx, cz) + (0.008 if idx == 2 else 0.022))
        parts = _crimped_bottle_cap(f"rd_cap_{idx}", "item_cap_soda", radius=rad, planar_top_uv=True)
        parts.append(torus_arc(rad*0.91, 0.003, u_segs=36, v_segs=6, plane="xz",
                               name=f"rd_roll_{idx}", material="item_chrome_polished").translate(0, 0.017, 0))
        if idx == 2:
            _add_hatch_bottle_cap(sc, prefix="rd", cap_parts=parts, pos=(cx, cy, cz), rot_rad=(rx, ry, rz), radius=rad, soil_mat="item_soil_pink")
        else:
            rot_parts = [p.rotate_xyz(rx=rx, ry=ry, rz=rz) for p in parts]
            min_cap_y = min(float(p.bounds()[0][1]) for p in rot_parts)
            cy_grounded = max(cy, -min_cap_y + 0.001)
            for p in rot_parts:
                sc.add("anthill", p.translate(cx, cy_grounded, cz))

    # 3. Prominent giant shiny silver oval paperclip resting cleanly on the front-right clay slope (`247:REDHILL`)!
    px, pz = mx + 0.215, mz + 0.245
    py = max(0.024, surf_y(px, pz) + 0.022)
    clip = _paperclip("rd_paperclip", "item_aluminum", scale=1.28).rotate_xyz(rx=0.42, ry=0.68).translate(px, py, pz)
    sc.add("anthill", clip)

    # 4. Parallel silver wire fork tines sticking out of the far-left embankment above the bottle caps!
    for k, dz in enumerate((-0.028, 0.0, +0.028)):
        tx, tz = mx - 0.250 + k * 0.015, mz + 0.055 + dz
        ty = surf_y(tx, tz) + 0.020
        tine = cylinder(0.007, 0.0045, 0.175, radial_segs=8, axis="y", name=f"rd_tine_{k}", material="item_aluminum").rotate_xyz(rx=0.30, rz=-0.36).translate(tx, ty + 0.058, tz)
        sc.add("anthill", tine)

    return _ground_anthill_scene(sc)
