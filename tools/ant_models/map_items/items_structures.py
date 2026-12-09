"""Realistic 3D sculptors for 1998 Ants team anthills, planted bombs, and fire wall (Wave 2).

Covers:
- `BLACKHILL` (245), `BLUEHILL` (246), `REDHILL` (247): Remaining 3 team anthills with waving flags & authentic decor
- `redbomb` (129), `greenbomb` (130), `blackbomb` (131), `bluebomb` (132): All 4 team planted bombs + spark pulse
- `wallup04` (134): Blazing multi-layered 3D Fire Wall flame + animated flicker clip
"""
from __future__ import annotations

import math
from typing import Callable, List, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from ..mesh_core import (
            AnimationChannel,
            MeshPart,
            SceneBuilder,
            cone,
            curved_tube,
            cylinder,
            ellipsoid,
            ensure_outward_winding,
            lathe,
            quat_from_euler_xyz,
            recompute_smooth_normals,
            rounded_box,
            sphere,
            superellipsoid,
            torus_arc,
        )
        from .item_materials import gradient_y_tint, register_item_materials, tint_part
        from .items_anthills import (
            _add_hatch_bottle_cap,
            _add_waving_flag,
            _build_anthill_base,
            _crimped_bottle_cap,
            _paperclip,
            build_blackhill,
            build_bluehill,
            build_redhill,
        )
        from .items_toys import _finalize_item
    except ImportError:
        from map_items.item_materials import gradient_y_tint, register_item_materials, tint_part  # type: ignore
        from map_items.items_anthills import (  # type: ignore
            _add_hatch_bottle_cap,
            _add_waving_flag,
            _build_anthill_base,
            _crimped_bottle_cap,
            _paperclip,
            build_blackhill,
            build_bluehill,
            build_redhill,
        )
        from map_items.items_toys import _finalize_item  # type: ignore
        from mesh_core import (  # type: ignore
            AnimationChannel,
            MeshPart,
            SceneBuilder,
            cone,
            curved_tube,
            cylinder,
            ellipsoid,
            ensure_outward_winding,
            lathe,
            quat_from_euler_xyz,
            recompute_smooth_normals,
            rounded_box,
            sphere,
            superellipsoid,
            torus_arc,
        )


# Anthills (`BLACKHILL`, `BLUEHILL`, `REDHILL`) and shared helpers live in `items_anthills.py` and are re-exported above.


# ---------------------------------------------------------------------------
# All 4 Team Planted Bombs (`129..132`) & Blazing Wall Fire (`134:wallup04`)
# ---------------------------------------------------------------------------

def _build_team_bomb(
    name: str,
    shell_mat: str,
    dark_mat: str,
    trim_mat: str = "item_bomb_trim_bright",
    *,
    gold_hazard_band: bool = False,
) -> SceneBuilder:
    """Chunky 1998-inspired tapered cylindrical cup-bomb (`129..132`) with prominent team-colored
    flared barrel & wide top collar rim encircling the iconic hot-magenta explosive charge cap,
    machined brass fuse bushing, braided cotton S-curve fuse & real-time GPU sparkler.

    Uses `TeamSlotMaterialSpec` (`team_slot=1` shell + `team_slot=2` deep accent) so every
    planted bomb stays unmistakable at 53-deg gameplay zoom across all terrains AND tracks
    custom `--team-colors` / HSV colony colors live in `Renderer3D`."""
    register_item_materials()
    sc = SceneBuilder(name=name)
    sc.set_node_transform("bomb_root", translation=(0.0, 0.0, 0.0))

    band_mat = "item_bomb_gold_trim" if gold_hazard_band else "item_steel_dark"
    rivet_mat = "item_bomb_gold_trim" if gold_hazard_band else trim_mat

    # 1. Narrower grounded base skirt (`team_slot=2`) + slim rolled dark-iron (or gleaming gold for Black) lower hoop.
    base_prof = [
        (0.000, 0.000),
        (0.126, 0.000),
        (0.142, 0.012),
        (0.150, 0.048),
        (0.145, 0.056),
    ]
    base_cap = lathe(base_prof, radial_segs=36, cap_bottom=False, cap_top=True, axis="y", name=f"{name}_base", material=dark_mat).ensure_outward()
    foot_ring = torus_arc(
        0.150,
        0.010 if gold_hazard_band else 0.0085,
        u_segs=36,
        v_segs=10,
        plane="xz",
        name=f"{name}_foot_ring",
        material=band_mat,
    ).translate(0.0, 0.050, 0.0)

    # 2. Sturdy tapered cylindrical team-colored barrel wall (~72% of cup height, `team_slot=1`),
    #    flaring cleanly from narrower base to wide cup top with continuous 1998 ordnance taper (zero flowerpot overhang!).
    body_prof = [
        (0.148, 0.050),
        (0.168, 0.116),
        (0.188, 0.188),
        (0.205, 0.264),
        (0.219, 0.336),
    ]
    canister = gradient_y_tint(
        lathe(body_prof, radial_segs=40, cap_bottom=True, cap_top=True, axis="y", name=f"{name}_body", material=shell_mat).ensure_outward(),
        (0.86, 0.86, 0.88),
        (1.00, 1.00, 1.00),
    )

    # 3. Sleek rolled upper shoulder collar band framing the barrel just under the lip (classic 1998 banded look).
    upper_band = (
        torus_arc(
            0.220,
            0.0105 if gold_hazard_band else 0.0088,
            u_segs=40,
            v_segs=10,
            plane="xz",
            name=f"{name}_upper_band",
            material=band_mat,
        )
        .scale(1.0, 1.15, 1.0)
        .translate(0.0, 0.336, 0.0)
    )

    # 4. Wide, beveled TEAM-COLORED outer top collar rim (`team_slot=1`) continuing the clean cup taper —
    #    covers ~58% of the top circular face so team color reads instantly even from steep 53-deg gameplay zoom!
    collar_prof = [
        (0.000, 0.338),
        (0.218, 0.338),
        (0.228, 0.356),
        (0.233, 0.376),
        (0.231, 0.390),
        (0.222, 0.398),
        (0.192, 0.401),
        (0.162, 0.398),
        (0.152, 0.390),
        (0.148, 0.364),
        (0.000, 0.364),
    ]
    top_collar = gradient_y_tint(
        lathe(collar_prof, radial_segs=40, cap_bottom=False, cap_top=False, axis="y", name=f"{name}_collar", material=shell_mat).ensure_outward(),
        (0.92, 0.92, 0.94),
        (1.00, 1.00, 1.00),
    )

    # Crisp inner bezel gasket separating the team-colored collar cleanly from the hot-magenta charge
    # (dark gunmetal on Green/Red/Blue for razor-sharp Red-vs-Magenta contrast; gleaming gold halo on Black).
    inner_bezel = (
        torus_arc(
            0.150,
            0.0115 if gold_hazard_band else 0.0090,
            u_segs=36,
            v_segs=8,
            plane="xz",
            name=f"{name}_inner_bezel",
            material=band_mat,
        )
        .scale(1.0, 0.62, 1.0)
        .translate(0.0, 0.396, 0.0)
    )

    # 5. Iconic 1998 gently-domed hot-magenta explosive charge cap (`1bomb*` / Bomber pack match) seated in the well!
    charge_prof = [
        (0.000, 0.368),
        (0.144, 0.368),
        (0.145, 0.390),
        (0.136, 0.398),
        (0.106, 0.404),
        (0.064, 0.407),
        (0.000, 0.409),
    ]

    def _charge_tint(pos: np.ndarray, _nrm: np.ndarray) -> np.ndarray:
        r = np.hypot(pos[:, 0], pos[:, 2])
        edge = np.clip((r - 0.100) / 0.048, 0.0, 1.0)[:, None]
        hi = np.array([[1.00, 1.00, 1.00]], dtype=np.float64)
        lo = np.array([[0.72, 0.64, 0.86]], dtype=np.float64)
        return hi * (1.0 - edge) + lo * edge

    magenta_charge = tint_part(
        lathe(charge_prof, radial_segs=36, cap_bottom=False, cap_top=False, axis="y", name=f"{name}_charge_cap", material="item_bomb_magenta_charge").ensure_outward(),
        _charge_tint,
    )

    parts: List[MeshPart] = [base_cap, foot_ring, canister, upper_band, top_collar, inner_bezel, magenta_charge]

    # Machined armor rivets: 8 lower foot rivets & 8 compact hex bolts framing the wide team collar rim.
    for k in range(8):
        ang = 2.0 * math.pi * k / 8.0 + math.pi / 8.0
        ca, sa = math.cos(ang), math.sin(ang)
        parts.append(
            sphere(0.0076, u_segs=10, v_segs=8, name=f"{name}_foot_rivet_{k}", material=rivet_mat)
            .translate(0.149 * ca, 0.028, 0.149 * sa)
        )
        parts.append(
            cylinder(0.0088, 0.0088, 0.009, radial_segs=6, bevel=0.002, axis="y", name=f"{name}_collar_bolt_{k}", material=rivet_mat)
            .rotate_xyz(ry=ang)
            .translate(0.200 * ca, 0.400, 0.200 * sa)
        )

    # Stepped gunmetal + knurled brass hex fuse bushing seated cleanly at the center of the magenta charge!
    grommet = cylinder(0.042, 0.036, 0.019, radial_segs=20, bevel=0.004, axis="y", name=f"{name}_grommet", material="item_steel_dark").translate(0.0, 0.415, 0.0)
    brass_nut = cylinder(0.028, 0.026, 0.017, radial_segs=6, bevel=0.003, axis="y", name=f"{name}_brass_nut", material="item_gear_brass").translate(0.0, 0.428, 0.0)
    parts.extend([grommet, brass_nut])

    # 6. Bold twisted braided cotton S-curve fuse cord rising cleanly above the rim (`129..132` iconic silhouette)!
    fuse_pts = [
        (0.000, 0.432, 0.000),
        (-0.028, 0.494, -0.016),
        (-0.020, 0.560, -0.038),
        (+0.026, 0.616, -0.056),
        (+0.076, 0.646, -0.064),
    ]

    def _braid_fuse(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        dx = p[:, 0] - 0.010
        dz = p[:, 2] + 0.030
        ang = np.arctan2(dz, dx)
        h = p[:, 1]
        twist = 0.0016 * np.sin(h * 115.0 + ang * 3.0)
        r = np.maximum(1e-4, np.hypot(dx, dz))
        p[:, 0] += twist * (dx / r)
        p[:, 2] += twist * (dz / r)
        return p

    fuse = tint_part(
        curved_tube(fuse_pts, [0.0168, 0.0162, 0.0154, 0.0142, 0.0120], samples_per_seg=5, radial_segs=12, cap_rings=3, name=f"{name}_fuse", material="item_fuse_cord")
        .deform(_braid_fuse),
        lambda pos, _n: np.where(
            pos[:, 0:1] > 0.056,
            np.array([[0.32, 0.24, 0.20]]),
            np.array([[0.98, 0.96, 0.90]]) - 0.14 * np.clip((pos[:, 0:1] - 0.022) / 0.036, 0.0, 1.0),
        ) * np.ones((len(pos), 3), dtype=np.float64),
    )
    # Charred blackened ash collar + glowing incandescent molten ember bead right at the burning fuse end!
    tip_pos = (0.078, 0.647, -0.064)
    char_ring = sphere(0.0138, u_segs=12, v_segs=10, name=f"{name}_char_tip", material="item_charcoal_ember").translate(0.071, 0.645, -0.063)
    ember_bead = sphere(0.0132, u_segs=12, v_segs=10, name=f"{name}_ember_bead", material="item_flame_white").translate(*tip_pos)
    parts.extend([fuse, char_ring, ember_bead])
    sc.add("bomb_root", parts)

    # 7. Real-time GPU Blazing Sparkler emitter (`item_spark_volume`) anchored right at the burning fuse tip!
    spark_emitter = sphere(0.054, u_segs=12, v_segs=10, name=f"{name}_spark_emitter", material="item_spark_volume")
    sc.add("bomb_spark", spark_emitter)
    sc.set_node_parent("bomb_spark", "bomb_root")
    sc.set_node_transform("bomb_spark", translation=tip_pos)

    times = [0.00, 0.25, 0.50, 0.75, 1.00]
    sc.add_animation(
        "Idle",
        [
            AnimationChannel("bomb_spark", "scale", times, [(1.00, 1.00, 1.00), (1.06, 1.06, 1.06), (0.96, 0.96, 0.96), (1.04, 1.04, 1.04), (1.00, 1.00, 1.00)]),
        ],
    )
    return _finalize_item(sc, target_span=0.92)


def build_redbomb() -> SceneBuilder:
    return _build_team_bomb("item_redbomb", "item_bomb_shell_red", "item_bomb_dark_red", "item_bomb_trim_bright")


def build_greenbomb() -> SceneBuilder:
    return _build_team_bomb("item_greenbomb", "item_bomb_shell_green", "item_bomb_dark_green", "item_bomb_trim_bright")


def build_blackbomb() -> SceneBuilder:
    return _build_team_bomb(
        "item_blackbomb",
        "item_bomb_shell_black",
        "item_bomb_dark_black",
        "item_chrome_polished",
        gold_hazard_band=True,
    )


def build_bluebomb() -> SceneBuilder:
    return _build_team_bomb("item_bluebomb", "item_bomb_shell_blue", "item_bomb_dark_blue", "item_bomb_trim_bright")


def build_wallup04() -> SceneBuilder:
    """Blazing 3D Fire Wall: 100% pure ground-level flames with zero black scorch base (`134:wallup04`, matching 1998 `9fire01..05`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_wallup04")
    sc.set_node_transform("wallup04", translation=(0.0, 0.0, 0.0))

    # 1. Subtle inner flame-base core shimmer directly inside the flame plume (zero black scorch disc / zero campfire logs!).
    def _core_deform(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        ang = np.arctan2(p[:, 2], p[:, 0])
        jagged = 1.0 + 0.12 * np.sin(5.0 * ang + 0.4) + 0.07 * np.cos(7.0 * ang - 0.7)
        p[:, 0] *= jagged
        p[:, 2] *= jagged
        p[:, 1] = np.where(p[:, 1] > 0.0, p[:, 1] * 0.40, 0.0)
        return p

    sc.set_node_parent("fire_coals", "wallup04")
    sc.set_node_transform("fire_coals", translation=(0.0, 0.0, 0.0))
    ember_patch = (
        ellipsoid(0.16, 0.008, 0.13, u_segs=16, v_segs=6, name="fire_ground_glow", material="item_flame_core")
        .deform(_core_deform)
        .translate(0.0, 0.004, 0.0)
    )
    sc.add("fire_coals", [ember_patch])

    # 2. Full ground-hugging 3D volumetric fire emitter envelope (`item_fire_volume`):
    #    Seats roaring multi-plume GPU flames directly on the terrain (matching 1998 `9fire01..05`).
    def _emitter_envelope(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        u = np.clip((p[:, 1] + 0.46) / 0.92, 0.0, 1.0)
        taper = (0.90 + 0.26 * np.sin(np.minimum(1.0, u * 1.35) * math.pi * 0.65)) * ((1.0 - u) ** 0.58)
        p[:, 0] *= np.maximum(0.04, taper)
        p[:, 2] *= np.maximum(0.04, taper)
        p[:, 1] = 0.008 + u * 0.91
        return p

    sc.set_node_parent("fire_volume", "wallup04")
    sc.set_node_transform("fire_volume", translation=(0.0, 0.0, 0.0))
    sc.add(
        "fire_volume",
        [ellipsoid(0.45, 0.46, 0.33, u_segs=14, v_segs=12, name="wallup04_fire_emitter", material="item_fire_volume").deform(_emitter_envelope)],
    )

    times = [0.00, 0.35, 0.70, 1.05, 1.40]
    sc.add_animation(
        "Idle",
        [
            AnimationChannel(
                "fire_coals",
                "scale",
                times,
                [(1.00, 1.00, 1.00), (1.04, 1.00, 1.04), (0.96, 1.00, 0.96), (1.05, 1.00, 1.05), (1.00, 1.00, 1.00)],
            ),
        ],
        replace=True,
    )
    return _finalize_item(sc, target_span=0.92)


# ---------------------------------------------------------------------------
# 5 Canonical 1998 Swimmer Mud Bridges (`34:bridge1` .. `38:bridge4b`)
# ---------------------------------------------------------------------------

def _build_mud_lobe(
    name: str,
    *,
    cx: float,
    cz: float,
    rx: float,
    rz: float,
    h_top: float,
    seed: float,
    scallop: bool = False,
    notch_ang: float | None = None,
    notch_depth: float = 0.54,
    segs: int = 24,
    c_rim: Tuple[float, float, float] = (0.48, 0.44, 0.42),
    c_mid: Tuple[float, float, float] = (0.76, 0.70, 0.65),
    c_top: Tuple[float, float, float] = (0.96, 0.89, 0.82),
    material: str = "item_bridge_mud",
) -> MeshPart:
    """Build one watertight grounded mud-bridge lobe ported from `demo_actions.js` onto Y >= 0.0."""
    # Respect active LOD profile cleanly while staying watertight and smooth.
    try:
        from ..mesh_core import get_lod
    except ImportError:
        from mesh_core import get_lod  # type: ignore
    lod = get_lod()
    n_segs = max(14, int(round(segs * 0.78))) if lod == "item_game" else max(10, int(segs))

    rings = (
        (0.000, 1.00, c_rim),
        (h_top * 0.36, 0.95, c_rim),
        (h_top * 0.72, 0.83, c_mid),
        (h_top * 0.93, 0.54, c_top),
        (h_top * 0.98, 0.24, c_top),
    )
    pos_l: List[Tuple[float, float, float]] = []
    uv_l: List[Tuple[float, float]] = []
    col_l: List[Tuple[float, float, float]] = []

    for r_idx, (ry, sc, col_base) in enumerate(rings):
        for s_idx in range(n_segs):
            ang = (s_idx / float(n_segs)) * 2.0 * math.pi
            ca, sa = math.cos(ang), math.sin(ang)
            if scallop:
                sq = 1.0 / ((abs(ca) ** 3.1 + abs(sa) ** 3.1) ** (1.0 / 3.1))
                shape = 1.0 - 0.095 * math.cos(ang * 4.0) + 0.055 * math.sin(ang * 3.0 + seed) + 0.036 * math.cos(ang * 5.0 - seed * 1.4)
            else:
                sq = 1.0
                shape = 1.0 + 0.14 * math.sin(ang * 3.0 + seed) + 0.09 * math.cos(ang * 5.0 + seed * 1.7)
            if notch_ang is not None:
                da = math.atan2(math.sin(ang - notch_ang), math.cos(ang - notch_ang))
                shape *= 1.0 - notch_depth * math.exp(-(da * da) / 0.36)
            x = cx + ca * sq * rx * sc * shape
            z = cz + sa * sq * rz * sc * shape
            lump = (
                0.011 * math.sin(x * 11.5 + z * 8.7 + seed) * math.cos(z * 10.4 - x * 6.5)
                + 0.005 * math.sin(x * 23.0 - z * 19.0)
            ) if r_idx >= 2 else 0.0
            y = max(0.0, ry + lump)
            mottle = 0.82 + 0.28 * (0.5 + 0.5 * math.sin(x * 11.3 + z * 9.7 + seed * 2.1) * math.cos(z * 12.1 - x * 7.9))
            pos_l.append((x, y, z))
            uv_l.append((x * 1.4 + 0.5, z * 1.4 + 0.5))
            col_l.append((
                min(1.0, col_base[0] * mottle),
                min(1.0, col_base[1] * mottle),
                min(1.0, col_base[2] * mottle),
            ))

    top_center_idx = len(pos_l)
    pos_l.append((cx, h_top, cz))
    uv_l.append((cx * 1.4 + 0.5, cz * 1.4 + 0.5))
    col_l.append((min(1.0, c_top[0] * 1.04), min(1.0, c_top[1] * 1.04), min(1.0, c_top[2] * 1.04)))

    bot_center_idx = len(pos_l)
    pos_l.append((cx, 0.0, cz))
    uv_l.append((cx * 1.4 + 0.5, cz * 1.4 + 0.5))
    col_l.append(c_rim)

    tris: List[Tuple[int, int, int]] = []
    for r_idx in range(len(rings) - 1):
        b0 = r_idx * n_segs
        b1 = (r_idx + 1) * n_segs
        for s_idx in range(n_segs):
            ns = (s_idx + 1) % n_segs
            tris.append((b0 + s_idx, b1 + ns, b0 + ns))
            tris.append((b0 + s_idx, b1 + s_idx, b1 + ns))
    top_ring = (len(rings) - 1) * n_segs
    for s_idx in range(n_segs):
        ns = (s_idx + 1) % n_segs
        tris.append((top_ring + s_idx, top_center_idx, top_ring + ns))
        tris.append((bot_center_idx, s_idx, ns))

    pos_arr = np.asarray(pos_l, dtype=np.float32)
    idx_arr = ensure_outward_winding(pos_arr, np.asarray(tris, dtype=np.uint32).reshape(-1))
    nrm_arr = recompute_smooth_normals(pos_arr, idx_arr)
    part = MeshPart(name, material, pos_arr, nrm_arr, idx_arr, uvs=np.asarray(uv_l, dtype=np.float32))
    c_arr = np.clip(np.asarray(col_l, dtype=np.float32), 0.10, 1.0)
    part.colors = c_arr
    part._base_tint = c_arr.copy()
    return part


def _finalize_bridge(sc: SceneBuilder, *, max_footprint: float) -> SceneBuilder:
    """Center X/Z, fit strictly inside `max_footprint` (<= 1.0 tile), and seat min_y cleanly on Y = 0.0."""
    bmin, bmax = sc.bounds()
    hx = float(bmax[0] - bmin[0])
    hz = float(bmax[2] - bmin[2])
    h_span = max(hx, hz)
    if h_span > 1e-6:
        s = max_footprint / h_span
        sc.scale_all(s, 1.0, s)
    bmin, bmax = sc.bounds()
    cx = 0.5 * float(bmin[0] + bmax[0])
    cz = 0.5 * float(bmin[2] + bmax[2])
    sc.translate_all(-cx, -float(bmin[1]), -cz)
    return sc


def build_bridge1() -> SceneBuilder:
    """Stage 1 Pure Mud Bridge: emerging wet dark-mud clod & silt ring (`34:bridge1`, zero wood planks)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge1")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge1_silt_pad",
            cx=0.0, cz=0.0, rx=0.25, rz=0.23, h_top=0.044, seed=1.1,
            scallop=False, notch_ang=0.65,
            c_rim=(0.24, 0.23, 0.25), c_mid=(0.40, 0.36, 0.33), c_top=(0.58, 0.51, 0.45),
        ),
        _build_mud_lobe(
            "bridge1_clod",
            cx=-0.04, cz=-0.03, rx=0.13, rz=0.11, h_top=0.058, seed=3.7,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.50, 0.44, 0.38), c_top=(0.68, 0.60, 0.52),
        ),
        _build_mud_lobe(
            "bridge1_clod_b",
            cx=+0.08, cz=+0.06, rx=0.08, rz=0.07, h_top=0.048, seed=5.2,
            c_rim=(0.28, 0.25, 0.24), c_mid=(0.46, 0.40, 0.36), c_top=(0.62, 0.54, 0.48),
        ),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.52)


def build_bridge2() -> SceneBuilder:
    """Stage 2 Pure Mud Bridge: growing twin wet dark-mud clods packed above water (`35:bridge2`, zero wood planks)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge2")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge2_main_pad",
            cx=-0.05, cz=-0.04, rx=0.31, rz=0.28, h_top=0.058, seed=2.3,
            scallop=False, notch_ang=0.90,
            c_rim=(0.26, 0.24, 0.24), c_mid=(0.48, 0.42, 0.37), c_top=(0.66, 0.58, 0.50),
        ),
        _build_mud_lobe(
            "bridge2_clod_se",
            cx=+0.11, cz=+0.08, rx=0.20, rz=0.18, h_top=0.068, seed=4.1,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.54, 0.47, 0.41), c_top=(0.72, 0.63, 0.55),
        ),
        _build_mud_lobe(
            "bridge2_clod_nw",
            cx=-0.12, cz=-0.09, rx=0.14, rz=0.13, h_top=0.066, seed=6.4,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.52, 0.46, 0.40), c_top=(0.70, 0.61, 0.53),
        ),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.64)


def build_bridge3() -> SceneBuilder:
    """Stage 3 Pure Mud Bridge: 3/4-built lumpy wet dark-mud causeway with SE water notch (`36:bridge3`, zero wood planks)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge3")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge3_main_pad",
            cx=-0.03, cz=-0.02, rx=0.43, rz=0.40, h_top=0.070, seed=3.2,
            scallop=True, notch_ang=0.85,
            c_rim=(0.28, 0.25, 0.24), c_mid=(0.52, 0.46, 0.40), c_top=(0.70, 0.62, 0.54),
        ),
        _build_mud_lobe(
            "bridge3_clod_sw",
            cx=-0.14, cz=+0.10, rx=0.23, rz=0.20, h_top=0.082, seed=5.4,
            c_rim=(0.32, 0.29, 0.26), c_mid=(0.56, 0.49, 0.43), c_top=(0.74, 0.66, 0.58),
        ),
        _build_mud_lobe(
            "bridge3_clod_ne",
            cx=+0.10, cz=-0.12, rx=0.21, rz=0.18, h_top=0.080, seed=7.1,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.54, 0.47, 0.41), c_top=(0.72, 0.64, 0.56),
        ),
        _build_mud_lobe(
            "bridge3_ridge_mid",
            cx=-0.04, cz=-0.02, rx=0.18, rz=0.16, h_top=0.086, seed=1.9,
            c_rim=(0.32, 0.28, 0.26), c_mid=(0.56, 0.50, 0.44), c_top=(0.76, 0.67, 0.59),
        ),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.86)


def build_bridge4() -> SceneBuilder:
    """Stage 4 Complete Pure Mud Bridge: full 1x1 sturdy tamped wet dark-mud causeway (`37:bridge4`, zero wood planks)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge4")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge4_main_pad",
            cx=0.0, cz=0.0, rx=0.47, rz=0.47, h_top=0.076, seed=0.8,
            scallop=True, notch_ang=None,
            c_rim=(0.28, 0.25, 0.24), c_mid=(0.52, 0.46, 0.40), c_top=(0.70, 0.62, 0.54),
        ),
        _build_mud_lobe(
            "bridge4_clod_nw",
            cx=-0.16, cz=-0.14, rx=0.23, rz=0.20, h_top=0.090, seed=2.7,
            c_rim=(0.32, 0.28, 0.26), c_mid=(0.56, 0.49, 0.43), c_top=(0.75, 0.66, 0.58),
        ),
        _build_mud_lobe(
            "bridge4_clod_se",
            cx=+0.16, cz=+0.13, rx=0.22, rz=0.21, h_top=0.088, seed=6.1,
            c_rim=(0.32, 0.28, 0.26), c_mid=(0.55, 0.48, 0.42), c_top=(0.74, 0.65, 0.57),
        ),
        _build_mud_lobe(
            "bridge4_clod_ne",
            cx=+0.14, cz=-0.15, rx=0.20, rz=0.18, h_top=0.086, seed=4.3,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.54, 0.47, 0.41), c_top=(0.72, 0.64, 0.56),
        ),
        _build_mud_lobe(
            "bridge4_clod_sw",
            cx=-0.15, cz=+0.15, rx=0.20, rz=0.19, h_top=0.085, seed=8.2,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.53, 0.47, 0.41), c_top=(0.71, 0.63, 0.55),
        ),
        _build_mud_lobe(
            "bridge4_crown_mound",
            cx=0.00, cz=0.00, rx=0.24, rz=0.22, h_top=0.092, seed=1.4,
            c_rim=(0.34, 0.30, 0.27), c_mid=(0.58, 0.51, 0.45), c_top=(0.77, 0.68, 0.60),
        ),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=1.00)


def build_bridge4b() -> SceneBuilder:
    """Weathered Pure Mud Bridge Variant: settled organic dark-mud lobes (`38:bridge4b`, zero wood planks)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge4b")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge4b_main_pad",
            cx=+0.01, cz=-0.01, rx=0.45, rz=0.46, h_top=0.072, seed=4.9,
            scallop=True, notch_ang=2.35, notch_depth=0.20,
            c_rim=(0.26, 0.24, 0.23), c_mid=(0.48, 0.43, 0.38), c_top=(0.66, 0.58, 0.51),
        ),
        _build_mud_lobe(
            "bridge4b_clod_ne",
            cx=+0.15, cz=-0.12, rx=0.22, rz=0.20, h_top=0.084, seed=7.3,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.52, 0.46, 0.40), c_top=(0.70, 0.62, 0.54),
        ),
        _build_mud_lobe(
            "bridge4b_clod_sw",
            cx=-0.13, cz=+0.14, rx=0.21, rz=0.19, h_top=0.082, seed=8.8,
            c_rim=(0.30, 0.27, 0.25), c_mid=(0.51, 0.45, 0.39), c_top=(0.69, 0.61, 0.53),
        ),
        _build_mud_lobe(
            "bridge4b_clod_nw",
            cx=-0.14, cz=-0.13, rx=0.18, rz=0.17, h_top=0.080, seed=3.1,
            c_rim=(0.28, 0.25, 0.24), c_mid=(0.50, 0.44, 0.38), c_top=(0.67, 0.59, 0.52),
        ),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.96)
