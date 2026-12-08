"""Team-colored back emblem patches and 360-degree overhead readability accents for Snow & Rain outfits.

Generates curved, surface-conformed heraldic shields, shoulder-flank patches, upper-shoulder
yoke strips, folded-hood accents, and exact-grid framed hood crown-to-nape racing stripes
using `weather_team_patch` (`TEAM_SLOT_PRIMARY = 1`, matte cloth) framed with contrasting trim
(`winter_jacket_fur` cream on Snow fur coats, `rain_poncho_trim` deep navy on Rain ponchos) so
every colony color reads cleanly from behind and from the 53-degree overhead gameplay camera
with zero Z-fighting and zero prop clipping.
"""
from __future__ import annotations

import math
from typing import List, Optional, Sequence, Tuple

import numpy as np

try:
    from .mesh_core import (
        DEFAULT_UV_SCALE,
        MeshPart,
        recompute_smooth_normals,
    )
except ImportError:
    from mesh_core import (  # type: ignore
        DEFAULT_UV_SCALE,
        MeshPart,
        recompute_smooth_normals,
    )


def _norm3(v: np.ndarray) -> np.ndarray:
    n = float(np.linalg.norm(v))
    return v / n if n > 1e-12 else np.array([0.0, 1.0, 0.0], dtype=np.float64)


def _make_patch_mesh(
    grid: np.ndarray,
    *,
    vertex_luma: np.ndarray,
    name: str,
    material: str,
    outward_ref: Tuple[float, float, float],
) -> MeshPart:
    """Triangulate an open `(nv, nu, 3)` curved patch grid with smooth outward normals."""
    nv, nu, _ = grid.shape
    u_len = float(np.mean(np.sum(np.linalg.norm(np.diff(grid, axis=1), axis=2), axis=1)))
    v_len = float(np.mean(np.sum(np.linalg.norm(np.diff(grid, axis=0), axis=2), axis=0)))
    us = np.linspace(0.0, max(0.05, u_len * DEFAULT_UV_SCALE), nu)
    vs = np.linspace(0.0, max(0.05, v_len * DEFAULT_UV_SCALE), nv)
    uu, vv = np.meshgrid(us, vs)
    uvs = np.column_stack([uu.reshape(-1), vv.reshape(-1)]).astype(np.float32)

    positions = grid.reshape(-1, 3).astype(np.float32)
    colors = np.repeat(np.clip(vertex_luma, 0.65, 1.0).reshape(-1, 1), 3, axis=1).astype(np.float32)
    tris: List[Tuple[int, int, int]] = []
    for r in range(nv - 1):
        b0, b1 = r * nu, (r + 1) * nu
        for c in range(nu - 1):
            a, b, d, e = b0 + c, b0 + c + 1, b1 + c + 1, b1 + c
            tris.append((a, b, d))
            tris.append((a, d, e))
    indices = np.asarray(tris, dtype=np.uint32).reshape(-1)
    # Open curved grid sheets have uniform topological winding; orient the whole sheet outward
    # as one coherent unit (avoiding per-triangle flips on flared lower cape hems).
    tri_idx = indices.reshape(-1, 3)
    p64 = positions.astype(np.float64)
    fn = np.cross(p64[tri_idx[:, 1]] - p64[tri_idx[:, 0]], p64[tri_idx[:, 2]] - p64[tri_idx[:, 0]])
    ctr = p64[tri_idx].mean(axis=1)
    ref_v = np.asarray(outward_ref, dtype=np.float64)[None, :]
    if float(np.sum(fn * (ctr - ref_v))) < 0.0:
        tri_idx = tri_idx[:, [0, 2, 1]]
        indices = tri_idx.reshape(-1).astype(np.uint32)
    normals = recompute_smooth_normals(positions, indices)
    return MeshPart(name, material, positions, normals, indices, uvs=uvs, colors=colors)


def _sample_cyl_point(rings: np.ndarray, theta_rad: float, v_frac: float) -> np.ndarray:
    """Bilinearly interpolate a point on closed-U cylindrical grid `rings[n_v, n_u, 3]`."""
    n_v, n_u, _ = rings.shape
    u_f = ((theta_rad % (2.0 * math.pi)) / (2.0 * math.pi)) * n_u
    i0 = int(math.floor(u_f)) % n_u
    i1 = (i0 + 1) % n_u
    tu = u_f - math.floor(u_f)

    vf = max(0.0, min(1.0, float(v_frac))) * (n_v - 1)
    r0 = min(n_v - 2, int(math.floor(vf)))
    r1 = r0 + 1
    tv = vf - r0

    p0 = (1.0 - tu) * rings[r0, i0] + tu * rings[r0, i1]
    p1 = (1.0 - tu) * rings[r1, i0] + tu * rings[r1, i1]
    return (1.0 - tv) * p0 + tv * p1


def _sample_cyl_point_and_normal(
    rings: np.ndarray,
    theta_rad: float,
    v_frac: float,
    z_ctr: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """Sample surface point and outward unit normal on `rings[n_v, n_u, 3]`."""
    p = _sample_cyl_point(rings, theta_rad, v_frac)
    dt = 0.04
    dv = 0.025
    du_vec = _sample_cyl_point(rings, theta_rad + dt, v_frac) - _sample_cyl_point(rings, theta_rad - dt, v_frac)
    v_lo = max(0.0, v_frac - dv)
    v_hi = min(1.0, v_frac + dv)
    dv_vec = _sample_cyl_point(rings, theta_rad, v_hi) - _sample_cyl_point(rings, theta_rad, v_lo)
    n_s = _norm3(np.cross(du_vec, dv_vec))
    z_c = float(np.interp(v_frac, np.linspace(0.0, 1.0, len(z_ctr)), z_ctr))
    rad_out = np.array([p[0], 0.0, p[2] - z_c], dtype=np.float64)
    if float(np.dot(n_s, rad_out)) < 0.0:
        n_s = -n_s
    return p, n_s


def _build_curved_patch(
    rings: np.ndarray,
    z_ctr: np.ndarray,
    *,
    theta_center_deg: float,
    half_width_deg: float,
    v_lo: float,
    v_hi: float,
    base_off: float,
    relief: float,
    nu: int,
    nv: int,
    shield_taper: float,
    name: str,
    material: str,
    outward_ref: Tuple[float, float, float],
    luma_base: float = 0.96,
    rear_tail_flare: float = 0.0,
) -> MeshPart:
    """Build a sculpted curved shield/banner patch strictly outside `rings` (zero chord-sag clipping)."""
    grid = np.empty((nv, nu, 3), dtype=np.float64)
    luma = np.empty((nv, nu), dtype=np.float64)
    su_vals = np.linspace(-1.0, 1.0, nu)
    sv_vals = np.linspace(0.0, 1.0, nv)

    for r, sv in enumerate(sv_vals):
        width_mul = 1.0 - shield_taper * ((1.0 - sv) ** 1.65)
        v_q = v_lo + sv * (v_hi - v_lo)
        sv_c = 2.0 * sv - 1.0
        for c, su in enumerate(su_vals):
            v_local = max(0.02, min(0.98, v_q - shield_taper * 0.032 * (1.0 - sv) * (1.0 - su * su)))
            th = math.radians(theta_center_deg + su * half_width_deg * width_mul)
            p = _sample_cyl_point(rings, th, v_local)
            z_c = float(np.interp(v_local, np.linspace(0.0, 1.0, len(z_ctr)), z_ctr))
            # Use horizontal radial outward vector so quilted puffer baffles never fold rows vertically in Y!
            r_out = _norm3(np.array([p[0], 0.0, p[2] - z_c], dtype=np.float64))
            edge_r = max(su * su, sv_c * sv_c)
            pillow = 1.0 - 0.42 * (edge_r * edge_r)
            tail = rear_tail_flare * ((1.0 - sv) ** 1.35) * (1.0 - 0.35 * su * su)
            grid[r, c] = p + (base_off + relief * pillow + tail) * r_out
            if tail > 0.0:
                grid[r, c, 2] -= 0.55 * tail  # extend slightly backward to peek cleanly past Fire's helmet rim
            luma[r, c] = luma_base - 0.06 * edge_r

    return _make_patch_mesh(grid, vertex_luma=luma, name=name, material=material, outward_ref=outward_ref)


def _build_framed_emblem(
    rings: np.ndarray,
    z_ctr: np.ndarray,
    *,
    theta_center_deg: float,
    half_width_deg: float,
    v_lo: float,
    v_hi: float,
    frame_pad_deg: float,
    frame_pad_v: float,
    nu_frame: int,
    nv_frame: int,
    nu_patch: int,
    nv_patch: int,
    shield_taper: float,
    scale_mul: float,
    prefix: str,
    trim_mat: str,
    outward_ref: Tuple[float, float, float],
    rear_tail_flare: float = 0.0,
) -> List[MeshPart]:
    """Build layered contrasting trim frame + proud team-colored `weather_team_patch` emblem."""
    frame = _build_curved_patch(
        rings,
        z_ctr,
        theta_center_deg=theta_center_deg,
        half_width_deg=half_width_deg + frame_pad_deg,
        v_lo=max(0.04, v_lo - frame_pad_v),
        v_hi=min(0.96, v_hi + frame_pad_v),
        base_off=0.0046 * scale_mul,
        relief=0.0042 * scale_mul,
        nu=nu_frame,
        nv=nv_frame,
        shield_taper=shield_taper,
        name=f"{prefix}_frame",
        material=trim_mat,
        outward_ref=outward_ref,
        luma_base=0.98,
        rear_tail_flare=rear_tail_flare,
    )
    patch = _build_curved_patch(
        rings,
        z_ctr,
        theta_center_deg=theta_center_deg,
        half_width_deg=half_width_deg,
        v_lo=v_lo,
        v_hi=v_hi,
        base_off=0.0088 * scale_mul,
        relief=0.0048 * scale_mul,
        nu=nu_patch,
        nv=nv_patch,
        shield_taper=shield_taper,
        name=f"{prefix}_emblem",
        material="weather_team_patch",
        outward_ref=outward_ref,
        luma_base=0.99,
        rear_tail_flare=rear_tail_flare,
    )
    return [frame, patch]


def _build_folded_hood_stripe(
    fold_ctrl: Sequence[Tuple[float, float, float]],
    fold_rads: Sequence[Tuple[float, float]],
    *,
    name: str,
    is_lod1: bool,
    outward_ref: Tuple[float, float, float],
) -> Optional[MeshPart]:
    """Build a crisp team-colored top accent band riding cleanly along the top of Fire/Swimmer's folded rain hood."""
    n_src = len(fold_ctrl)
    if n_src < 3:
        return None
    ctrl_arr = np.asarray(fold_ctrl, dtype=np.float64)
    rad_arr = np.asarray(fold_rads, dtype=np.float64)
    n_u = 4 if is_lod1 else 6
    n_v = 3
    idx_f = np.linspace(0.14 * (n_src - 1), 0.86 * (n_src - 1), n_u)
    phis = np.linspace(math.radians(34.0), math.radians(146.0), n_v)

    grid = np.empty((n_v, n_u, 3), dtype=np.float64)
    luma = np.empty((n_v, n_u), dtype=np.float64)
    for c, f in enumerate(idx_f):
        i0 = min(n_src - 2, int(math.floor(f)))
        t = f - i0
        ctr = (1.0 - t) * ctrl_arr[i0] + t * ctrl_arr[i0 + 1]
        rx, ry = (1.0 - t) * rad_arr[i0] + t * rad_arr[i0 + 1]
        tan = _norm3(ctrl_arr[min(n_src - 1, i0 + 1)] - ctrl_arr[max(0, i0)])
        up_ref = np.array([0.0, 1.0, 0.0], dtype=np.float64)
        out_v = _norm3(np.cross(tan, up_ref))
        if out_v[2] > 0.0:
            out_v = -out_v
        up_v = _norm3(np.cross(out_v, tan))
        if up_v[1] < 0.0:
            up_v = -up_v
        for r, phi in enumerate(phis):
            edge = abs(r - 1)
            off = 0.0085 if edge == 0 else 0.0052
            grid[r, c] = ctr + (rx + off) * math.cos(phi) * out_v + (ry + off) * math.sin(phi) * up_v
            luma[r, c] = 0.99 if edge == 0 else 0.93
    return _make_patch_mesh(grid, vertex_luma=luma, name=name, material="weather_team_patch", outward_ref=outward_ref)


def build_body_team_emblems(
    rings: np.ndarray,
    z_ctr: np.ndarray,
    *,
    ant_class: str,
    is_combat: bool,
    has_head_hood: bool,
    outfit_kind: str,
    is_lod1: bool,
    outward_ref: Tuple[float, float, float],
    folded_hood_ctrl: Optional[Sequence[Tuple[float, float, float]]] = None,
    folded_hood_rads: Optional[Sequence[Tuple[float, float]]] = None,
) -> List[MeshPart]:
    """Build per-class framed back emblem patches & upper-shoulder readability bands on winter/rain torso."""
    trim_mat = "winter_jacket_fur" if outfit_kind == "winter" else "rain_poncho_trim"
    pre = "winter_back" if outfit_kind == "winter" else "rain_back"
    sc = 1.45 if is_combat else 1.0
    parts: List[MeshPart] = []

    if ant_class in ("worker", "fire", "thief"):
        is_fire = ant_class == "fire"
        hw = 35.0 if is_fire else (31.0 if ant_class == "worker" else 28.0)
        # Fire's yellow helmet overhangs the upper back at 53 deg: seat Fire's framed shield lower
        # with a gentle rear cape-tail flare so it peeks unmistakably below the yellow helmet brim!
        v_lo = 0.08 if is_fire else (0.26 if outfit_kind == "winter" else 0.28)
        v_hi = 0.58 if is_fire else (0.78 if outfit_kind == "winter" else 0.80)
        tail_flare = (0.022 if outfit_kind == "winter" else 0.020) if is_fire else 0.0
        nu, nv = (4, 4) if is_lod1 else (5, 5)
        parts.extend(
            _build_framed_emblem(
                rings,
                z_ctr,
                theta_center_deg=180.0,
                half_width_deg=hw,
                v_lo=v_lo,
                v_hi=v_hi,
                frame_pad_deg=7.5,
                frame_pad_v=0.052,
                nu_frame=nu,
                nv_frame=nv,
                nu_patch=nu,
                nv_patch=nv,
                shield_taper=0.22 if is_fire else 0.32,
                scale_mul=sc,
                prefix=pre,
                trim_mat=trim_mat,
                outward_ref=outward_ref,
                rear_tail_flare=tail_flare,
            )
        )
        if not has_head_hood:
            for sign, tag in ((+1.0, "l"), (-1.0, "r")):
                parts.append(
                    _build_curved_patch(
                        rings,
                        z_ctr,
                        theta_center_deg=sign * 94.0,
                        half_width_deg=26.0,
                        v_lo=0.76,
                        v_hi=0.94,
                        base_off=0.0055,
                        relief=0.0050,
                        nu=3,
                        nv=3,
                        shield_taper=0.0,
                        name=f"{pre}_shoulder_{tag}",
                        material="weather_team_patch",
                        outward_ref=outward_ref,
                    )
                )
    elif ant_class == "combat":
        # Upper-back crest below tucked collar + twin broad upper-shoulder-blade panels clear of X-straps!
        nu_c = 3 if is_lod1 else 4
        v_crest_lo = 0.54 if outfit_kind == "winter" else 0.64
        v_crest_hi = 0.74 if outfit_kind == "winter" else 0.84
        parts.extend(
            _build_framed_emblem(
                rings,
                z_ctr,
                theta_center_deg=180.0,
                half_width_deg=20.0,
                v_lo=v_crest_lo,
                v_hi=v_crest_hi,
                frame_pad_deg=5.5,
                frame_pad_v=0.040,
                nu_frame=nu_c,
                nv_frame=3,
                nu_patch=nu_c,
                nv_patch=3,
                shield_taper=0.24,
                scale_mul=sc,
                prefix=pre,
                trim_mat=trim_mat,
                outward_ref=outward_ref,
            )
        )
        for sign, tag in ((+1.0, "l"), (-1.0, "r")):
            parts.extend(
                _build_framed_emblem(
                    rings,
                    z_ctr,
                    theta_center_deg=sign * 114.0,
                    half_width_deg=16.0,
                    v_lo=0.44 if outfit_kind == "winter" else 0.52,
                    v_hi=0.82 if outfit_kind == "winter" else 0.86,
                    frame_pad_deg=4.5,
                    frame_pad_v=0.038,
                    nu_frame=3,
                    nv_frame=3,
                    nu_patch=3,
                    nv_patch=3,
                    shield_taper=0.16,
                    scale_mul=sc,
                    prefix=f"{pre}_flank_{tag}",
                    trim_mat=trim_mat,
                    outward_ref=outward_ref,
                )
            )
    elif ant_class == "bomber":
        # Bomber pack covers abs(theta) >= 131 deg: place twin shoulder-flank patches cleanly at +-105 deg!
        # Keep lean (3x3 patches, 32 tris total across winter+rain) so Bomber LOD0 stays cleanly < 52,000 tris.
        for sign, tag in ((+1.0, "l"), (-1.0, "r")):
            parts.append(
                _build_curved_patch(
                    rings,
                    z_ctr,
                    theta_center_deg=sign * 105.0,
                    half_width_deg=17.0,
                    v_lo=0.44,
                    v_hi=0.84,
                    base_off=0.0052,
                    relief=0.0052,
                    nu=3,
                    nv=3,
                    shield_taper=0.18,
                    name=f"{pre}_flank_{tag}_emblem",
                    material="weather_team_patch",
                    outward_ref=outward_ref,
                )
            )
    elif ant_class == "swimmer":
        # Scuba tank covers abs(theta) >= 157 deg: place twin bold framed shoulder-flank emblems at +-121 deg!
        nu_s = 3 if is_lod1 else 4
        for sign, tag in ((+1.0, "l"), (-1.0, "r")):
            parts.extend(
                _build_framed_emblem(
                    rings,
                    z_ctr,
                    theta_center_deg=sign * 121.0,
                    half_width_deg=19.0,
                    v_lo=0.32,
                    v_hi=0.82,
                    frame_pad_deg=5.2,
                    frame_pad_v=0.044,
                    nu_frame=nu_s,
                    nv_frame=nu_s,
                    nu_patch=nu_s,
                    nv_patch=nu_s,
                    shield_taper=0.22,
                    scale_mul=sc,
                    prefix=f"{pre}_flank_{tag}",
                    trim_mat=trim_mat,
                    outward_ref=outward_ref,
                )
            )
            parts.append(
                _build_curved_patch(
                    rings,
                    z_ctr,
                    theta_center_deg=sign * 82.0,
                    half_width_deg=23.0,
                    v_lo=0.76,
                    v_hi=0.94,
                    base_off=0.0055,
                    relief=0.0048,
                    nu=3,
                    nv=3,
                    shield_taper=0.0,
                    name=f"{pre}_shoulder_{tag}",
                    material="weather_team_patch",
                    outward_ref=outward_ref,
                )
            )

    if outfit_kind == "rain" and not has_head_hood and folded_hood_ctrl and folded_hood_rads:
        f_stripe = _build_folded_hood_stripe(
            folded_hood_ctrl,
            folded_hood_rads,
            name="rain_folded_hood_team_stripe",
            is_lod1=is_lod1,
            outward_ref=outward_ref,
        )
        if f_stripe is not None:
            parts.append(f_stripe)

    return parts


def _hood_vertex_normals(rings: np.ndarray, hc: np.ndarray) -> np.ndarray:
    """Compute exact outward unit surface normals at every `(r, c)` vertex of hood grid `rings[n_v, n_u, 3]`."""
    n_v, n_u, _ = rings.shape
    norms = np.empty_like(rings)
    for r in range(n_v):
        r0 = max(0, r - 1)
        r1 = min(n_v - 1, r + 1)
        for c in range(n_u):
            c0 = max(0, c - 1)
            c1 = min(n_u - 1, c + 1)
            du = rings[r, c1] - rings[r, c0]
            dv = rings[r1, c] - rings[r0, c]
            n = _norm3(np.cross(du, dv))
            if float(np.dot(n, rings[r, c] - hc)) < 0.0:
                n = -n
            norms[r, c] = n
    return norms


def _sample_hood_row_col(arr: np.ndarray, row_f: float, col_f: float) -> np.ndarray:
    """Exact bilinear sample along hood grid edges (zero chord sag when preserving integer ridge rows/cols)."""
    n_v, n_u, _ = arr.shape
    r0 = min(n_v - 2, max(0, int(math.floor(row_f))))
    c0 = min(n_u - 2, max(0, int(math.floor(col_f))))
    tr = max(0.0, min(1.0, row_f - r0))
    tc = max(0.0, min(1.0, col_f - c0))
    p0 = (1.0 - tc) * arr[r0, c0] + tc * arr[r0, c0 + 1]
    p1 = (1.0 - tc) * arr[r0 + 1, c0] + tc * arr[r0 + 1, c0 + 1]
    return (1.0 - tr) * p0 + tr * p1


def build_hood_crown_stripe(
    rings: np.ndarray,
    us: np.ndarray,
    vs: np.ndarray,
    hc: np.ndarray,
    *,
    outfit_kind: str,
    ant_class: str,
    is_combat: bool,
    is_lod1: bool,
) -> List[MeshPart]:
    """Build an exact-grid framed dorsal hood crown-to-nape team stripe (100% zero dome clipping!).

    Aligns 1:1 with every source hood dome row `r = 1 .. n_v-2` and preserves every interior
    column ridge vertex (`mid-1, mid, mid+1`) so straight patch triangles stay strictly parallel
    to and strictly outside the underlying hood dome triangles across every quilted rib and curve.
    """
    _ = (us, vs)
    n_v_src, n_u_src, _ = rings.shape
    norms = _hood_vertex_normals(rings, hc)
    sc = 1.35 if is_combat else 1.0
    trim_mat = "winter_jacket_fur" if outfit_kind == "winter" else "rain_poncho_trim"
    pre = "winter_hood_crown" if outfit_kind == "winter" else "rain_hood_crown"
    hc_tup = tuple(float(x) for x in hc)

    # Exact row list preserving EVERY interior source row from just behind visor/ruff (`r=1`) to nape (`n_v-2`).
    if n_v_src <= 4:
        row_coords = [0.65, 1.0, 2.0, 2.55]
    elif n_v_src == 5:
        row_coords = [1.0, 2.0, 3.0, 3.55]
    else:
        row_coords = [float(r) for r in range(1, n_v_src - 1)]

    # Exact ridge-preserving column coordinates for the bold center team stripe + flanking trim border strips.
    # Zero coplanar overlap under the center team stripe -> half the triangles & razor-crisp edges!
    if n_u_src >= 15:
        mid = float(n_u_src // 2)
        if ant_class == "bomber":
            stripe_cols = [mid - 1.0, mid, mid + 1.0]
            left_trim_cols = [mid - 1.65, mid - 0.92]
            right_trim_cols = [mid + 0.92, mid + 1.65]
        else:
            stripe_cols = [mid - 1.35, mid - 1.0, mid, mid + 1.0, mid + 1.35]
            left_trim_cols = [mid - 1.88, mid - 1.25]
            right_trim_cols = [mid + 1.25, mid + 1.88]
    elif n_u_src % 2 == 1:
        mid = float(n_u_src // 2)
        stripe_cols = [mid - 1.0, mid, mid + 1.0]
        left_trim_cols = [mid - 1.38, mid - 0.92] if not is_lod1 else []
        right_trim_cols = [mid + 0.92, mid + 1.38] if not is_lod1 else []
    else:
        # Even LOD1 grid (n_u=10): center straddles cols 4 and 5
        c_l, c_r = float(n_u_src // 2 - 1), float(n_u_src // 2)
        stripe_cols = [c_l - 0.42, c_l, c_r, c_r + 0.42]
        left_trim_cols = []
        right_trim_cols = []

    def _build_band(col_coords: Sequence[float], offset_out: float, name: str, material: str, luma_hi: float) -> MeshPart:
        nv, nu = len(row_coords), len(col_coords)
        grid = np.empty((nv, nu, 3), dtype=np.float64)
        luma = np.empty((nv, nu), dtype=np.float64)
        for ri, rf in enumerate(row_coords):
            for ci, cf in enumerate(col_coords):
                p = _sample_hood_row_col(rings, rf, cf)
                n = _norm3(_sample_hood_row_col(norms, rf, cf))
                grid[ri, ci] = p + offset_out * n
                edge_f = abs(2.0 * (ci / max(1, nu - 1)) - 1.0)
                luma[ri, ci] = luma_hi - 0.05 * edge_f
        return _make_patch_mesh(grid, vertex_luma=luma, name=name, material=material, outward_ref=hc_tup)

    parts: List[MeshPart] = [
        _build_band(stripe_cols, 0.0155 * sc, f"{pre}_stripe", "weather_team_patch", 0.99)
    ]
    if left_trim_cols and right_trim_cols:
        parts.append(_build_band(left_trim_cols, 0.0110 * sc, f"{pre}_trim_l", trim_mat, 0.98))
        parts.append(_build_band(right_trim_cols, 0.0110 * sc, f"{pre}_trim_r", trim_mat, 0.98))
    return parts


__all__ = ["build_body_team_emblems", "build_hood_crown_stripe"]
