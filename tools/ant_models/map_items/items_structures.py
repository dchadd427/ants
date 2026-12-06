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
    """Vivid glossy team-colored ordnance canister (`129..132`) with full-colored blast dome,
    high-contrast metallic framing rings, braided fuse & real-time GPU sparkler.

    Uses `TeamSlotMaterialSpec` (`team_slot=1` shell + `team_slot=2` deep accent) so every
    planted bomb is instantly distinguishable across grass/dirt/sand/stone AND tracks custom
    `--team-colors` live in `Renderer3D`."""
    register_item_materials()
    sc = SceneBuilder(name=name)
    sc.set_node_transform("bomb_root", translation=(0.0, 0.0, 0.0))

    # 1. Grounded deep-shaded lower foot skirt & slim brushed-steel base clamp ring.
    base_prof = [
        (0.000, 0.000),
        (0.116, 0.000),
        (0.138, 0.015),
        (0.146, 0.046),
        (0.142, 0.052),
    ]
    base_cap = lathe(base_prof, radial_segs=32, cap_bottom=False, cap_top=True, axis="y", name=f"{name}_base", material=dark_mat)
    foot_ring = torus_arc(0.144, 0.0075, u_segs=32, v_segs=10, plane="xz", name=f"{name}_foot_ring", material=trim_mat).translate(0.0, 0.046, 0.0)

    # 2. Broad, sunlit full-colored powder-coat ordnance canister body (zero dark steel cage hiding team hue!).
    body_prof = [
        (0.142, 0.048),
        (0.154, 0.112),
        (0.164, 0.190),
        (0.174, 0.272),
        (0.182, 0.346),
    ]
    canister = gradient_y_tint(
        lathe(body_prof, radial_segs=36, cap_bottom=True, cap_top=True, axis="y", name=f"{name}_body", material=shell_mat),
        (0.88, 0.88, 0.90),
        (1.00, 1.00, 1.00),
    )

    parts: List[MeshPart] = [base_cap, foot_ring, canister]

    # 3. Equatorial framing bands: gleaming Gold + obsidian hazard band on Black bomb (unmistakable vs
    #    dark dirt, Blue, and Green!), or sleek brushed-steel clamp rings framing a rich two-tone team belly band.
    if gold_hazard_band:
        gold_band = cylinder(
            0.163, 0.174, 0.092, radial_segs=36, bevel=0.005, axis="y",
            name=f"{name}_gold_band", material="item_bomb_gold_trim",
        ).translate(0.0, 0.194, 0.0)
        lo_clamp = torus_arc(0.162, 0.0075, u_segs=36, v_segs=10, plane="xz", name=f"{name}_lo_clamp", material=trim_mat).translate(0.0, 0.148, 0.0)
        hi_clamp = torus_arc(0.174, 0.0075, u_segs=36, v_segs=10, plane="xz", name=f"{name}_hi_clamp", material=trim_mat).translate(0.0, 0.240, 0.0)
        parts.extend([gold_band, lo_clamp, hi_clamp])
        # 8 bold diagonal-cut obsidian hazard blocks around the gleaming gold belly band!
        for k in range(8):
            ang = 2.0 * math.pi * k / 8.0
            ca, sa = math.cos(ang), math.sin(ang)
            blk = (
                rounded_box(0.031, 0.068, 0.014, bevel=0.003, segs=2, name=f"{name}_hazard_{k}", material=dark_mat)
                .rotate_xyz(rz=+0.28)
                .rotate_xyz(ry=math.atan2(ca, sa))
                .translate(0.170 * ca, 0.194, 0.170 * sa)
            )
            parts.append(blk)
    else:
        # Subtle recessed deeper-team belly accent framed by slim machined-steel ordnance rings
        accent_band = cylinder(
            0.162, 0.172, 0.072, radial_segs=36, bevel=0.004, axis="y",
            name=f"{name}_team_accent_band", material=dark_mat,
        ).translate(0.0, 0.194, 0.0)
        lo_clamp = torus_arc(0.162, 0.0068, u_segs=36, v_segs=10, plane="xz", name=f"{name}_lo_clamp", material=trim_mat).translate(0.0, 0.156, 0.0)
        hi_clamp = torus_arc(0.173, 0.0068, u_segs=36, v_segs=10, plane="xz", name=f"{name}_hi_clamp", material=trim_mat).translate(0.0, 0.232, 0.0)
        parts.extend([accent_band, lo_clamp, hi_clamp])

    # 4. HUGE full-colored domed top blast cap (the #1 surface seen from 53-deg gameplay zoom!).
    cap_prof = [
        (0.174, 0.340),
        (0.196, 0.354),
        (0.200, 0.382),
        (0.192, 0.414),
        (0.170, 0.436),
        (0.130, 0.449),
        (0.072, 0.454),
        (0.044, 0.450),
        (0.000, 0.448),
    ]
    team_cap = gradient_y_tint(
        lathe(cap_prof, radial_segs=40, cap_bottom=True, cap_top=False, axis="y", name=f"{name}_dome", material=shell_mat),
        (0.92, 0.92, 0.94),
        (1.00, 1.00, 1.00),
    )
    # Slim brushed-steel shoulder collar ring separating dome from body without overpowering team color
    cap_seal = torus_arc(0.192, 0.0078, u_segs=36, v_segs=10, plane="xz", name=f"{name}_cap_seal", material=trim_mat).translate(0.0, 0.348, 0.0)
    parts.extend([team_cap, cap_seal])

    if gold_hazard_band:
        # Bold gleaming gold overhead crown ring & gold dome rivets for instant Black-bomb top-down recognition!
        crown_ring = torus_arc(0.126, 0.021, u_segs=32, v_segs=10, plane="xz", name=f"{name}_crown_gold", material="item_bomb_gold_trim").scale(1.0, 0.56, 1.0).translate(0.0, 0.447, 0.0)
        parts.append(crown_ring)
        bolt_mat = "item_bomb_gold_trim"
    else:
        # Subtle machined-steel fuse collar ring & bolts, keeping 92% of the top dome pure vivid team color!
        inner_ring = torus_arc(0.068, 0.0085, u_segs=28, v_segs=8, plane="xz", name=f"{name}_inner_ring", material=trim_mat).scale(1.0, 0.56, 1.0).translate(0.0, 0.453, 0.0)
        parts.append(inner_ring)
        bolt_mat = trim_mat

    # Machined armor rivets: 8 lower foot rivets & 8 top hex bolts framing the dome rim.
    for k in range(8):
        ang = 2.0 * math.pi * k / 8.0 + math.pi / 8.0
        ca, sa = math.cos(ang), math.sin(ang)
        parts.append(
            sphere(0.0075, u_segs=10, v_segs=8, name=f"{name}_foot_rivet_{k}", material=trim_mat)
            .translate(0.144 * ca, 0.030, 0.144 * sa)
        )
        parts.append(
            cylinder(0.010, 0.010, 0.012, radial_segs=6, bevel=0.002, axis="y", name=f"{name}_cap_bolt_{k}", material=bolt_mat)
            .rotate_xyz(ry=ang)
            .translate(0.155 * ca, 0.439, 0.155 * sa)
        )

    # Stepped gunmetal + knurled brass hex fuse bushing seated cleanly in the blast cap top!
    grommet = cylinder(0.048, 0.042, 0.022, radial_segs=20, bevel=0.004, axis="y", name=f"{name}_grommet", material="item_steel_dark").translate(0.0, 0.454, 0.0)
    brass_nut = cylinder(0.032, 0.030, 0.020, radial_segs=6, bevel=0.003, axis="y", name=f"{name}_brass_nut", material="item_gear_brass").translate(0.0, 0.470, 0.0)
    parts.extend([grommet, brass_nut])

    # 5. Compact twisted braided cotton fuse cord sweeping gracefully up-left then arcing up-right (`129..132`)!
    fuse_pts = [
        (0.000, 0.474, 0.000),
        (-0.024, 0.514, -0.005),
        (-0.020, 0.556, 0.004),
        (0.022, 0.586, 0.009),
        (0.066, 0.588, 0.008),
    ]

    def _braid_fuse(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        ang = np.arctan2(p[:, 2], p[:, 0])
        h = p[:, 1]
        twist = 0.0018 * np.sin(h * 115.0 + ang * 3.0)
        r = np.maximum(1e-4, np.hypot(p[:, 0], p[:, 2]))
        p[:, 0] += twist * (p[:, 0] / r)
        p[:, 2] += twist * (p[:, 2] / r)
        return p

    fuse = tint_part(
        curved_tube(fuse_pts, [0.0155, 0.0148, 0.0142, 0.0132, 0.0112], samples_per_seg=5, radial_segs=12, cap_rings=3, name=f"{name}_fuse", material="item_fuse_cord")
        .deform(_braid_fuse),
        lambda pos, _n: np.where(
            pos[:, 0:1] > 0.048,
            np.array([[0.32, 0.24, 0.20]]),
            np.array([[0.98, 0.96, 0.90]]) - 0.14 * np.clip((pos[:, 0:1] - 0.018) / 0.036, 0.0, 1.0),
        ) * np.ones((len(pos), 3), dtype=np.float64),
    )
    # Charred blackened ash collar + glowing incandescent molten ember bead right at the burning fuse end!
    tip_pos = (0.068, 0.588, 0.008)
    char_ring = sphere(0.0135, u_segs=12, v_segs=10, name=f"{name}_char_tip", material="item_charcoal_ember").translate(0.062, 0.588, 0.008)
    ember_bead = sphere(0.013, u_segs=12, v_segs=10, name=f"{name}_ember_bead", material="item_flame_white").translate(*tip_pos)
    parts.extend([fuse, char_ring, ember_bead])
    sc.add("bomb_root", parts)

    # 6. Real-time GPU Blazing Sparkler emitter (`item_spark_volume`) anchored right at the burning fuse tip!
    spark_emitter = sphere(0.056, u_segs=12, v_segs=10, name=f"{name}_spark_emitter", material="item_spark_volume")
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
    """Blazing 3D Fire Wall: scorched charred wood & pulsing ember coal bed + GPU volumetric fire emitter (`134:wallup04`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_wallup04")
    sc.set_node_transform("wallup04", translation=(0.0, 0.0, 0.0))

    # 1. Grounded scorched earth crater, ash mound & charred kindling sticks matching the dark base of `134:wallup04`.
    def _scorch_deform(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        ang = np.arctan2(p[:, 2], p[:, 0])
        r = np.hypot(p[:, 0], p[:, 2])
        jagged = 1.0 + 0.14 * np.sin(5.0 * ang + 0.4) + 0.08 * np.cos(8.0 * ang - 0.7)
        p[:, 0] *= jagged
        p[:, 2] *= jagged
        top_mask = p[:, 1] > 0.0
        bump = 0.018 * np.sin(p[:, 0] * 26.0 + p[:, 2] * 19.0) * np.cos(p[:, 2] * 22.0 - p[:, 0] * 13.0)
        p[:, 1] = np.where(top_mask, p[:, 1] + bump * np.clip(1.0 - r * 1.3, 0.2, 1.0), p[:, 1] * 0.10)
        return p

    base_parts: List[MeshPart] = []
    scorch_bed = (
        ellipsoid(0.41, 0.056, 0.28, u_segs=28, v_segs=12, name="fire_scorch_bed", material="item_charcoal_ember")
        .deform(_scorch_deform)
        .translate(0.0, 0.030, 0.0)
    )
    # Warm underlit radial ash-to-ember tint on the scorch mound so the fire bed glows hot in the center!
    tint_part(
        scorch_bed,
        lambda pos, _nrm: np.column_stack([
            0.38 + 0.62 * np.clip(1.0 - np.hypot(pos[:, 0] / 0.34, pos[:, 2] / 0.25), 0.0, 1.0),
            0.26 + 0.24 * np.clip(1.0 - np.hypot(pos[:, 0] / 0.34, pos[:, 2] / 0.25), 0.0, 1.0),
            0.20 + 0.05 * np.clip(1.0 - np.hypot(pos[:, 0] / 0.34, pos[:, 2] / 0.25), 0.0, 1.0),
        ]),
    )
    base_parts.append(scorch_bed)

    # Stacked charred firewood sticks & jagged burnt roots anchored around the scorch bed (`wallup04` dark brown base!).
    kindling_specs = (
        (-0.22, 0.036, +0.11, 0.24, 0.028, +0.20, +0.42, +0.14),
        (+0.21, 0.036, +0.10, 0.25, 0.028, -0.18, -0.46, -0.15),
        (-0.08, 0.048, +0.14, 0.28, 0.029, +0.15, +0.12, +0.18),
        (+0.10, 0.044, -0.13, 0.26, 0.028, -0.14, -0.28, -0.15),
        (-0.14, 0.042, -0.12, 0.24, 0.026, +0.18, +0.58, +0.12),
        (+0.02, 0.030, +0.18, 0.16, 0.023, +0.08, +1.35, -0.10),
        (-0.28, 0.028, -0.02, 0.17, 0.022, -0.10, +0.85, +0.16),
        (+0.28, 0.028, -0.04, 0.17, 0.022, +0.12, -0.78, -0.14),
        (0.00, 0.056, +0.02, 0.30, 0.027, +0.06, -0.22, +0.10),
        (-0.02, 0.054, -0.03, 0.28, 0.026, -0.08, +0.62, -0.12),
    )
    for idx, (kx, ky, kz, klen, krad, rx, ry, rz) in enumerate(kindling_specs):
        log = (
            curved_tube(
                [(-0.5 * klen, 0.0, 0.0), (0.0, 0.012, 0.008), (+0.5 * klen, -0.005, -0.005)],
                [krad * 0.78, krad, krad * 0.62],
                samples_per_seg=2,
                radial_segs=8,
                name=f"fire_char_stick_{idx}",
                material="item_charcoal_ember",
            )
            .rotate_xyz(rx=rx, ry=ry, rz=rz)
            .translate(kx, ky, kz)
        )
        base_parts.append(log)

    # Craggy blackened charcoal lumps framing the glowing coal pit.
    char_lumps = (
        (-0.25, 0.042, +0.07, 0.046),
        (+0.25, 0.042, +0.06, 0.044),
        (-0.18, 0.046, -0.13, 0.048),
        (+0.19, 0.046, -0.12, 0.046),
        (-0.04, 0.040, +0.19, 0.042),
        (+0.07, 0.040, -0.18, 0.042),
    )
    for idx, (lx, ly, lz, lrad) in enumerate(char_lumps):
        base_parts.append(
            superellipsoid(lrad, lrad * 0.62, lrad * 0.84, e1=0.62, e2=0.68, u_segs=8, v_segs=6, name=f"fire_char_lump_{idx}", material="item_charcoal_ember")
            .rotate_xyz(rx=0.2 * idx, ry=0.9 * idx)
            .translate(lx, ly, lz)
        )
    sc.add("wallup04", base_parts)

    # 2. Smoldering glowing ember coals tucked deeply inside the charred kindling pit (subtle organic heat breath!).
    coal_specs = (
        (-0.15, 0.044, +0.08, 0.036, "item_flame_spark"),
        (-0.07, 0.052, +0.09, 0.044, "item_flame_spark"),
        (+0.04, 0.054, +0.08, 0.046, "item_flame_spark"),
        (+0.14, 0.046, +0.07, 0.036, "item_flame_spark"),
        (+0.18, 0.040, +0.01, 0.032, "item_flame_spark"),
        (-0.18, 0.040, -0.02, 0.032, "item_flame_spark"),
        (-0.10, 0.048, -0.09, 0.040, "item_flame_spark"),
        (+0.08, 0.050, -0.09, 0.042, "item_flame_spark"),
        (-0.04, 0.060, +0.01, 0.056, "item_flame_core"),
        (+0.05, 0.058, -0.01, 0.054, "item_flame_core"),
        (0.00, 0.058, +0.03, 0.052, "item_flame_core"),
    )
    sc.set_node_parent("fire_coals", "wallup04")
    sc.set_node_transform("fire_coals", translation=(0.0, 0.0, 0.0))
    coal_parts: List[MeshPart] = []
    for idx, (cx, cy, cz, crad, cmat) in enumerate(coal_specs):
        c_mesh = (
            superellipsoid(crad, crad * 0.56, crad * 0.86, e1=0.64, e2=0.70, u_segs=8, v_segs=6, name=f"fire_coal_{idx}", material=cmat)
            .rotate_xyz(ry=idx * 0.7)
            .translate(cx, cy, cz)
        )
        # Glowing hot underside -> darker smoldering ash-crusted top on outer coals so they look like real burning embers!
        if cmat == "item_flame_spark":
            gradient_y_tint(c_mesh, (1.00, 0.52, 0.14), (0.48, 0.16, 0.06))
        coal_parts.append(c_mesh)
    sc.add("fire_coals", coal_parts)

    # 3. Data-driven 3D volumetric fire emitter envelope (`item_fire_volume`):
    #    - Sets exact camera-framing bounds (0.78 x 0.92 x 0.56) and serves as a clean translucent flame silhouette in external glTF viewers.
    #    - In Ants WebGL2 (`viewer_render.js`), automatically spawns 280+ real-time rising GPU fire plumes, curling wisps, smoke & rising sparks!
    def _emitter_envelope(pos: np.ndarray) -> np.ndarray:
        p = pos.copy()
        u = np.clip((p[:, 1] + 0.44) / 0.88, 0.0, 1.0)
        taper = (0.82 + 0.30 * np.sin(np.minimum(1.0, u * 1.35) * math.pi * 0.65)) * ((1.0 - u) ** 0.62)
        p[:, 0] *= np.maximum(0.04, taper)
        p[:, 2] *= np.maximum(0.04, taper)
        p[:, 1] = 0.05 + u * 0.87
        return p

    sc.set_node_parent("fire_volume", "wallup04")
    sc.set_node_transform("fire_volume", translation=(0.0, 0.0, 0.0))
    sc.add(
        "fire_volume",
        [ellipsoid(0.42, 0.44, 0.27, u_segs=14, v_segs=12, name="wallup04_fire_emitter", material="item_fire_volume").deform(_emitter_envelope)],
    )

    # Gentle organic breathing pulse on the glowing coal hearth (actual rising fire & dissipating sparks run smoothly at 60 FPS on GPU!).
    times = [0.00, 0.35, 0.70, 1.05, 1.40]
    sc.add_animation(
        "Idle",
        [
            AnimationChannel(
                "fire_coals",
                "scale",
                times,
                [(1.00, 1.00, 1.00), (1.03, 1.07, 1.03), (0.98, 0.96, 0.98), (1.04, 1.08, 1.04), (1.00, 1.00, 1.00)],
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


def _bridge_plank(
    name: str,
    length: float,
    width: float,
    height: float,
    *,
    mat: str = "item_wood_stick",
    tint_rgb: Tuple[float, float, float] = (0.72, 0.62, 0.52),
) -> MeshPart:
    """Rough hand-laid driftwood plank / twig slat pressed into a mud bridge deck."""
    plank = rounded_box(length, height, width, bevel=min(0.006, 0.30 * height), segs=1, name=name, material=mat)
    return tint_part(plank, lambda p, _n, c=tint_rgb: np.tile(np.asarray(c, dtype=np.float64), (len(p), 1)))


def _bridge_reed(name: str, x: float, y: float, z: float, height: float, lean_x: float, lean_z: float) -> MeshPart:
    """Small pond marsh reed sprig poking out of wet bridge mud."""
    pts = [
        (x, y, z),
        (x + 0.45 * lean_x, y + 0.55 * height, z + 0.45 * lean_z),
        (x + lean_x, y + height, z + lean_z),
    ]
    return curved_tube(pts, [0.011, 0.008, 0.003], samples_per_seg=2, radial_segs=6, cap_rings=2, name=name, material="item_grass_blade")


def build_bridge1() -> SceneBuilder:
    """Stage 1 Mud Bridge: churned silt patch, emerging first mud clod, and marsh reeds (`34:bridge1`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge1")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge1_silt_pad",
            cx=0.0, cz=0.0, rx=0.25, rz=0.23, h_top=0.044, seed=1.1,
            scallop=False, notch_ang=0.65,
            c_rim=(0.30, 0.34, 0.58), c_mid=(0.44, 0.44, 0.56), c_top=(0.66, 0.60, 0.56),
        ),
        _build_mud_lobe(
            "bridge1_clod",
            cx=-0.04, cz=-0.03, rx=0.11, rz=0.10, h_top=0.056, seed=3.7,
            c_rim=(0.44, 0.40, 0.38), c_mid=(0.66, 0.60, 0.55), c_top=(0.82, 0.74, 0.68),
        ),
        _bridge_reed("bridge1_reed_0", -0.10, 0.020, -0.06, 0.058, -0.026, -0.018),
        _bridge_reed("bridge1_reed_1", +0.06, 0.018, -0.10, 0.052, +0.024, -0.022),
        _bridge_reed("bridge1_reed_2", -0.05, 0.018, +0.09, 0.046, -0.018, +0.024),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.52)


def build_bridge2() -> SceneBuilder:
    """Stage 2 Mud Bridge: twin wet mud clods, marsh reeds, and first rough twig planks (`35:bridge2`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge2")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge2_main_pad",
            cx=-0.05, cz=-0.04, rx=0.31, rz=0.27, h_top=0.056, seed=2.3,
            scallop=False, notch_ang=0.90,
            c_rim=(0.36, 0.36, 0.50), c_mid=(0.64, 0.58, 0.54), c_top=(0.86, 0.79, 0.72),
        ),
        _build_mud_lobe(
            "bridge2_clod_se",
            cx=+0.11, cz=+0.08, rx=0.19, rz=0.17, h_top=0.064, seed=4.1,
            c_rim=(0.44, 0.40, 0.38), c_mid=(0.72, 0.66, 0.60), c_top=(0.92, 0.84, 0.76),
        ),
        _bridge_plank("bridge2_plank_0", 0.34, 0.066, 0.018, tint_rgb=(0.68, 0.56, 0.44)).rotate_xyz(rx=0.04, ry=-0.42, rz=0.03).translate(-0.04, 0.056, -0.03),
        _bridge_plank("bridge2_plank_1", 0.28, 0.058, 0.016, tint_rgb=(0.56, 0.44, 0.34)).rotate_xyz(rx=-0.03, ry=-0.28, rz=-0.04).translate(+0.05, 0.060, +0.07),
        _bridge_reed("bridge2_reed_0", -0.22, 0.018, +0.08, 0.062, -0.030, +0.020),
        _bridge_reed("bridge2_reed_1", +0.18, 0.016, -0.14, 0.054, +0.025, -0.022),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.64)


def build_bridge3() -> SceneBuilder:
    """Stage 3 Mud Bridge: 3/4-built scalloped mud pad with SE water notch and rough planks (`36:bridge3`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge3")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge3_main_pad",
            cx=-0.03, cz=-0.02, rx=0.43, rz=0.40, h_top=0.068, seed=3.2,
            scallop=True, notch_ang=0.85,
            c_rim=(0.42, 0.39, 0.40), c_mid=(0.74, 0.67, 0.62), c_top=(0.94, 0.86, 0.78),
        ),
        _build_mud_lobe(
            "bridge3_clod_sw",
            cx=-0.14, cz=+0.10, rx=0.22, rz=0.19, h_top=0.078, seed=5.4,
            c_rim=(0.46, 0.42, 0.40), c_mid=(0.76, 0.69, 0.63), c_top=(0.98, 0.90, 0.82),
        ),
        _bridge_plank("bridge3_plank_0", 0.56, 0.086, 0.022, tint_rgb=(0.74, 0.62, 0.48)).rotate_xyz(rx=0.02, ry=-0.14, rz=0.02).translate(-0.04, 0.070, -0.14),
        _bridge_plank("bridge3_plank_1", 0.50, 0.082, 0.021, tint_rgb=(0.68, 0.56, 0.44)).rotate_xyz(rx=-0.02, ry=+0.08, rz=-0.02).translate(-0.08, 0.074, -0.01),
        _bridge_plank("bridge3_plank_2", 0.42, 0.078, 0.020, tint_rgb=(0.58, 0.46, 0.36)).rotate_xyz(rx=0.03, ry=-0.18, rz=0.02).translate(-0.12, 0.076, +0.13),
        ellipsoid(0.052, 0.026, 0.044, u_segs=10, v_segs=6, name="bridge3_pebble_0", material="item_stone_granite").translate(-0.24, 0.048, -0.20),
        ellipsoid(0.044, 0.024, 0.038, u_segs=10, v_segs=6, name="bridge3_pebble_1", material="item_stone_granite").translate(+0.18, 0.044, -0.22),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.86)


def build_bridge4() -> SceneBuilder:
    """Stage 4 Complete Mud Bridge: full 1x1 sturdy scalloped mud causeway & plank deck (`37:bridge4`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge4")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge4_main_pad",
            cx=0.0, cz=0.0, rx=0.47, rz=0.47, h_top=0.076, seed=0.8,
            scallop=True, notch_ang=None,
            c_rim=(0.44, 0.40, 0.38), c_mid=(0.75, 0.68, 0.62), c_top=(0.96, 0.88, 0.80),
        ),
        _build_mud_lobe(
            "bridge4_clod_nw",
            cx=-0.15, cz=-0.13, rx=0.22, rz=0.19, h_top=0.088, seed=2.7,
            c_rim=(0.48, 0.44, 0.40), c_mid=(0.78, 0.71, 0.64), c_top=(0.98, 0.90, 0.82),
        ),
        _build_mud_lobe(
            "bridge4_clod_se",
            cx=+0.16, cz=+0.12, rx=0.21, rz=0.20, h_top=0.085, seed=6.1,
            c_rim=(0.48, 0.44, 0.40), c_mid=(0.76, 0.69, 0.63), c_top=(0.96, 0.88, 0.80),
        ),
        # Four sturdy rough-hewn timber planks pressed firmly into the mud causeway crown.
        _bridge_plank("bridge4_plank_0", 0.68, 0.098, 0.024, tint_rgb=(0.78, 0.66, 0.52)).rotate_xyz(ry=+0.05).translate(0.0, 0.084, -0.21),
        _bridge_plank("bridge4_plank_1", 0.72, 0.104, 0.025, tint_rgb=(0.72, 0.60, 0.46)).rotate_xyz(ry=-0.04).translate(0.0, 0.088, -0.07),
        _bridge_plank("bridge4_plank_2", 0.72, 0.102, 0.025, tint_rgb=(0.76, 0.64, 0.50)).rotate_xyz(ry=+0.03).translate(0.0, 0.087, +0.07),
        _bridge_plank("bridge4_plank_3", 0.66, 0.096, 0.024, tint_rgb=(0.70, 0.58, 0.45)).rotate_xyz(ry=-0.06).translate(0.0, 0.082, +0.21),
        # Twin side stringer twigs + packed bank stones locking the planks cleanly into the mud pad.
        _bridge_plank("bridge4_rail_l", 0.056, 0.64, 0.022, tint_rgb=(0.54, 0.42, 0.32)).translate(-0.33, 0.072, 0.0),
        _bridge_plank("bridge4_rail_r", 0.056, 0.64, 0.022, tint_rgb=(0.54, 0.42, 0.32)).translate(+0.33, 0.072, 0.0),
        ellipsoid(0.056, 0.030, 0.046, u_segs=10, v_segs=6, name="bridge4_stone_nw", material="item_stone_granite").translate(-0.34, 0.048, -0.32),
        ellipsoid(0.052, 0.028, 0.044, u_segs=10, v_segs=6, name="bridge4_stone_ne", material="item_stone_granite").translate(+0.34, 0.046, -0.31),
        ellipsoid(0.054, 0.028, 0.048, u_segs=10, v_segs=6, name="bridge4_stone_sw", material="item_stone_granite").translate(-0.33, 0.046, +0.32),
        ellipsoid(0.050, 0.026, 0.044, u_segs=10, v_segs=6, name="bridge4_stone_se", material="item_stone_granite").translate(+0.33, 0.044, +0.32),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=1.00)


def build_bridge4b() -> SceneBuilder:
    """Weathered Mud Bridge Variant: settled organic lobes, worn cracked planks & moss (`38:bridge4b`)."""
    register_item_materials()
    sc = SceneBuilder(name="item_bridge4b")
    sc.set_node_transform("bridge", translation=(0.0, 0.0, 0.0))
    parts: List[MeshPart] = [
        _build_mud_lobe(
            "bridge4b_main_pad",
            cx=+0.01, cz=-0.01, rx=0.45, rz=0.46, h_top=0.070, seed=4.9,
            scallop=True, notch_ang=2.35, notch_depth=0.22,
            c_rim=(0.40, 0.37, 0.36), c_mid=(0.68, 0.63, 0.58), c_top=(0.88, 0.81, 0.74),
        ),
        _build_mud_lobe(
            "bridge4b_clod_ne",
            cx=+0.14, cz=-0.12, rx=0.21, rz=0.19, h_top=0.080, seed=7.3,
            c_rim=(0.44, 0.40, 0.38), c_mid=(0.72, 0.66, 0.60), c_top=(0.90, 0.83, 0.76),
        ),
        _build_mud_lobe(
            "bridge4b_clod_sw",
            cx=-0.12, cz=+0.14, rx=0.20, rz=0.18, h_top=0.076, seed=8.8,
            c_rim=(0.44, 0.40, 0.38), c_mid=(0.70, 0.64, 0.59), c_top=(0.88, 0.82, 0.75),
        ),
        # Settled, crooked weathered timber planks with split center board and damp moss patches.
        _bridge_plank("bridge4b_plank_0", 0.62, 0.092, 0.022, tint_rgb=(0.54, 0.45, 0.36)).rotate_xyz(rx=0.03, ry=-0.10, rz=0.04).translate(-0.02, 0.076, -0.20),
        _bridge_plank("bridge4b_plank_1a", 0.32, 0.094, 0.022, tint_rgb=(0.50, 0.42, 0.34)).rotate_xyz(rx=-0.04, ry=+0.08, rz=-0.05).translate(-0.17, 0.078, -0.05),
        _bridge_plank("bridge4b_plank_1b", 0.30, 0.090, 0.021, tint_rgb=(0.60, 0.50, 0.40)).rotate_xyz(rx=0.03, ry=-0.12, rz=+0.04).translate(+0.18, 0.076, -0.04),
        _bridge_plank("bridge4b_plank_2", 0.64, 0.094, 0.022, tint_rgb=(0.56, 0.48, 0.38)).rotate_xyz(rx=-0.02, ry=+0.09, rz=-0.03).translate(+0.02, 0.078, +0.10),
        _bridge_plank("bridge4b_plank_3", 0.54, 0.088, 0.020, tint_rgb=(0.48, 0.41, 0.34)).rotate_xyz(rx=0.04, ry=-0.14, rz=0.02).translate(+0.03, 0.072, +0.23),
        # Damp moss patches & weathered bank pebbles showing age vs fresh `bridge4`.
        ellipsoid(0.085, 0.024, 0.068, u_segs=10, v_segs=6, name="bridge4b_moss_nw", material="item_stone_moss").translate(-0.28, 0.056, -0.24),
        ellipsoid(0.076, 0.022, 0.062, u_segs=10, v_segs=6, name="bridge4b_moss_se", material="item_stone_moss").translate(+0.27, 0.054, +0.24),
        ellipsoid(0.052, 0.026, 0.044, u_segs=10, v_segs=6, name="bridge4b_stone_ne", material="item_stone_granite").translate(+0.31, 0.046, -0.28),
        ellipsoid(0.048, 0.024, 0.042, u_segs=10, v_segs=6, name="bridge4b_stone_sw", material="item_stone_granite").translate(-0.26, 0.044, +0.28),
    ]
    sc.add("bridge", parts)
    return _finalize_bridge(sc, max_footprint=0.96)
