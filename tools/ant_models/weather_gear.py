"""Procedural 3D Snow Winter Fur Jackets (`weather_winter_*`) and Rain Storm Ponchos (`weather_rain_*`).

Fits bespoke warm chestnut/espresso shearling fur coats (with thick warm-cream shearling fur
collars, fur-trimmed tucked hood rolls, front zippers, angled pockets, plush fur hems, and
articulated puffy fur sleeves + cuffs) and classic matte-satin golden-yellow fisherman's rain
ponchos (with contrasting deep-navy sealed hem bands, raglan shoulder piping, front snap
plackets, and pulled-up or folded-down hoods) onto all 6 ant classes across `showcase`,
`lod0`, and `lod1`.

Rigging invariant:
  - `weather_winter_body` and `weather_rain_body` are parented directly to `"body"` with
    identity transform so they live in `"body"`'s exact local space and animate 100% locked
    to every clip with zero drift.
  - `weather_winter_arm_l` / `weather_winter_arm_r` are parented to `"arm_left"` / `"arm_right"`
    with identity transform.
  - `weather_rain_head` (Worker, Bomber, Thief, Combat) is parented to `"head"` with identity
    transform; Fire and Swimmer wear a folded back-neck hood roll on `weather_rain_body` so
    their iconic yellow `'A'` fireman helmet and scuba mask/snorkel stay 100% unobstructed.
"""
from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Dict, List, Optional, Sequence, Tuple

import numpy as np

try:
    from .mesh_core import (
        DEFAULT_UV_SCALE,
        MeshPart,
        SceneBuilder,
        _mirrored_theta_u,
        ellipsoid,
        ensure_outward_winding,
        get_lod,
        recompute_smooth_normals,
        rounded_box,
        sphere,
        swept_tube,
    )
    from .weather_emblems import build_body_team_emblems, build_hood_crown_stripe
except ImportError:
    from mesh_core import (  # type: ignore
        DEFAULT_UV_SCALE,
        MeshPart,
        SceneBuilder,
        _mirrored_theta_u,
        ellipsoid,
        ensure_outward_winding,
        get_lod,
        recompute_smooth_normals,
        rounded_box,
        sphere,
        swept_tube,
    )
    from weather_emblems import build_body_team_emblems, build_hood_crown_stripe  # type: ignore


# ---------------------------------------------------------------------------
# Vectorized geometry & ray-casting helpers
# ---------------------------------------------------------------------------

def _collect_tris(parts: Sequence[MeshPart]) -> np.ndarray:
    """Return `(M, 3, 3)` float64 triangle vertex array for a sequence of MeshParts."""
    chunks: List[np.ndarray] = []
    for p in parts:
        if len(p.indices) == 0:
            continue
        idx = p.indices.reshape(-1, 3)
        chunks.append(p.positions.astype(np.float64)[idx])
    if not chunks:
        return np.zeros((0, 3, 3), dtype=np.float64)
    return np.vstack(chunks)


def _node_tris_in_frame(
    scene: SceneBuilder,
    node_name: str,
    target_frame_node: str,
    *,
    part_names: Optional[Sequence[str]] = None,
    exclude_prefixes: Sequence[str] = (),
) -> np.ndarray:
    """Transform `node_name`'s triangles into `target_frame_node`'s local coordinate space."""
    parts = scene.get_node(node_name)
    if not parts:
        return np.zeros((0, 3, 3), dtype=np.float64)
    xf = scene.get_node_transform(node_name)
    if xf is not None and max(abs(float(c)) for c in xf.scale) < 1e-3:
        return np.zeros((0, 3, 3), dtype=np.float64)

    sel: List[MeshPart] = []
    for p in parts:
        if part_names is not None and p.name not in part_names:
            continue
        if exclude_prefixes and any(p.name.startswith(pre) for pre in exclude_prefixes):
            continue
        sel.append(p)
    if not sel:
        return np.zeros((0, 3, 3), dtype=np.float64)

    m_src = scene.get_world_matrix(node_name)
    m_tgt = scene.get_world_matrix(target_frame_node)
    m_src = np.eye(4, dtype=np.float64) if m_src is None else m_src
    m_tgt = np.eye(4, dtype=np.float64) if m_tgt is None else m_tgt
    m_rel = np.linalg.inv(m_tgt) @ m_src

    chunks: List[np.ndarray] = []
    for p in sel:
        if len(p.indices) == 0:
            continue
        pos = p.positions.astype(np.float64) @ m_rel[:3, :3].T + m_rel[:3, 3]
        chunks.append(pos[p.indices.reshape(-1, 3)])
    if not chunks:
        return np.zeros((0, 3, 3), dtype=np.float64)
    return np.vstack(chunks)


def _raycast_t(
    tris: np.ndarray,
    origins: np.ndarray,
    dirs: np.ndarray,
    *,
    mode: str = "max",
    t_min: float = 0.005,
    t_max: float = 1.5,
    fallback: float = 0.06,
) -> np.ndarray:
    """Vectorized Moller-Trumbore ray cast returning farthest (`max`) or nearest (`min`) hit per ray."""
    n_rays = len(origins)
    out = np.full(n_rays, float(fallback), dtype=np.float64)
    if len(tris) == 0 or n_rays == 0:
        return out
    v0 = tris[:, 0, :]
    e1, e2 = tris[:, 1, :] - v0, tris[:, 2, :] - v0
    tri_min_y, tri_max_y = np.min(tris[:, :, 1], axis=1), np.max(tris[:, :, 1], axis=1)
    want_min = mode == "min"
    for i in range(n_rays):
        orig, d = origins[i], dirs[i]
        if abs(float(d[1])) < 1e-4:
            y = float(orig[1])
            mask = (tri_min_y <= y + 1e-4) & (tri_max_y >= y - 1e-4)
            if not np.any(mask):
                continue
            v0_m, e1_m, e2_m = v0[mask], e1[mask], e2[mask]
        else:
            v0_m, e1_m, e2_m = v0, e1, e2
        h = np.cross(d[None, :], e2_m)
        det = np.einsum("ij,ij->i", e1_m, h)
        ok = np.abs(det) > 1e-10
        if not np.any(ok):
            continue
        inv_d = np.where(ok, 1.0 / np.where(ok, det, 1.0), 0.0)
        tv = orig[None, :] - v0_m
        u = inv_d * np.einsum("ij,ij->i", tv, h)
        qv = np.cross(tv, e1_m)
        v = inv_d * (qv @ d)
        t = inv_d * np.einsum("ij,ij->i", e2_m, qv)
        hit = ok & (u >= -1e-5) & (v >= -1e-5) & (u + v <= 1.0 + 1e-5) & (t >= t_min) & (t <= t_max)
        if np.any(hit):
            out[i] = float(np.min(t[hit]) if want_min else np.max(t[hit]))
    return out


def _raycast_max_t(tris: np.ndarray, origins: np.ndarray, dirs: np.ndarray, *, t_min: float = 0.005, t_max: float = 1.5, fallback: float = 0.06) -> np.ndarray:
    return _raycast_t(tris, origins, dirs, mode="max", t_min=t_min, t_max=t_max, fallback=fallback)


def _raycast_min_t(tris: np.ndarray, origins: np.ndarray, dirs: np.ndarray, *, t_min: float = 0.01, t_max: float = 1.5) -> np.ndarray:
    return _raycast_t(tris, origins, dirs, mode="min", t_min=t_min, t_max=t_max, fallback=math.inf)


def _angle_diff(a: np.ndarray, b: float) -> np.ndarray:
    """Signed angular difference wrapped to `[-pi, +pi]`."""
    return (a - b + math.pi) % (2.0 * math.pi) - math.pi


def _smoothstep(edge0: float, edge1: float, val: np.ndarray) -> np.ndarray:
    t = np.clip((val - edge0) / max(1e-8, edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _normalize(v: np.ndarray, fallback: Tuple[float, float, float] = (0.0, 1.0, 0.0)) -> np.ndarray:
    n = float(np.linalg.norm(v))
    if n > 1e-10:
        return v / n
    fb = np.asarray(fallback, dtype=np.float64)
    return fb / float(np.linalg.norm(fb))


def _make_grid_mesh(
    rings: np.ndarray,
    *,
    closed_u: bool,
    name: str,
    material: str,
    cap_bottom: bool = False,
    cap_top: bool = False,
    vertex_luma: Optional[np.ndarray] = None,
    uv_scale: float = DEFAULT_UV_SCALE,
    outward_ref: Optional[Tuple[float, float, float]] = None,
) -> MeshPart:
    """Build a clean smooth triangle mesh from `(n_v, n_u, 3)` ring points."""
    n_v, n_u, _ = rings.shape
    if n_v < 2 or n_u < 3:
        raise ValueError(f"Grid mesh {name!r} needs >= 2 rings and >= 3 columns, got {rings.shape}")

    mean_r = float(np.mean(np.linalg.norm(rings[:, :, [0, 2]] - rings[:, :, [0, 2]].mean(axis=1, keepdims=True), axis=2)))
    if closed_u:
        thetas = np.linspace(0.0, 2.0 * math.pi, n_u, endpoint=False)
        u_row = _mirrored_theta_u(thetas, 2.0 * math.pi * max(0.04, mean_r), uv_scale=uv_scale)
    else:
        seg_u = np.linalg.norm(rings[n_v // 2, 1:] - rings[n_v // 2, :-1], axis=1)
        u_row = (np.concatenate([[0.0], np.cumsum(seg_u)]) * uv_scale).astype(np.float32)

    v_vals = np.zeros(n_v, dtype=np.float32)
    for r in range(1, n_v):
        v_vals[r] = v_vals[r - 1] + float(np.mean(np.linalg.norm(rings[r] - rings[r - 1], axis=1)) * uv_scale)

    pos_blocks: List[np.ndarray] = [rings.reshape(-1, 3)]
    uv_grid = np.empty((n_v, n_u, 2), dtype=np.float32)
    uv_grid[:, :, 0] = u_row[None, :]
    uv_grid[:, :, 1] = v_vals[:, None]
    uv_blocks: List[np.ndarray] = [uv_grid.reshape(-1, 2)]

    if vertex_luma is not None:
        lum = np.clip(np.asarray(vertex_luma, dtype=np.float32).reshape(n_v, n_u), 0.35, 1.0)
        col_blocks: List[np.ndarray] = [np.repeat(lum.reshape(-1, 1), 3, axis=1)]
    else:
        col_blocks = [np.ones((n_v * n_u, 3), dtype=np.float32)]

    tris: List[Tuple[int, int, int]] = []
    u_iters = n_u if closed_u else (n_u - 1)
    for r in range(n_v - 1):
        b0 = r * n_u
        b1 = (r + 1) * n_u
        for i in range(u_iters):
            ni = (i + 1) % n_u
            tris.append((b0 + i, b0 + ni, b1 + ni))
            tris.append((b0 + i, b1 + ni, b1 + i))

    if cap_bottom and closed_u:
        c_idx = n_v * n_u
        ctr_bot = rings[0].mean(axis=0, keepdims=True)
        pos_blocks.append(ctr_bot)
        uv_blocks.append(np.array([[float(u_row.mean()), float(v_vals[0])]], dtype=np.float32))
        b_lum = float(col_blocks[0][:n_u, 0].mean())
        col_blocks.append(np.full((1, 3), b_lum, dtype=np.float32))
        for i in range(n_u):
            ni = (i + 1) % n_u
            tris.append((c_idx, ni, i))

    if cap_top and closed_u:
        c_idx = sum(len(b) for b in pos_blocks)
        ctr_top = rings[-1].mean(axis=0, keepdims=True)
        pos_blocks.append(ctr_top)
        uv_blocks.append(np.array([[float(u_row.mean()), float(v_vals[-1])]], dtype=np.float32))
        t_lum = float(col_blocks[0][(n_v - 1) * n_u : n_v * n_u, 0].mean())
        col_blocks.append(np.full((1, 3), t_lum, dtype=np.float32))
        b_last = (n_v - 1) * n_u
        for i in range(n_u):
            ni = (i + 1) % n_u
            tris.append((c_idx, b_last + i, b_last + ni))

    positions = np.vstack(pos_blocks).astype(np.float32)
    uvs = np.vstack(uv_blocks).astype(np.float32)
    colors = np.vstack(col_blocks).astype(np.float32)
    indices = np.asarray(tris, dtype=np.uint32).reshape(-1)
    ref = outward_ref if outward_ref is not None else tuple(float(c) for c in (0.5 * (positions.min(axis=0) + positions.max(axis=0))))
    indices = ensure_outward_winding(positions, indices, reference_center=ref)
    normals = recompute_smooth_normals(positions, indices)
    return MeshPart(name, material, positions, normals, indices, uvs=uvs, colors=colors)


# ---------------------------------------------------------------------------
# Per-class tailoring presets
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class _ClassProfile:
    ant_class: str
    is_combat: bool = False
    # Winter jacket torso tuning
    y_bot_frac: float = 0.17
    y_top_frac: float = 0.97
    n_baffles: int = 4
    jacket_clear: float = 0.015
    baffle_puff: float = 0.021
    yoke_frac: float = 0.72
    rear_recess_angle_deg: float = 180.0
    rear_recess_max_add: float = 0.005
    right_hip_recess: bool = False
    right_hip_theta_deg: float = -100.0
    right_hip_width_deg: float = 40.0
    tucked_hood_scale: float = 1.0
    collar_y_boost: float = 0.006
    has_winter_head_hood: bool = False
    # Rain poncho tuning (monotonic A-line bell flare!)
    poncho_y_bot_frac: float = 0.14
    poncho_y_top_frac: float = 0.98
    poncho_neck_add: float = 0.018
    poncho_shoulder_add: float = 0.028
    poncho_hem_flare: float = 0.068
    poncho_rear_flare_boost: float = 0.0
    poncho_folds: int = 8
    poncho_fold_amp: float = 0.012
    poncho_arm_notch_lift: float = 0.044
    poncho_rear_cut_angle_deg: float = 180.0
    poncho_rear_cut_lift: float = 0.0
    poncho_front_v_open: bool = False
    # Rain hood tuning
    has_head_hood: bool = True
    hood_front_z_cut: float = 0.048
    hood_top_z_peak: float = 0.135
    hood_clear: float = 0.017
    hood_left_notch_bandana: bool = False
    hood_clear_goggles: bool = False


_PROFILES: Dict[str, _ClassProfile] = {
    "worker": _ClassProfile(
        ant_class="worker", y_bot_frac=0.14, y_top_frac=0.97, n_baffles=4, jacket_clear=0.025, baffle_puff=0.029,
        has_winter_head_hood=True, poncho_y_bot_frac=0.14, poncho_shoulder_add=0.030, poncho_hem_flare=0.070,
        poncho_folds=8, poncho_fold_amp=0.012, has_head_hood=True, hood_front_z_cut=0.052, hood_top_z_peak=0.140,
        hood_clear=0.016,
    ),
    "combat": _ClassProfile(
        ant_class="combat", is_combat=True, y_bot_frac=0.20, y_top_frac=0.95, n_baffles=5, jacket_clear=0.018,
        baffle_puff=0.028, yoke_frac=0.74, tucked_hood_scale=1.12, collar_y_boost=0.006, has_winter_head_hood=False,
        poncho_y_bot_frac=0.19, poncho_y_top_frac=0.96, poncho_neck_add=0.032, poncho_shoulder_add=0.076,
        poncho_hem_flare=0.134, poncho_folds=8, poncho_fold_amp=0.020, poncho_arm_notch_lift=0.102,
        poncho_front_v_open=True, has_head_hood=True, hood_front_z_cut=0.056, hood_top_z_peak=0.155, hood_clear=0.023,
    ),
    "bomber": _ClassProfile(
        ant_class="bomber", y_bot_frac=0.15, y_top_frac=0.97, n_baffles=4, jacket_clear=0.022, baffle_puff=0.026,
        rear_recess_angle_deg=120.0, rear_recess_max_add=0.005, has_winter_head_hood=True, poncho_y_bot_frac=0.16,
        poncho_shoulder_add=0.026, poncho_hem_flare=0.062, poncho_folds=8, poncho_fold_amp=0.011,
        poncho_rear_cut_angle_deg=116.0, poncho_rear_cut_lift=0.092, has_head_hood=True, hood_front_z_cut=0.036,
        hood_top_z_peak=0.125, hood_clear=0.017, hood_clear_goggles=True,
    ),
    "fire": _ClassProfile(
        ant_class="fire", y_bot_frac=0.12, y_top_frac=0.96, n_baffles=4, jacket_clear=0.026, baffle_puff=0.030,
        right_hip_recess=True, right_hip_theta_deg=-96.0, right_hip_width_deg=42.0, tucked_hood_scale=1.32,
        collar_y_boost=0.002, has_winter_head_hood=False, poncho_y_bot_frac=0.12, poncho_shoulder_add=0.048,
        poncho_hem_flare=0.108, poncho_rear_flare_boost=0.034, poncho_folds=8, poncho_fold_amp=0.013,
        has_head_hood=False,
    ),
    "thief": _ClassProfile(
        ant_class="thief", y_bot_frac=0.15, y_top_frac=0.97, n_baffles=4, jacket_clear=0.022, baffle_puff=0.026,
        right_hip_recess=True, right_hip_theta_deg=-130.0, right_hip_width_deg=46.0, has_winter_head_hood=True,
        poncho_y_bot_frac=0.17, poncho_shoulder_add=0.025, poncho_hem_flare=0.058, poncho_folds=8,
        poncho_fold_amp=0.010, has_head_hood=True, hood_front_z_cut=0.038, hood_top_z_peak=0.120,
        hood_clear=0.017, hood_left_notch_bandana=True,
    ),
    "swimmer": _ClassProfile(
        ant_class="swimmer", y_bot_frac=0.15, y_top_frac=0.96, n_baffles=4, jacket_clear=0.026, baffle_puff=0.030,
        rear_recess_angle_deg=134.0, rear_recess_max_add=0.005, tucked_hood_scale=0.92, collar_y_boost=0.008,
        has_winter_head_hood=True, poncho_y_bot_frac=0.16, poncho_shoulder_add=0.028, poncho_hem_flare=0.064,
        poncho_folds=8, poncho_fold_amp=0.011, poncho_rear_cut_angle_deg=132.0, poncho_rear_cut_lift=0.082,
        has_head_hood=False, hood_front_z_cut=0.026, hood_top_z_peak=0.118, hood_clear=0.017,
        hood_left_notch_bandana=True, hood_clear_goggles=True,
    ),
}


# ---------------------------------------------------------------------------
# Torso profiling (exact ray-cast against actual ant thorax meshes)
# ---------------------------------------------------------------------------

def _collect_torso_tris(scene: SceneBuilder, prof: _ClassProfile) -> Tuple[np.ndarray, Tuple[float, float], np.ndarray]:
    """Return `(torso_tris, (y_min, y_max), z_center_fn_coeffs)` in `body`-local space."""
    body_parts = scene.get_node("body")
    if prof.is_combat:
        keep = {
            "thorax_core", "dorsal_carapace", "barrel_chest",
            "pectoral_plate_left", "pectoral_plate_right",
            "ab_plate_0", "ab_plate_1", "pelvis_core",
        }
        sel = [p for p in body_parts if p.name in keep]
    else:
        sel = [p for p in body_parts if p.name in ("thorax_core", "chest_plate")]
    if not sel:
        sel = list(body_parts)
    tris = _collect_tris(sel)
    pts = tris.reshape(-1, 3)
    y_min = float(pts[:, 1].min())
    y_max = float(pts[:, 1].max())
    y_lo_band = pts[pts[:, 1] < y_min + 0.35 * (y_max - y_min)]
    y_hi_band = pts[pts[:, 1] > y_min + 0.65 * (y_max - y_min)]
    z_lo = float(0.5 * (y_lo_band[:, 2].min() + y_lo_band[:, 2].max())) if len(y_lo_band) else 0.0
    z_hi = float(0.5 * (y_hi_band[:, 2].min() + y_hi_band[:, 2].max())) if len(y_hi_band) else 0.0
    y_lo_c = y_min + 0.20 * (y_max - y_min)
    y_hi_c = y_min + 0.80 * (y_max - y_min)
    slope = (z_hi - z_lo) / max(1e-6, y_hi_c - y_lo_c)
    z_coeffs = np.array([slope, z_lo - slope * y_lo_c], dtype=np.float64)
    return tris, (y_min, y_max), z_coeffs


def _sample_torso_grid(
    torso_tris: np.ndarray,
    ys: np.ndarray,
    thetas: np.ndarray,
    z_coeffs: np.ndarray,
    *,
    fallback_r: float = 0.06,
) -> Tuple[np.ndarray, np.ndarray]:
    """Sample exact radial envelope `radii[n_v, n_u]` and centerline `z_ctr[n_v]`."""
    n_v, n_u = len(ys), len(thetas)
    z_ctr = z_coeffs[0] * ys + z_coeffs[1]
    sin_t, cos_t = np.sin(thetas), np.cos(thetas)
    origins = np.zeros((n_v * n_u, 3), dtype=np.float64)
    dirs = np.zeros((n_v * n_u, 3), dtype=np.float64)
    for r in range(n_v):
        sl = slice(r * n_u, (r + 1) * n_u)
        origins[sl, 1] = ys[r]
        origins[sl, 2] = z_ctr[r]
        dirs[sl, 0] = sin_t
        dirs[sl, 2] = cos_t

    raw = _raycast_max_t(torso_tris, origins, dirs, t_min=0.008, t_max=0.60, fallback=fallback_r)
    radii = raw.reshape(n_v, n_u)
    chord = 1.0 / math.cos(math.pi / max(6, n_u))
    for _ in range(2):
        sm = 0.22 * np.roll(radii, 1, axis=1) + 0.56 * radii + 0.22 * np.roll(radii, -1, axis=1)
        radii = np.maximum(radii, sm)
    return radii * chord, z_ctr


def _neck_ring_info(scene: SceneBuilder, prof: _ClassProfile, y_top: float, z_top: float) -> Tuple[float, float, float, float]:
    """Return `(neck_y, neck_z, neck_rx, neck_rz)` in `body`-local space."""
    body_parts = scene.get_node("body")
    if prof.is_combat:
        nk = [p for p in body_parts if p.name in ("neck_collar", "neck_band")]
        if nk:
            pts = np.vstack([p.positions.astype(np.float64) for p in nk])
            ny = float(np.percentile(pts[:, 1], 56)) + prof.collar_y_boost
            nz = float(0.5 * (pts[:, 2].min() + pts[:, 2].max())) - 0.012
            nrx = 0.5 * float(pts[:, 0].max() - pts[:, 0].min()) + 0.036
            nrz = 0.5 * float(pts[:, 2].max() - pts[:, 2].min()) * 0.90 + 0.024
            return ny, nz, nrx, nrz
    nk = [p for p in body_parts if p.name in ("neck_collar", "neck_joint")]
    if nk:
        pts = np.vstack([p.positions.astype(np.float64) for p in nk])
        ny = y_top + prof.collar_y_boost
        nz = float(0.5 * (pts[:, 2].min() + pts[:, 2].max()))
        nrx = max(0.058, 0.5 * float(pts[:, 0].max() - pts[:, 0].min()) + 0.016)
        nrz = max(0.056, 0.5 * float(pts[:, 2].max() - pts[:, 2].min()) + 0.014)
        return ny, nz, nrx, nrz
    return y_top + 0.008, z_top, 0.062, 0.060


# ---------------------------------------------------------------------------
# 1. Snow Winter Jacket (`weather_winter_body`, `weather_winter_arm_l/r`)
# ---------------------------------------------------------------------------

def _build_winter_jacket_body(scene: SceneBuilder, prof: _ClassProfile) -> List[MeshPart]:
    """Build plush quilted alpine puffer torso, shoulder yoke, lush shearling fur collar/hem, zipper & pockets."""
    lod = get_lod()
    is_lod1 = lod == "lod1"
    torso_tris, (y_min, y_max), z_coeffs = _collect_torso_tris(scene, prof)
    h_span = max(0.10, y_max - y_min)
    y_bot = y_min + prof.y_bot_frac * h_span
    y_top = y_min + prof.y_top_frac * h_span

    n_u = 10 if is_lod1 else 18
    n_lower_baffles = max(2, prof.n_baffles - 1)
    rings_per_baffle = 2 if is_lod1 else 3
    n_v_lower = n_lower_baffles * rings_per_baffle + 1
    n_v_yoke = 2 if is_lod1 else 3

    y_yoke = y_bot + prof.yoke_frac * (y_top - y_bot)
    ys_lower = np.linspace(y_bot, y_yoke, n_v_lower)
    ys_yoke = np.linspace(y_yoke, y_top, n_v_yoke)
    ys_all = np.concatenate([ys_lower, ys_yoke[1:]])
    n_v = len(ys_all)

    thetas = np.linspace(0.0, 2.0 * math.pi, n_u, endpoint=False)
    sin_t, cos_t = np.sin(thetas), np.cos(thetas)

    base_r, z_ctr = _sample_torso_grid(torso_tris, ys_all, thetas, z_coeffs, fallback_r=0.20 if prof.is_combat else 0.065)

    # Combat bandolier inner envelope clamp so ALL golden pouches & X-buckles sit PROUDLY ON TOP!
    band_limit: Optional[np.ndarray] = None
    if prof.is_combat and "gear_bandolier" in scene.nodes:
        band_tris = _node_tris_in_frame(scene, "gear_bandolier", "body")
        if len(band_tris) > 0:
            origins = np.zeros((n_v * n_u, 3), dtype=np.float64)
            dirs = np.zeros((n_v * n_u, 3), dtype=np.float64)
            for r in range(n_v):
                sl = slice(r * n_u, (r + 1) * n_u)
                origins[sl, 1] = ys_all[r]
                origins[sl, 2] = z_ctr[r]
                dirs[sl, 0] = sin_t
                dirs[sl, 2] = cos_t
            band_min = _raycast_min_t(band_tris, origins, dirs, t_min=0.05, t_max=0.65).reshape(n_v, n_u)
            band_limit = band_min - 0.004

    abs_ang_deg = np.degrees(np.abs(_angle_diff(thetas, 0.0)))
    rear_w = np.zeros(n_u, dtype=np.float64)
    if prof.rear_recess_angle_deg < 179.0:
        rear_w = _smoothstep(prof.rear_recess_angle_deg - 16.0, prof.rear_recess_angle_deg + 14.0, abs_ang_deg)

    hip_w = np.zeros((n_v, n_u), dtype=np.float64)
    if prof.right_hip_recess:
        d_hip = np.abs(np.degrees(_angle_diff(thetas, math.radians(prof.right_hip_theta_deg))))
        ang_w = 1.0 - _smoothstep(0.45 * prof.right_hip_width_deg, prof.right_hip_width_deg, d_hip)
        v_norm = (ys_all - y_bot) / max(1e-6, y_top - y_bot)
        vert_w = (1.0 - _smoothstep(0.55, 0.85, v_norm))[:, None]
        hip_w = vert_w * ang_w[None, :]

    # Compute cozy plump down puffer baffles (giving waist generous parka volume!)
    max_r_col = np.max(base_r, axis=0)
    radii = np.empty_like(base_r)
    luma = np.ones((n_v, n_u), dtype=np.float64)

    for r in range(n_v):
        v_t = (ys_all[r] - y_bot) / max(1e-6, y_top - y_bot)
        if r < n_v_lower:
            u_b = (r / max(1, rings_per_baffle)) % 1.0
            puff = 0.0 if (r % rings_per_baffle == 0) else (math.sin(math.pi * u_b) ** 0.52)
        else:
            u_y = (r - (n_v_lower - 1)) / max(1, n_v_yoke - 1)
            puff = (math.sin(math.pi * u_y) ** 0.62) * 0.82

        # Blend toward max torso width + cozy flared parka shoulders/hem on non-Combat ants so winter coats read boldly at 53 deg!
        if prof.is_combat:
            parka_core = base_r[r]
            waist_fill = 0.014 * (1.0 - abs(2.0 * v_t - 1.0) ** 1.5)
            side_puff = np.zeros(n_u, dtype=np.float64)
        else:
            parka_core = 0.54 * base_r[r] + 0.46 * max_r_col
            waist_fill = 0.012 * (1.0 - 0.35 * abs(2.0 * v_t - 0.85))
            # Cozy wide quilted shoulders & subtly flared parka skirt hem peaking cleanly out from under the head!
            sh_flare = 0.015 * (sin_t * sin_t) * (0.45 + 0.55 * v_t)
            hem_flare = 0.012 * ((1.0 - v_t) ** 1.3)
            side_puff = sh_flare + hem_flare
        add = prof.jacket_clear + waist_fill + prof.baffle_puff * puff
        end_taper = 0.82 + 0.18 * math.sin(math.pi * max(0.0, min(1.0, v_t)))
        add_row = np.full(n_u, add * end_taper, dtype=np.float64) + side_puff

        if prof.rear_recess_angle_deg < 179.0:
            add_row = add_row * (1.0 - rear_w) + prof.rear_recess_max_add * rear_w
            parka_core = parka_core * (1.0 - rear_w) + base_r[r] * rear_w
        if prof.right_hip_recess:
            add_row = add_row * (1.0 - hip_w[r]) + 0.004 * hip_w[r]
            parka_core = parka_core * (1.0 - hip_w[r]) + base_r[r] * hip_w[r]

        zip_c = np.exp(-(_angle_diff(thetas, 0.0) / 0.16) ** 2)
        add_row = np.maximum(0.004, add_row - (0.007 if prof.is_combat else 0.0042) * zip_c * (0.4 + 0.6 * puff))

        r_out = parka_core + add_row
        if band_limit is not None:
            r_out = np.minimum(r_out, np.maximum(base_r[r] + 0.006, band_limit[r]))

        radii[r] = r_out
        luma[r] = 0.82 + 0.18 * puff - 0.06 * zip_c

    rings = np.empty((n_v, n_u, 3), dtype=np.float64)
    for r in range(n_v):
        rings[r, :, 0] = radii[r] * sin_t
        rings[r, :, 1] = ys_all[r]
        rings[r, :, 2] = z_ctr[r] + radii[r] * cos_t

    yoke_idx = n_v_lower - 1
    yoke_dip = (-0.020 if prof.is_combat else -0.012) * (np.abs(cos_t) ** 1.4)
    rings[yoke_idx, :, 1] += yoke_dip

    parts: List[MeshPart] = []
    parts.append(
        _make_grid_mesh(
            rings[:n_v_lower],
            closed_u=True,
            cap_bottom=True,
            cap_top=False,
            vertex_luma=luma[:n_v_lower],
            name="winter_jacket_puffer",
            material="winter_jacket_team",
            outward_ref=(0.0, 0.5 * (y_bot + y_yoke), float(z_ctr[n_v_lower // 2])),
        )
    )
    parts.append(
        _make_grid_mesh(
            rings[n_v_lower - 1 :],
            closed_u=True,
            cap_bottom=False,
            cap_top=True,
            vertex_luma=luma[n_v_lower - 1 :],
            name="winter_jacket_yoke",
            material="winter_jacket_accent",
            outward_ref=(0.0, 0.5 * (y_yoke + y_top), float(z_ctr[-1])),
        )
    )

    # Lush warm-cream shearling fur collar (`winter_jacket_fur`, team_slot=0) — HERO READ AT 53 DEG!
    nk_y, nk_z, nk_rx, nk_rz = _neck_ring_info(scene, prof, y_top, float(z_ctr[-1]))
    col_u = 10 if is_lod1 else 18
    col_v = 4 if is_lod1 else 6
    col_thetas = np.linspace(0.0, 2.0 * math.pi, col_u, endpoint=False)
    col_phis = np.linspace(0.0, 2.0 * math.pi, col_v, endpoint=False)
    is_collar_hero = (not prof.is_combat) and (not prof.has_winter_head_hood)  # Fire & Swimmer
    fur_tube_r = 0.048 if prof.is_combat else (0.036 if is_collar_hero else 0.031)
    col_maj_rx = nk_rx + (0.030 if prof.is_combat else (0.028 if is_collar_hero else 0.022))
    col_maj_rz = nk_rz + (0.024 if prof.is_combat else (0.022 if is_collar_hero else 0.018))

    col_pts = np.empty((col_v, col_u, 3), dtype=np.float64)
    col_lum = np.ones((col_v, col_u), dtype=np.float64)
    for j, phi in enumerate(col_phis):
        cp, sp = math.cos(phi), math.sin(phi)
        for i, th in enumerate(col_thetas):
            st, ct = math.sin(th), math.cos(th)
            back_w = max(0.0, -ct)
            front_w = max(0.0, ct)
            side_w = st * st
            # Plush collar rises proudly behind the neck & shoulders while staying cleanly below Combat's tilted occiput!
            y_curve = (
                nk_y
                + (0.010 if prof.is_combat else 0.016) * back_w
                + (0.012 if prof.is_combat else 0.005) * side_w
                - (0.012 if prof.is_combat else 0.006) * front_w
            )
            fluff = 1.0 + (0.0 if is_lod1 else 0.15 * math.sin(10.0 * th + 1.3 * phi) + 0.09 * math.cos(6.0 * th - 2.0 * phi))
            tr = fur_tube_r * (1.0 + 0.24 * back_w + 0.12 * side_w - 0.14 * front_w) * fluff
            rx_c = col_maj_rx + tr * cp
            rz_c = col_maj_rz + tr * cp
            z_pull = (-0.024 * back_w) if prof.is_combat else ((0.012 * back_w) if prof.rear_recess_angle_deg < 179.0 else 0.0)
            col_pts[j, i, 0] = rx_c * st
            col_pts[j, i, 1] = y_curve + tr * sp * 0.90
            col_pts[j, i, 2] = nk_z + z_pull + rz_c * ct
            col_lum[j, i] = 0.91 + 0.09 * (0.5 + 0.5 * sp)
    col_tris: List[Tuple[int, int, int]] = []
    for j in range(col_v):
        nj = (j + 1) % col_v
        for i in range(col_u):
            ni = (i + 1) % col_u
            a, b, c, d = j * col_u + i, j * col_u + ni, nj * col_u + ni, nj * col_u + i
            col_tris.append((a, b, c))
            col_tris.append((a, c, d))
    c_pos = col_pts.reshape(-1, 3).astype(np.float32)
    c_idx = ensure_outward_winding(c_pos, np.asarray(col_tris, dtype=np.uint32).reshape(-1))
    c_nrm = recompute_smooth_normals(c_pos, c_idx)
    c_u = np.broadcast_to(_mirrored_theta_u(col_thetas, 2.0 * math.pi * col_maj_rx)[None, :], (col_v, col_u))
    c_v = np.broadcast_to(_mirrored_theta_u(col_phis, 2.0 * math.pi * fur_tube_r)[:, None], (col_v, col_u))
    c_uv = np.column_stack([c_u.reshape(-1), c_v.reshape(-1)]).astype(np.float32)
    c_col = np.repeat(col_lum.reshape(-1, 1), 3, axis=1).astype(np.float32)
    parts.append(MeshPart("winter_fur_collar", "winter_jacket_fur", c_pos, c_nrm, c_idx, uvs=c_uv, colors=c_col))

    # Tucked fur-trimmed parka hood roll behind neck (only on classes whose hood stays folded down: Combat, Fire, Swimmer)
    if not is_lod1 and not prof.has_winter_head_hood:
        hs = prof.tucked_hood_scale
        hood_r = (0.048 if prof.is_combat else 0.027) * hs
        arc_angs = np.linspace(math.radians(114.0), math.radians(246.0), 9)
        hood_ctrl = []
        hood_rads = []
        fur_lip_ctrl = []
        y_fire_drop = -0.020 if prof.ant_class == "fire" else 0.0
        for k, ang in enumerate(arc_angs):
            frac = k / (len(arc_angs) - 1)
            taper = 0.55 + 0.45 * math.sin(math.pi * frac)
            rx_h = col_maj_rx + (0.026 if prof.is_combat else 0.016) * hs
            rz_h = col_maj_rz + (0.030 if prof.is_combat else 0.020) * hs
            hx = rx_h * math.sin(ang)
            hz = nk_z + rz_h * math.cos(ang) + (-0.022 if prof.is_combat else (0.016 if prof.rear_recess_angle_deg < 179.0 else -0.008))
            hy = nk_y + y_fire_drop + (-0.016 if prof.is_combat else -0.008) * taper
            hood_ctrl.append((hx, hy, hz))
            hood_rads.append((hood_r * taper, hood_r * 0.78 * taper))
            fur_lip_ctrl.append((hx * 1.05, hy + (0.014 if prof.is_combat else 0.013) * taper, hz - (0.018 if prof.is_combat else 0.011) * taper))
        parts.append(
            swept_tube(
                hood_ctrl,
                hood_rads,
                radial_segs=8,
                cap_rings=2,
                name="winter_tucked_hood",
                material="winter_jacket_accent",
            )
        )
        parts.append(
            swept_tube(
                fur_lip_ctrl,
                (0.020 if prof.is_combat else 0.015) * hs,
                radial_segs=6,
                cap_rings=2,
                name="winter_tucked_hood_fur",
                material="winter_jacket_fur",
            )
        )

    # Fluffy warm-cream shearling bottom hem trim ring (`winter_jacket_fur`)
    hem_pts_ctrl = []
    hem_r = 0.026 if prof.is_combat else 0.0205
    hem_ring = rings[0]
    for i in range(n_u):
        p = hem_ring[i]
        dx, dz = p[0], p[2] - z_ctr[0]
        dl = max(1e-6, math.hypot(dx, dz))
        out_n = 0.005 if prof.is_combat else 0.0045
        hem_pts_ctrl.append((p[0] + out_n * dx / dl, p[1] - 0.003, p[2] + out_n * dz / dl))
    parts.append(
        swept_tube(
            hem_pts_ctrl,
            hem_r,
            radial_segs=4 if is_lod1 else 6,
            closed=True,
            cap_start=False,
            cap_end=False,
            name="winter_fur_hem",
            material="winter_jacket_fur",
        )
    )

    # Bold dark front zipper storm-flap (`gear_dark`) + bright metallic gold zipper pull!
    zip_pts = []
    zip_r = 0.012 if prof.is_combat else 0.0068
    step_z = max(1, (n_v - 1) // (4 if is_lod1 else 8))
    zip_rows = list(range(0, n_v, step_z))
    if zip_rows[-1] != n_v - 1:
        zip_rows.append(n_v - 1)
    for r in zip_rows:
        p = rings[r, 0]
        zip_pts.append((float(p[0]), float(p[1]), float(p[2] + zip_r * 0.45)))
    parts.append(
        swept_tube(
            zip_pts,
            (zip_r * 1.15, zip_r * 0.62),
            radial_segs=4 if is_lod1 else 6,
            cap_rings=2,
            name="winter_zipper_flap",
            material="gear_dark",
        )
    )
    if not is_lod1:
        top_zip = zip_pts[-1]
        pull_sz = 0.020 if prof.is_combat else 0.012
        parts.append(
            rounded_box(
                pull_sz * 0.72,
                pull_sz * 1.35,
                pull_sz * 0.55,
                bevel=pull_sz * 0.16,
                segs=2,
                name="winter_zipper_pull",
                material="gear_gold_metal",
            )
            .rotate_xyz(rx=-0.12)
            .translate(top_zip[0], top_zip[1] - pull_sz * 0.78, top_zip[2] + pull_sz * 0.50)
        )

    # Two neat angled side-chest hand-warmer pockets (`winter_jacket_accent`, LOD0/showcase)
    if not is_lod1 and not prof.is_combat:
        pock_row = max(1, int(round(0.38 * (n_v_lower - 1))))
        pock_w, pock_h, pock_d = 0.028, 0.014, 0.0075
        for side_sign, tag in ((+1.0, "l"), (-1.0, "r")):
            ang = side_sign * math.radians(38.0)
            i_ang = int(round((ang % (2.0 * math.pi)) / (2.0 * math.pi) * n_u)) % n_u
            pt = rings[pock_row, i_ang]
            out_dir = _normalize(np.array([pt[0], 0.0, pt[2] - z_ctr[pock_row]]))
            pos = pt + 0.0025 * out_dir
            parts.append(
                rounded_box(pock_w, pock_h, pock_d, bevel=0.0024, segs=2, name=f"winter_pocket_{tag}", material="winter_jacket_accent")
                .rotate_xyz(ry=ang, rz=-side_sign * 0.28)
                .translate(float(pos[0]), float(pos[1]), float(pos[2]))
            )

    parts.extend(build_body_team_emblems(
        rings, z_ctr, ant_class=prof.ant_class, is_combat=prof.is_combat, has_head_hood=prof.has_winter_head_hood,
        outfit_kind="winter", is_lod1=is_lod1, outward_ref=(0.0, 0.5 * (y_bot + y_top), float(z_ctr[len(z_ctr) // 2])),
    ))
    return parts


def _build_winter_sleeve(
    scene: SceneBuilder,
    prof: _ClassProfile,
    arm_node: str,
    fore_node: str,
    side_tag: str,
) -> List[MeshPart]:
    """Build chunky articulated quilted puffer sleeve + snow-white fur cuff in `arm_left`/`arm_right` local space."""
    arm_parts = scene.get_node(arm_node)
    fore_xf = scene.get_node_transform(fore_node)
    if not arm_parts or fore_xf is None:
        return []

    lod = get_lod()
    is_lod1 = lod == "lod1"
    elbow_v = np.asarray(fore_xf.translation, dtype=np.float64)
    arm_len = float(np.linalg.norm(elbow_v))
    if arm_len < 1e-4:
        return []

    axis = elbow_v / arm_len
    ref = np.array([0.0, 1.0, 0.0]) if abs(float(axis[1])) < 0.90 else np.array([0.0, 0.0, 1.0])
    u_x = _normalize(np.cross(axis, ref))
    u_y = _normalize(np.cross(u_x, axis))

    arm_tris = _collect_tris(arm_parts)
    bow_tris = np.zeros((0, 3, 3), dtype=np.float64)
    if prof.is_combat and side_tag == "r" and "gear_bow" in scene.nodes:
        bow_tris = _node_tris_in_frame(scene, "gear_bow", arm_node, part_names=("bicep_cloth_band", "bicep_cloth_lap"))

    n_u = 6 if is_lod1 else 10
    n_baffles = 3 if prof.is_combat else 2
    rpb = 2 if is_lod1 else 3
    n_v = n_baffles * rpb + 1

    t_start = 0.04 if prof.is_combat else 0.06
    t_end = 0.78 if prof.is_combat else 0.80
    ts = np.linspace(t_start, t_end, n_v)
    thetas = np.linspace(0.0, 2.0 * math.pi, n_u, endpoint=False)
    cos_t, sin_t = np.cos(thetas), np.sin(thetas)

    origins = np.zeros((n_v * n_u, 3), dtype=np.float64)
    dirs = np.zeros((n_v * n_u, 3), dtype=np.float64)
    for r, tv in enumerate(ts):
        ctr = tv * elbow_v
        sl = slice(r * n_u, (r + 1) * n_u)
        origins[sl] = ctr[None, :]
        dirs[sl] = cos_t[:, None] * u_x[None, :] + sin_t[:, None] * u_y[None, :]

    fallback_r = 0.085 if prof.is_combat else 0.018
    raw_r = _raycast_max_t(arm_tris, origins, dirs, t_min=0.005, t_max=0.30, fallback=fallback_r).reshape(n_v, n_u)
    chord = 1.0 / math.cos(math.pi / max(5, n_u))
    for _ in range(2):
        sm = 0.25 * np.roll(raw_r, 1, axis=1) + 0.50 * raw_r + 0.25 * np.roll(raw_r, -1, axis=1)
        raw_r = np.maximum(raw_r, sm)
    base_r = raw_r * chord

    bow_limit: Optional[np.ndarray] = None
    if len(bow_tris) > 0:
        bow_min = _raycast_min_t(bow_tris, origins, dirs, t_min=0.02, t_max=0.35).reshape(n_v, n_u)
        bow_limit = bow_min - 0.003

    base_add = 0.015 if prof.is_combat else 0.016
    puff_add = 0.022 if prof.is_combat else 0.019

    rings = np.empty((n_v, n_u, 3), dtype=np.float64)
    luma = np.ones((n_v, n_u), dtype=np.float64)
    for r, tv in enumerate(ts):
        if r % rpb == 0:
            puff = 0.0
        else:
            u_b = (r / max(1, rpb)) % 1.0
            puff = math.sin(math.pi * u_b) ** 0.56
        rad = base_r[r] + base_add + puff_add * puff
        if bow_limit is not None:
            rad = np.minimum(rad, np.maximum(base_r[r] + 0.0025, bow_limit[r]))
        ctr = tv * elbow_v
        rings[r] = ctr[None, :] + (rad * cos_t)[:, None] * u_x[None, :] + (rad * sin_t)[:, None] * u_y[None, :]
        luma[r] = 0.85 + 0.15 * puff

    parts: List[MeshPart] = [
        _make_grid_mesh(
            rings,
            closed_u=True,
            cap_bottom=True,
            cap_top=True,
            vertex_luma=luma,
            name=f"winter_sleeve_{side_tag}",
            material="winter_jacket_team",
            outward_ref=tuple(float(c) for c in (0.5 * (t_start + t_end) * elbow_v)),
        )
    ]

    # Plump warm-cream shearling wrist/elbow cuff (`winter_jacket_fur`)
    cuff_r_tube = 0.029 if prof.is_combat else 0.0205
    cuff_ring = rings[-1]
    cuff_ctr = t_end * elbow_v
    cuff_ctrl = []
    for i in range(n_u):
        radial = cuff_ring[i] - cuff_ctr
        rl = max(1e-6, float(np.linalg.norm(radial)))
        cuff_ctrl.append(cuff_ring[i] + (0.004 if prof.is_combat else 0.0025) * (radial / rl))
    parts.append(
        swept_tube(
            cuff_ctrl,
            cuff_r_tube,
            radial_segs=4 if is_lod1 else 6,
            closed=True,
            cap_start=False,
            cap_end=False,
            name=f"winter_cuff_{side_tag}",
            material="winter_jacket_fur",
        )
    )
    return parts


def _sample_head_hood_surface(
    scene: SceneBuilder,
    prof: _ClassProfile,
    us: np.ndarray,
    vs: np.ndarray,
    *,
    include_brows: bool,
    side_pull: float,
    crown_lift: float,
) -> Optional[Tuple[np.ndarray, np.ndarray, np.ndarray]]:
    """Ray-cast `cranium` (+ optional bandana/goggles) to return `(hc, ray_dirs, base_r)` in `head`-local space."""
    head_parts = scene.get_node("head")
    cranium = next((p for p in head_parts if p.name == "cranium"), None)
    if cranium is None:
        return None
    c_min, c_max = cranium.bounds()
    hc = 0.5 * (c_min.astype(np.float64) + c_max.astype(np.float64))
    h_ext = 0.5 * (c_max.astype(np.float64) - c_min.astype(np.float64))

    keep_h = ("cranium", "brow_ledge_left", "brow_ledge_right") if include_brows else ("cranium",)
    tri_chunks = [_collect_tris([p for p in head_parts if p.name in keep_h])]
    if prof.hood_left_notch_bandana and "gear_bandana" in scene.nodes:
        tri_chunks.append(_node_tris_in_frame(scene, "gear_bandana", "head"))
    if prof.hood_clear_goggles and "goggles" in scene.nodes:
        tri_chunks.append(
            _node_tris_in_frame(
                scene, "goggles", "head",
                part_names=("goggle_strap", "goggle_rear_buckle", "goggle_clasp_left", "goggle_clasp_right"),
            )
        )
    if prof.hood_clear_goggles and "scuba_mask" in scene.nodes:
        tri_chunks.append(
            _node_tris_in_frame(
                scene, "scuba_mask", "head",
                part_names=("scuba_strap", "scuba_rear_pad", "scuba_rear_clip", "scuba_buckle_l", "scuba_buckle_r"),
            )
        )
    surf_tris = np.vstack([t for t in tri_chunks if len(t) > 0])

    n_u, n_v = len(us), len(vs)
    rim_dirs = np.empty((n_u, 3), dtype=np.float64)
    back_pole = _normalize(np.array([0.0, -0.17, -1.0]))
    for i, u in enumerate(us):
        arch = u * math.pi * (0.64 if prof.hood_clear_goggles else 0.74)
        dx = math.sin(arch) * 0.96
        dy = math.cos(arch) * 0.90 + (0.14 if prof.hood_clear_goggles else (0.11 if prof.is_combat else 0.055))
        crown_w = max(0.0, math.cos(arch)) ** 1.25
        side_w = abs(math.sin(arch))
        dz = (
            (prof.hood_top_z_peak / max(0.10, float(h_ext[2]))) * crown_w
            + (prof.hood_front_z_cut / max(0.10, float(h_ext[2]))) * (1.0 - crown_w) * (1.0 - 0.50 * side_w)
            - (0.24 if prof.hood_clear_goggles else side_pull) * side_w
        )
        if prof.hood_left_notch_bandana and u > 0.24:
            notch = math.sin(math.pi * min(1.0, (u - 0.24) / 0.76)) ** 1.2
            dz -= 0.33 * notch
            dy += 0.10 * notch
        rim_dirs[i] = _normalize(np.array([dx, dy, dz]))

    ray_dirs = np.empty((n_v, n_u, 3), dtype=np.float64)
    for r, vv in enumerate(vs):
        s_v = vv ** 1.04
        for i in range(n_u):
            d = (1.0 - s_v) * rim_dirs[i] + s_v * back_pole
            if 0.05 < vv < 0.92:
                d[1] += crown_lift * math.sin(math.pi * vv) * (1.0 - 0.5 * abs(us[i]))
            ray_dirs[r, i] = _normalize(d)

    origins = np.broadcast_to(hc[None, :], (n_v * n_u, 3)).copy()
    raw_r = _raycast_max_t(surf_tris, origins, ray_dirs.reshape(-1, 3), t_min=0.04, t_max=0.45, fallback=float(np.mean(h_ext))).reshape(n_v, n_u)
    chord = 1.0 / math.cos(math.pi / max(8, n_u))
    for _ in range(2):
        sm_u = raw_r.copy()
        sm_u[:, 1:-1] = 0.25 * raw_r[:, :-2] + 0.50 * raw_r[:, 1:-1] + 0.25 * raw_r[:, 2:]
        raw_r = np.maximum(raw_r, sm_u)
    return hc, ray_dirs, raw_r * chord


def _build_winter_hood_head(scene: SceneBuilder, prof: _ClassProfile) -> List[MeshPart]:
    """Build cozy quilted arctic parka hood + plush snow-white shearling fur face-ruff on `head` (Worker/Bomber/Thief)."""
    if not prof.has_winter_head_hood:
        return []
    is_lod1 = get_lod() == "lod1"
    n_u, n_v = (10, 4) if is_lod1 else (17, 7)
    us, vs = np.linspace(-1.0, 1.0, n_u), np.linspace(0.0, 1.0, n_v)
    sampled = _sample_head_hood_surface(scene, prof, us, vs, include_brows=False, side_pull=0.08, crown_lift=0.14)
    if sampled is None:
        return []
    hc, ray_dirs, base_r = sampled

    # Cozy quilted arctic parka hood dome: plump puffy crown with 3 quilted hood ribs!
    rings = np.empty((n_v, n_u, 3), dtype=np.float64)
    luma = np.ones((n_v, n_u), dtype=np.float64)
    for r, vv in enumerate(vs):
        quilt_puff = abs(math.sin(vv * 3.0 * math.pi)) ** 0.65
        for i, u in enumerate(us):
            crown_w = max(0.0, math.cos(u * 0.5 * math.pi)) ** 1.2
            rad = base_r[r, i] + 0.022 + 0.011 * quilt_puff + 0.010 * math.sin(math.pi * vv)
            pt = hc + rad * ray_dirs[r, i]
            pt[2] += 0.016 * ((1.0 - vv) ** 1.6) * crown_w
            rings[r, i] = pt
            luma[r, i] = 0.86 + 0.14 * quilt_puff

    rear_pole_pt = rings[-1].mean(axis=0)
    rings[-1] = rear_pole_pt[None, :] + 0.002 * (rings[-2] - rear_pole_pt[None, :])
    hc_tup = tuple(float(c) for c in hc)
    parts: List[MeshPart] = [
        _make_grid_mesh(rings, closed_u=False, vertex_luma=luma, name="winter_hood_shell", material="winter_jacket_team", outward_ref=hc_tup)
    ]

    # Plush fluffy warm-cream shearling fur face-ruff framing the face & crown.
    ruff_pts = rings[0].copy()
    ruff_rads = []
    for i, u in enumerate(us):
        crown_w = max(0.0, math.cos(u * 0.5 * math.pi)) ** 1.1
        fluff = 1.0 + (0.0 if is_lod1 else 0.16 * math.sin(11.0 * u) + 0.10 * math.cos(7.0 * u))
        rr = (0.026 + 0.010 * crown_w) * fluff
        ruff_rads.append((rr, rr * 0.88))
        ruff_pts[i, 2] += 0.010 * crown_w
        ruff_pts[i, 1] += 0.004 * crown_w
    parts.append(
        swept_tube(
            [tuple(float(c) for c in p) for p in ruff_pts],
            ruff_rads,
            radial_segs=4 if is_lod1 else 6,
            cap_rings=2,
            name="winter_hood_fur_ruff",
            material="winter_jacket_fur",
        )
    )
    parts.extend(build_hood_crown_stripe(
        rings, us, vs, hc, outfit_kind="winter", ant_class=prof.ant_class, is_combat=prof.is_combat, is_lod1=is_lod1,
    ))
    return parts


# ---------------------------------------------------------------------------
# 2. Rain Storm Poncho (`weather_rain_body`, `weather_rain_head`)
# ---------------------------------------------------------------------------

def _build_rain_poncho_body(scene: SceneBuilder, prof: _ClassProfile) -> List[MeshPart]:
    """Build unmistakable flared A-line pleated glossy rain poncho + bold sunny-yellow hem band, piping & snaps."""
    lod = get_lod()
    is_lod1 = lod == "lod1"
    torso_tris, (y_min, y_max), z_coeffs = _collect_torso_tris(scene, prof)
    h_span = max(0.10, y_max - y_min)
    y_bot_base = y_min + prof.poncho_y_bot_frac * h_span
    y_top = y_min + prof.poncho_y_top_frac * h_span

    n_u = 12 if is_lod1 else 20
    # Vertical rings: 0=hem edge, 1=top of sunny-yellow hem band (~18% height), 2..n_v-1=main poncho body to neck!
    n_v_body = 4 if is_lod1 else 5
    n_v = n_v_body + 1  # ring 0..1 is yellow reflective hem stripe; ring 1..n_v-1 is glossy team poncho cape!
    thetas = np.linspace(0.0, 2.0 * math.pi, n_u, endpoint=False)
    sin_t, cos_t = np.sin(thetas), np.cos(thetas)

    ys_ref = np.linspace(y_bot_base, y_top, 6)
    base_r, z_ctr_ref = _sample_torso_grid(torso_tris, ys_ref, thetas, z_coeffs, fallback_r=0.20 if prof.is_combat else 0.065)
    # Key A-line poncho envelope: take the MAXIMUM torso radius along each column so the poncho
    # drapes MONOTONICALLY OUTWARD like a true bell/cone cape instead of shrinking inward at the waist!
    max_torso_r = np.max(base_r, axis=0)
    neck_torso_r = base_r[-1]

    # Per-angle hem cutouts: clean side arm arches, Bomber/Swimmer rear pack/tank cutout, Fire/Thief hip arch, Combat front V!
    d_arm_l = np.abs(np.degrees(_angle_diff(thetas, +math.radians(88.0))))
    d_arm_r = np.abs(np.degrees(_angle_diff(thetas, -math.radians(88.0))))
    arm_w = np.maximum(
        1.0 - _smoothstep(14.0, 46.0, d_arm_l),
        1.0 - _smoothstep(14.0, 46.0, d_arm_r),
    )

    abs_ang_deg = np.degrees(np.abs(_angle_diff(thetas, 0.0)))
    rear_cut_w = np.zeros(n_u, dtype=np.float64)
    if prof.poncho_rear_cut_angle_deg < 179.0:
        rear_cut_w = _smoothstep(prof.poncho_rear_cut_angle_deg - 16.0, prof.poncho_rear_cut_angle_deg + 16.0, abs_ang_deg)

    hip_cut_w = np.zeros(n_u, dtype=np.float64)
    if prof.right_hip_recess:
        d_hip = np.abs(np.degrees(_angle_diff(thetas, math.radians(prof.right_hip_theta_deg))))
        hip_cut_w = 1.0 - _smoothstep(0.42 * prof.right_hip_width_deg, prof.right_hip_width_deg, d_hip)

    front_v_w = np.zeros(n_u, dtype=np.float64)
    if prof.poncho_front_v_open:
        front_v_w = 1.0 - _smoothstep(12.0, 44.0, abs_ang_deg)

    fold_wave = np.cos(prof.poncho_folds * thetas)
    hem_y = (
        y_bot_base
        + prof.poncho_arm_notch_lift * arm_w
        + prof.poncho_rear_cut_lift * rear_cut_w
        + (0.048 if prof.right_hip_recess else 0.0) * hip_cut_w
        + (0.075 if prof.poncho_front_v_open else 0.0) * front_v_w
        - (0.012 if prof.is_combat else 0.0075) * fold_wave * (1.0 - 0.65 * arm_w)
    )
    hem_y = np.minimum(hem_y, y_top - 0.28 * (y_top - y_bot_base))

    # Combat: keep rear/front golden X-buckle center readable while flaring a bold glossy storm shoulder cape!
    combat_buckle_mask = np.zeros(n_u, dtype=np.float64)
    if prof.is_combat:
        front_c = 1.0 - _smoothstep(10.0, 36.0, abs_ang_deg)
        back_c = _smoothstep(144.0, 168.0, abs_ang_deg)
        combat_buckle_mask = np.maximum(front_c, back_c)

    # Vertical parametric levels from hem (0.0) -> top of yellow hem band (0.18) -> neck collar (1.0).
    frac_levels = np.concatenate([[0.0, 0.19], np.linspace(0.32, 1.0, n_v - 2)])
    rings = np.empty((n_v, n_u, 3), dtype=np.float64)
    luma = np.ones((n_v, n_u), dtype=np.float64)

    for r, frac_up in enumerate(frac_levels):
        drape_down = 1.0 - frac_up
        y_row = hem_y + frac_up * (y_top - hem_y)
        z_row = z_coeffs[0] * y_row + z_coeffs[1]

        # Interpolate actual torso radius at y_row to guarantee zero clipping.
        r_torso_local = np.empty(n_u, dtype=np.float64)
        for i in range(n_u):
            r_torso_local[i] = float(np.interp(y_row[i], ys_ref, base_r[:, i]))

        # Monotonic A-line bell drape:
        #   - At neck (drape_down=0): hugs neck_torso_r + poncho_neck_add
        #   - Over shoulders (drape_down ~ 0.35): drapes boldly over max_torso_r + poncho_shoulder_add
        #   - At hem (drape_down=1.0): flares WIDE outward to max_torso_r + poncho_hem_flare with dramatic pleats!
        sh_curve = 1.0 - (1.0 - drape_down) ** 2.1
        # Extra lateral shoulder cape sweep so the poncho reads WIDE & dramatic from 53 deg overhead!
        side_cape = (0.076 if prof.is_combat else 0.018) * (sin_t * sin_t) * (0.35 + 0.65 * sh_curve)
        rear_boost = prof.poncho_rear_flare_boost * np.clip(-cos_t, 0.0, 1.0) * (drape_down ** 1.1)
        r_bell = (
            (1.0 - sh_curve) * (neck_torso_r + prof.poncho_neck_add)
            + sh_curve * (max_torso_r + prof.poncho_shoulder_add)
            + (prof.poncho_hem_flare - prof.poncho_shoulder_add) * (drape_down ** 1.35)
            + side_cape
            + rear_boost
        )
        pleat = prof.poncho_fold_amp * (drape_down ** 1.20) * fold_wave * (1.0 - 0.65 * rear_cut_w)

        r_out = np.maximum(r_torso_local + 0.010, r_bell + pleat)

        # Keep rear tightly tucked around Bomber's bomb pack & Swimmer's scuba tank, and right hip around Fire/Thief gear!
        if prof.poncho_rear_cut_angle_deg < 179.0:
            r_tight = r_torso_local + 0.008
            r_out = r_out * (1.0 - 0.88 * rear_cut_w) + r_tight * (0.88 * rear_cut_w)
        if prof.right_hip_recess:
            r_tight = r_torso_local + 0.008
            r_out = r_out * (1.0 - 0.72 * hip_cut_w) + r_tight * (0.72 * hip_cut_w)
        if prof.is_combat:
            # Let Combat's bold glossy storm cape flare broadly across shoulders & flanks while dipping cleanly
            # behind his proud central front/back golden X-buckles (`z ~ +-0.30`).
            r_tuck = r_torso_local + 0.016
            r_out = r_out * (1.0 - 0.82 * combat_buckle_mask) + r_tuck * (0.82 * combat_buckle_mask)

        rings[r, :, 0] = r_out * sin_t
        rings[r, :, 1] = y_row
        rings[r, :, 2] = z_row + r_out * cos_t
        # Crisp glossy fabric fold shading!
        luma[r] = 0.89 + 0.11 * (fold_wave * (drape_down ** 1.0))

    ref_ctr = (0.0, 0.5 * (y_bot_base + y_top), float(z_ctr_ref[len(z_ctr_ref) // 2]))
    parts: List[MeshPart] = []

    # 1. Bold sunny-yellow reflective bottom skirt hem band (ring 0..1, `rain_poncho_trim`, double_sided=True!)
    parts.append(
        _make_grid_mesh(
            rings[:2],
            closed_u=True,
            cap_bottom=False,
            cap_top=False,
            vertex_luma=np.clip(luma[:2] * 1.04, 0.86, 1.0),
            name="rain_poncho_hem_band",
            material="rain_poncho_trim",
            outward_ref=ref_ctr,
        )
    )
    # 2. Main glossy team-colored flared bell poncho cape (ring 1..n_v-1, `rain_poncho_team`, double_sided=True!)
    parts.append(
        _make_grid_mesh(
            rings[1:],
            closed_u=True,
            cap_bottom=False,
            cap_top=True,
            vertex_luma=luma[1:],
            name="rain_poncho_cape",
            material="rain_poncho_team",
            outward_ref=ref_ctr,
        )
    )

    # 3. Crisp rolled sunny-yellow hem edge lip (`rain_poncho_trim`) sealing the bottom edge cleanly!
    hem_pipe_r = 0.013 if prof.is_combat else 0.0072
    hem_ctrl = [tuple(float(c) for c in rings[0, i]) for i in range(n_u)]
    parts.append(
        swept_tube(
            hem_ctrl,
            hem_pipe_r,
            radial_segs=4 if is_lod1 else 6,
            closed=True,
            cap_start=False,
            cap_end=False,
            name="rain_poncho_hem_trim",
            material="rain_poncho_trim",
        )
    )

    # 4. Crisp sunny-yellow neck collar piping (`rain_poncho_trim`, LOD0/showcase)
    if not is_lod1:
        neck_pipe_r = 0.015 if prof.is_combat else 0.0085
        neck_ctrl = [tuple(float(c) for c in rings[-1, i]) for i in range(n_u)]
        parts.append(
            swept_tube(
                neck_ctrl,
                neck_pipe_r,
                radial_segs=6,
                closed=True,
                cap_start=False,
                cap_end=False,
                name="rain_poncho_neck_trim",
                material="rain_poncho_trim",
            )
        )

    # 5. Bold sunny-yellow raglan shoulder piping seams (super readable from 53 deg overhead!)
    if not is_lod1:
        seam_r = 0.010 if prof.is_combat else 0.0052
        for side_sign, tag in ((+1.0, "l"), (-1.0, "r")):
            i_sh = int(round((side_sign * 0.5 * math.pi % (2.0 * math.pi)) / (2.0 * math.pi) * n_u)) % n_u
            s_pts = []
            for r in range(n_v):
                p = rings[r, i_sh]
                out = _normalize(np.array([p[0], 0.0, p[2] - float(z_coeffs[0] * p[1] + z_coeffs[1])]))
                s_pts.append(tuple(float(c) for c in (p + 0.002 * out)))
            parts.append(
                swept_tube(
                    s_pts,
                    seam_r,
                    radial_segs=6,
                    cap_rings=2,
                    name=f"rain_poncho_seam_{tag}",
                    material="rain_poncho_trim",
                )
            )

    # 6. Bold vertical sunny-yellow front snap placket + 3 glossy brass/dark rain-coat snaps!
    plack_r = 0.013 if prof.is_combat else 0.0082
    plack_pts = []
    for r in range(n_v):
        p = rings[r, 0]
        plack_pts.append((float(p[0]), float(p[1]), float(p[2] + plack_r * 0.32)))
    parts.append(
        swept_tube(
            plack_pts,
            (plack_r * 1.35, plack_r * 0.48),
            radial_segs=4 if is_lod1 else 6,
            cap_rings=2,
            name="rain_poncho_placket",
            material="rain_poncho_trim",
        )
    )
    if not is_lod1:
        snap_r = 0.010 if prof.is_combat else 0.0054
        for k, frac in enumerate((0.28, 0.56, 0.80)):
            rf = frac * (n_v - 1)
            r0 = min(n_v - 2, int(rf))
            t_f = rf - r0
            sp = (1.0 - t_f) * np.array(plack_pts[r0]) + t_f * np.array(plack_pts[r0 + 1])
            parts.append(
                ellipsoid(
                    snap_r,
                    snap_r,
                    snap_r * 0.52,
                    u_segs=8,
                    v_segs=5,
                    name=f"rain_poncho_snap_{k}",
                    material="gear_gold_metal" if k != 1 else "gear_dark",
                ).translate(float(sp[0]), float(sp[1]), float(sp[2] + plack_r * 0.48))
            )

    # 7. Fire & Swimmer: cute folded-down waterproof hood roll + sunny-yellow trim behind neck!
    fold_ctrl: List[Tuple[float, float, float]] = []
    fold_rads: List[Tuple[float, float]] = []
    if not prof.has_head_hood:
        nk_y, nk_z, nk_rx, nk_rz = _neck_ring_info(scene, prof, y_top, float(z_ctr_ref[-1]))
        is_swimmer = prof.ant_class == "swimmer"
        arc_n = 7 if is_lod1 else 11
        arc_angs = np.linspace(math.radians(114.0), math.radians(246.0), arc_n)
        rim_ctrl = []
        z_fwd_pull = 0.018 if is_swimmer else 0.002
        y_drop = 0.004 if is_swimmer else -0.022  # sits cleanly visible below Fire's helmet brim!
        for k, ang in enumerate(arc_angs):
            frac = k / (arc_n - 1)
            taper = 0.55 + 0.45 * math.sin(math.pi * frac)
            rx_h = nk_rx + 0.026
            rz_h = nk_rz + (0.018 if is_swimmer else 0.032)
            hx = rx_h * math.sin(ang)
            hz = nk_z + z_fwd_pull + rz_h * math.cos(ang)
            hy = nk_y + y_drop - 0.012 * taper
            fold_ctrl.append((hx, hy, hz))
            fold_rads.append((0.025 * taper, 0.018 * taper))
            rim_ctrl.append((hx * 1.07, hy + 0.009 * taper, hz - 0.012 * taper))
        parts.append(
            swept_tube(
                fold_ctrl,
                fold_rads,
                radial_segs=5 if is_lod1 else 8,
                cap_rings=2,
                name="rain_folded_hood",
                material="rain_poncho_team",
            )
        )
        parts.append(
            swept_tube(
                rim_ctrl,
                0.0080,
                radial_segs=4 if is_lod1 else 6,
                cap_rings=2,
                name="rain_folded_hood_trim",
                material="rain_poncho_trim",
            )
        )

    parts.extend(build_body_team_emblems(
        rings, z_ctr_ref, ant_class=prof.ant_class, is_combat=prof.is_combat, has_head_hood=prof.has_head_hood,
        outfit_kind="rain", is_lod1=is_lod1, outward_ref=ref_ctr,
        folded_hood_ctrl=fold_ctrl or None, folded_hood_rads=fold_rads or None,
    ))
    return parts


def _build_rain_hood_head(scene: SceneBuilder, prof: _ClassProfile) -> List[MeshPart]:
    """Build sleek pulled-up glossy waterproof rain hood + bold sunny-yellow duck-bill visor in `head`-local space."""
    if not prof.has_head_hood:
        return []
    is_lod1 = get_lod() == "lod1"
    n_u, n_v = (11, 5) if is_lod1 else (19, 8)
    us = np.linspace(-1.0, 1.0, n_u)
    vs = np.concatenate([[0.0, 0.14], np.linspace(0.28, 1.0, n_v - 2)])
    sampled = _sample_head_hood_surface(scene, prof, us, vs, include_brows=True, side_pull=0.10, crown_lift=0.12)
    if sampled is None:
        return []
    hc, ray_dirs, base_r = sampled

    rings = np.empty((n_v, n_u, 3), dtype=np.float64)
    luma = np.ones((n_v, n_u), dtype=np.float64)
    for r, vv in enumerate(vs):
        for i, u in enumerate(us):
            crown_w = max(0.0, math.cos(u * 0.5 * math.pi)) ** 1.35
            # Pronounced duck-bill rain visor flare right over the forehead (`v=0, u=0`)!
            visor_flare = (0.032 if prof.is_combat else 0.022) * ((1.0 - vv) ** 1.9) * crown_w
            rear_slack = (0.018 if prof.is_combat else 0.012) * math.sin(math.pi * vv) * (0.4 + 0.6 * vv)
            rad = base_r[r, i] + prof.hood_clear + visor_flare + rear_slack
            pt = hc + rad * ray_dirs[r, i]
            pt[2] += (0.042 if prof.is_combat else 0.030) * ((1.0 - vv) ** 1.7) * crown_w
            rings[r, i] = pt
            luma[r, i] = 0.93 + 0.07 * crown_w * (1.0 - 0.5 * vv)

    rear_pole_pt = rings[-1].mean(axis=0)
    rings[-1] = rear_pole_pt[None, :] + 0.002 * (rings[-2] - rear_pole_pt[None, :])

    hc_tup = tuple(float(c) for c in hc)
    parts: List[MeshPart] = []
    # 1. Bold sunny-yellow curved visor brim band (ring 0..1, `rain_poncho_trim`, double_sided=True)
    parts.append(
        _make_grid_mesh(
            rings[:2],
            closed_u=False,
            vertex_luma=np.clip(luma[:2] * 1.04, 0.88, 1.0),
            name="rain_hood_visor_band",
            material="rain_poncho_trim",
            outward_ref=hc_tup,
        )
    )
    # 2. Main glossy waterproof hood dome (ring 1..n_v-1, `rain_poncho_team`, double_sided=True)
    hood_dome = _make_grid_mesh(
        rings[1:],
        closed_u=False,
        vertex_luma=luma[1:],
        name="rain_hood_shell",
        material="rain_poncho_team",
        outward_ref=hc_tup,
    )
    parts.append(hood_dome)

    # 3. Crisp rolled sunny-yellow front visor lip (`rain_poncho_trim`)
    rim_r = 0.015 if prof.is_combat else 0.0095
    rim_pts = [tuple(float(c) for c in rings[0, i]) for i in range(n_u)]
    rim_rads = []
    for i, u in enumerate(us):
        crown_w = max(0.0, math.cos(u * 0.5 * math.pi)) ** 1.3
        rim_rads.append((rim_r * (1.0 + 0.42 * crown_w), rim_r * (0.85 + 0.25 * crown_w)))
    parts.append(
        swept_tube(
            rim_pts,
            rim_rads,
            radial_segs=4 if is_lod1 else 6,
            cap_rings=2,
            name="rain_hood_visor_trim",
            material="rain_poncho_trim",
        )
    )

    # 4. Cute drawstrings + toggle beads & stitched antenna eyelets (`lod != "lod1"`)
    if not is_lod1:
        cord_r = 0.0050 if prof.is_combat else 0.0032
        bead_r = 0.0095 if prof.is_combat else 0.0060
        for side_idx, side_sign, tag in ((0, -1.0, "r"), (n_u - 1, +1.0, "l")):
            p0 = rings[0, side_idx]
            p1 = p0 + np.array([-side_sign * 0.010, -0.025, +0.012])
            p2 = p1 + np.array([-side_sign * 0.006, -0.026, +0.008])
            parts.append(
                swept_tube(
                    [tuple(p0), tuple(p1), tuple(p2)],
                    cord_r,
                    radial_segs=5,
                    cap_rings=2,
                    name=f"rain_hood_cord_{tag}",
                    material="rain_poncho_trim",
                )
            )
            parts.append(
                sphere(bead_r, u_segs=8, v_segs=6, name=f"rain_hood_toggle_{tag}", material="rain_poncho_trim")
                .translate(float(p2[0]), float(p2[1]), float(p2[2]))
            )

        # Cute stitched sunny-yellow antenna eyelets right where the antennae exit the rain hood!
        m_head_inv = np.linalg.inv(scene.get_world_matrix("head"))
        hood_tris = _collect_tris([parts[0], hood_dome])
        for ant_node, tag in (("antenna_left", "l"), ("antenna_right", "r")):
            if ant_node not in scene.nodes or not scene.get_node(ant_node):
                continue
            mw = scene.get_world_matrix(ant_node)
            if mw is None:
                continue
            ant_root = (mw[:3, 3] @ m_head_inv[:3, :3].T) + m_head_inv[:3, 3]
            ray_d = _normalize(ant_root - hc)
            t_hit = _raycast_max_t(hood_tris, hc[None, :], ray_d[None, :], t_min=0.05, t_max=0.45, fallback=-1.0)[0]
            if t_hit > 0.05:
                ep = hc + t_hit * ray_d
                ref_e = np.array([1.0, 0.0, 0.0]) if abs(float(ray_d[0])) < 0.9 else np.array([0.0, 0.0, 1.0])
                ex = _normalize(np.cross(ray_d, ref_e))
                ey = _normalize(np.cross(ray_d, ex))
                er = 0.025 if prof.is_combat else 0.018
                et = 0.0054 if prof.is_combat else 0.0040
                e_angs = np.linspace(0.0, 2.0 * math.pi, 8, endpoint=False)
                e_pts = [
                    tuple(float(c) for c in (ep + er * (math.cos(a) * ex + math.sin(a) * ey)))
                    for a in e_angs
                ]
                parts.append(
                    swept_tube(
                        e_pts,
                        et,
                        radial_segs=5,
                        closed=True,
                        cap_start=False,
                        cap_end=False,
                        name=f"rain_hood_eyelet_{tag}",
                        material="rain_poncho_trim",
                    )
                )

    parts.extend(build_hood_crown_stripe(
        rings, us, vs, hc, outfit_kind="rain", ant_class=prof.ant_class, is_combat=prof.is_combat, is_lod1=is_lod1,
    ))
    return parts


# ---------------------------------------------------------------------------
# Public entrypoint
# ---------------------------------------------------------------------------

def add_weather_gear(scene: SceneBuilder, ant_class: str) -> None:
    """Attach bespoke `weather_winter_*` and `weather_rain_*` nodes onto `scene` for `ant_class`."""
    key = str(ant_class).strip().lower()
    if key not in _PROFILES:
        known = ", ".join(sorted(_PROFILES))
        raise ValueError(f"Unknown ant_class {ant_class!r}; expected one of: {known}")
    prof = _PROFILES[key]

    winter_body = _build_winter_jacket_body(scene, prof)
    if winter_body:
        scene.add("weather_winter_body", winter_body, parent="body")

    winter_head = _build_winter_hood_head(scene, prof)
    if winter_head:
        scene.add("weather_winter_head", winter_head, parent="head")

    for arm_node, fore_node, w_node, tag in (
        ("arm_left", "forearm_left", "weather_winter_arm_l", "l"),
        ("arm_right", "forearm_right", "weather_winter_arm_r", "r"),
    ):
        sleeve_parts = _build_winter_sleeve(scene, prof, arm_node, fore_node, tag)
        if sleeve_parts:
            scene.add(w_node, sleeve_parts, parent=arm_node)

    rain_body = _build_rain_poncho_body(scene, prof)
    if rain_body:
        scene.add("weather_rain_body", rain_body, parent="body")

    rain_head = _build_rain_hood_head(scene, prof)
    if rain_head:
        scene.add("weather_rain_head", rain_head, parent="head")


__all__ = ["add_weather_gear"]
