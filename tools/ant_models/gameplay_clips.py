"""Shared gameplay animation clips, lunchbox hand socket, and top-down team readability polish.

Pure-stdlib safe on import (mirrors `hit_clips.py` / `shared_clips_hazards.py`).

Adds the remaining 39 authentic 1998 / gameplay glTF clips across all 6 ant classes (bringing the
full roster from 88 -> 127 clips):
- All 6 classes:
  - `"CarryWalk"` (`0.60 s`, seamless walk gait gripping & swinging the lunchbox beside the left hip)
  - `"CarryIdle"` (`1.20 s`, calm breathing stance gripping the lunchbox handle firmly in the left hand)
  - `"Death1"` (`0.92 s`, CHD `death1` = 920 ms: dramatic backward stagger & collapse onto back)
  - `"Death2"` (`1.00 s`, CHD `death2` = 1000 ms: dizzy spin & sideways sprawl onto flank)
  - `"Death3"` (`0.98 s`, CHD `death3` = 980 ms: curled-up pop-hop & belly-up keel-over)
  - `"Death4"` (`0.60 s`, CHD `death4` = 600 ms: snappy forward nose-dive flat onto ground)
- Swimmer only:
  - `"IdleWater"` (`4.365 s`, CHD `astw301` = 4365 ms: buoyant prone water tread & look-around)
  - `"BridgeDemolishLand"` (`0.48 s`, CHD `asdbl301` = 480 ms: grounded shovel reverse-pry tear-down)
  - `"BridgeDemolishWater"` (`0.50 s`, CHD `asdbw301` = 500 ms: aquatic shovel plank-pry spray)

Also attaches an empty transform node `"lunchbox_socket"` under `"forearm_left"` on every class
(0 triangles, 0.000 mm rest bbox drift) and improves 53-degree top-down team chitin readability
on Bomber, Fire, and Swimmer while preserving their organic matte-satin PBR finish.
"""
from __future__ import annotations

import math
from typing import Dict, List, Optional, Sequence, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from .base_ant import sync_leg_flex_to_clip
        from .hit_clips_special import (
            _ensure_hit_root,
            _eval_min_y_at,
            _quat_to_mat3,
            _rest_r,
            _rest_t,
            _slerp,
            _visible_mesh_samples,
        )
        from .leg_rig import _quat_conj, _quat_rotate, leg_rig_info
        from .mesh_core import AnimationChannel, AnimationClip, SceneBuilder, quat_from_euler_xyz, quat_mul
        from .shared_clips_loco import _eval_pose_min_y, _visible_node_verts, solve_walk_leg_channels
    except ImportError:
        from base_ant import sync_leg_flex_to_clip  # type: ignore
        from hit_clips_special import (  # type: ignore
            _ensure_hit_root,
            _eval_min_y_at,
            _quat_to_mat3,
            _rest_r,
            _rest_t,
            _slerp,
            _visible_mesh_samples,
        )
        from leg_rig import _quat_conj, _quat_rotate, leg_rig_info  # type: ignore
        from mesh_core import AnimationChannel, AnimationClip, SceneBuilder, quat_from_euler_xyz, quat_mul  # type: ignore
        from shared_clips_loco import _eval_pose_min_y, _visible_node_verts, solve_walk_leg_channels  # type: ignore

Vec3 = Tuple[float, float, float]
Quat = Tuple[float, float, float, float]

LUNCHBOX_SOCKET_NODE = "lunchbox_socket"
CARRY_WALK_DURATION = 0.60
CARRY_IDLE_DURATION = 1.20

DEATH_DURATIONS: Dict[str, float] = {
    "Death1": 0.92,
    "Death2": 1.00,
    "Death3": 0.98,
    "Death4": 0.60,
}

SWIMMER_EXTRA_DURATIONS: Dict[str, float] = {
    "IdleWater": 4.365,
    "BridgeDemolishLand": 0.48,
    "BridgeDemolishWater": 0.50,
}

_TINY: Vec3 = (1e-4, 1e-4, 1e-4)
_LEG_NODES = ("leg_mid_left", "leg_mid_right", "leg_rear_left", "leg_rear_right")
_HIDDEN_FX_NODES = (
    "thief_whip_lasso",
    "thief_whip_crack",
    "thief_whip_recoil",
    "snorkel_water_glob",
    "snorkel_water_spray_a",
    "snorkel_water_spray_b",
)


def _quat_track(r0: Quat, deltas: Sequence[Vec3], *, close_loop: bool = True) -> List[Quat]:
    out: List[Quat] = []
    for rx, ry, rz in deltas:
        q = quat_mul(r0, quat_from_euler_xyz(rx=rx, ry=ry, rz=rz))
        if out and sum(a * b for a, b in zip(out[-1], q)) < 0.0:
            q = (-q[0], -q[1], -q[2], -q[3])
        out.append(q)
    if close_loop and len(out) >= 2:
        q_end = out[0]
        if sum(a * b for a, b in zip(out[-2], q_end)) < 0.0:
            q_end = (-q_end[0], -q_end[1], -q_end[2], -q_end[3])
        out[-1] = q_end
    return out


def _hidden_prop_channels(scene: SceneBuilder, dur: float) -> List[AnimationChannel]:
    out: List[AnimationChannel] = []
    ts = [0.0, round(float(dur), 5)]
    for node_n in _HIDDEN_FX_NODES:
        if node_n in scene.nodes:
            out.append(AnimationChannel(node_n, "scale", list(ts), [_TINY, _TINY], interpolation="STEP"))
    return out


def _solve_root_channels_general(
    scene: SceneBuilder,
    clip: AnimationClip,
    times: Sequence[float],
    root_eulers: Sequence[Vec3],
    root_z_com: Sequence[float],
    min_air_y: Sequence[float],
    *,
    com_y: float = 0.42,
    close_loop: bool = True,
) -> None:
    """Attach exact floor-safe COM-pivoted `"root"` channels (supports both looping and one-shot clips)."""
    ch_by_node: Dict[str, Dict[str, AnimationChannel]] = {}
    for ch in clip.channels:
        if ch.target_node != "root":
            ch_by_node.setdefault(ch.target_node, {})[ch.path] = ch

    mesh_samples = _visible_mesh_samples(scene)
    r_vals = _quat_track((0.0, 0.0, 0.0, 1.0), root_eulers, close_loop=close_loop)
    t_list = [round(float(x), 5) for x in times]
    z_list = [float(z) for z in root_z_com]
    air_list = [float(y) for y in min_air_y]

    # Subdivide rapid rotation segments (> 0.34 rad) so SLERP chord sag stays floor-safe cleanly.
    dense_t: List[float] = [t_list[0]]
    dense_r: List[Quat] = [r_vals[0]]
    dense_z: List[float] = [z_list[0]]
    dense_air: List[float] = [air_list[0]]
    for k in range(len(t_list) - 1):
        dot = min(1.0, abs(sum(a * b for a, b in zip(r_vals[k], r_vals[k + 1]))))
        ang = 2.0 * math.acos(dot)
        n_sub = max(1, int(math.ceil(ang / 0.34)))
        for s_i in range(1, n_sub):
            u = s_i / n_sub
            dense_t.append(round(t_list[k] + u * (t_list[k + 1] - t_list[k]), 5))
            dense_r.append(_slerp(r_vals[k], r_vals[k + 1], u))
            dense_z.append(z_list[k] + u * (z_list[k + 1] - z_list[k]))
            dense_air.append(air_list[k] + u * (air_list[k + 1] - air_list[k]))
        dense_t.append(t_list[k + 1])
        dense_r.append(r_vals[k + 1])
        dense_z.append(z_list[k + 1])
        dense_air.append(air_list[k + 1])

    for i in range(1, len(dense_r)):
        if sum(a * b for a, b in zip(dense_r[i - 1], dense_r[i])) < 0.0:
            q = dense_r[i]
            dense_r[i] = (-q[0], -q[1], -q[2], -q[3])
    if close_loop and len(dense_r) >= 2:
        q_end = dense_r[0]
        if sum(a * b for a, b in zip(dense_r[-2], q_end)) < 0.0:
            q_end = (-q_end[0], -q_end[1], -q_end[2], -q_end[3])
        dense_r[-1] = q_end

    def _solve_t(t_val: float, q_val: Quat, z_des: float, air_des: float) -> Vec3:
        rot_m = _quat_to_mat3(q_val)
        com_rot = rot_m @ np.array([0.0, com_y, 0.0], dtype=np.float64)
        tz = z_des - float(com_rot[2])
        min_y_0 = _eval_min_y_at(scene, ch_by_node, mesh_samples, t_val, ((0.0, 0.0, tz), q_val))
        return (0.0, float(air_des - min_y_0), float(tz))

    dense_pos: List[Vec3] = [
        _solve_t(dense_t[i], dense_r[i], dense_z[i], dense_air[i]) for i in range(len(dense_t))
    ]
    if close_loop:
        dense_pos[-1] = dense_pos[0]

    rt_ch = AnimationChannel("root", "translation", list(dense_t), list(dense_pos))
    rr_ch = AnimationChannel("root", "rotation", list(dense_t), list(dense_r))
    ch_by_node["root"] = {"translation": rt_ch, "rotation": rr_ch}
    for _ in range(3):
        lifted = False
        for i in range(len(dense_t) - 1):
            for sub in (0.33, 0.67):
                tm = dense_t[i] + sub * (dense_t[i + 1] - dense_t[i])
                my = _eval_min_y_at(scene, ch_by_node, mesh_samples, tm)
                if my < -0.0005:
                    lift = -my + 0.0015
                    if i > 0:
                        px, py, pz = dense_pos[i]
                        dense_pos[i] = (px, py + lift, pz)
                    if not close_loop or i + 1 < len(dense_pos) - 1:
                        px, py, pz = dense_pos[i + 1]
                        dense_pos[i + 1] = (px, py + lift, pz)
                    lifted = True
        if not lifted:
            break
        if close_loop:
            dense_pos[-1] = dense_pos[0]
        rt_ch.values = list(dense_pos)

    clip.channels = [ch for ch in clip.channels if ch.target_node != "root"]
    clip.channels.insert(0, AnimationChannel("root", "rotation", list(dense_t), list(dense_r)))
    clip.channels.insert(0, AnimationChannel("root", "translation", list(dense_t), list(dense_pos)))


def add_lunchbox_socket(scene: SceneBuilder, ant_class: str) -> str:
    """Attach empty `"lunchbox_socket"` transform node inside the left hand's claw/fist grip pocket under `forearm_left`."""
    fore_node = "forearm_left"
    parts = scene.get_node(fore_node) if fore_node in scene.nodes else []
    if not parts:
        scene.nodes.setdefault(LUNCHBOX_SOCKET_NODE, [])
        scene.set_node_transform(LUNCHBOX_SOCKET_NODE, translation=(0.0, 0.0, 0.0))
        return LUNCHBOX_SOCKET_NODE

    # Place socket dead-center inside the gripping hand (between pincer claws or inside Combat's clenched fist)
    # so the lunchbox handle bar sits physically wrapped by the fingers with zero floating gap across LOD0/LOD1.
    claws = [p for p in parts if "hand_claw" in p.name]
    fists = [p for p in parts if "fist" in p.name]
    if claws:
        c_pts = np.vstack([np.asarray(p.positions, dtype=np.float64) for p in claws])
        c_mean = c_pts.mean(axis=0)
        dists = np.linalg.norm(c_pts, axis=1)
        c_tip = c_pts[dists >= float(dists.max()) * 0.92].mean(axis=0)
        grip = 0.65 * c_mean + 0.35 * c_tip
    elif fists:
        f_pts = np.vstack([np.asarray(p.positions, dtype=np.float64) for p in fists])
        mn, mx = f_pts.min(axis=0), f_pts.max(axis=0)
        grip = np.array(
            [
                0.5 * (mn[0] + mx[0]),
                mn[1] + 0.12 * (mx[1] - mn[1]),
                mn[2] + 0.22 * (mx[2] - mn[2]),
            ],
            dtype=np.float64,
        )
    else:
        pts = np.vstack([np.asarray(p.positions, dtype=np.float64) for p in parts])
        dists = np.linalg.norm(pts, axis=1)
        frac = 0.80 if ant_class == "combat" else 0.88
        tip_mask = dists >= float(dists.max()) * frac
        grip = pts[tip_mask].mean(axis=0) if np.any(tip_mask) else pts[int(np.argmax(dists))]

    scene.nodes[LUNCHBOX_SOCKET_NODE] = []
    scene.set_node_parent(LUNCHBOX_SOCKET_NODE, fore_node)
    scene.set_node_transform(
        LUNCHBOX_SOCKET_NODE,
        translation=(round(float(grip[0]), 5), round(float(grip[1]), 5), round(float(grip[2]), 5)),
        rotation=(0.0, 0.0, 0.0, 1.0),
        scale=(1.0, 1.0, 1.0),
    )
    return LUNCHBOX_SOCKET_NODE


def apply_team_readability_polish(scene: SceneBuilder, ant_class: str) -> None:
    """Keep primary upper-arm armor team-colored on Bomber, Fire, and Swimmer while forearms/claws stay natural dark chitin."""
    if ant_class not in ("bomber", "fire", "swimmer"):
        return

    # Promote upper-arm carapace sleeves only (forearms & hand claws stay natural dark chitin `gear_dark`).
    for arm_node in ("arm_left", "arm_right"):
        for part in scene.nodes.get(arm_node, []):
            if part.material == "chitin_dark":
                part.material = "chitin_team"

    # Give Swimmer's scuba tank twin straps tasteful team accents (keep bracket dark rubber/iron).
    if ant_class == "swimmer":
        for part in scene.nodes.get("scuba_tank", []):
            if part.name in ("scuba_tank_band_0", "scuba_tank_band_1"):
                part.material = "chitin_team"

    # Gently brighten upward-facing dorsal vertex-color AO on primary team chitin while keeping crevices deep.
    for node_n in ("head", "body", "gaster", "arm_left", "arm_right"):
        for part in scene.nodes.get(node_n, []):
            if part.material != "chitin_team" or part.colors is None or len(part.normals) != len(part.colors):
                continue
            ny = np.asarray(part.normals[:, 1], dtype=np.float32)
            w = np.clip((ny - 0.30) / 0.45, 0.0, 1.0)[:, None]
            cols = part.colors.copy()
            cols[:, :3] = cols[:, :3] * (1.0 - 0.28 * w) + 0.28 * w
            part.colors = np.clip(cols, 0.0, 1.0).astype(np.float32)


def _carry_arm_scales(ant_class: str) -> Tuple[float, float]:
    """Return `(left_carry_swing_scale, right_free_swing_scale)` tuned per ant silhouette."""
    if ant_class == "combat":
        return 0.56, 0.58
    if ant_class == "swimmer":
        return 0.95, 0.36  # keep right-hand yellow beach shovel cleanly above flippers & Y=0
    if ant_class == "fire":
        return 0.95, 0.62  # keep right-hand magnifying glass poised cleanly
    return 1.00, 0.95


def _carry_left_grip_pose(ant_class: str) -> Tuple[Vec3, Vec3]:
    """Return `(arm_left_base_euler, forearm_left_base_euler)` letting the left arm hang naturally at the left side.

    Calibrated per class so the left arm hangs down alongside the hip (never held out in front like a lantern)
    while `lunchbox_socket` stays cleanly outside the thighs/flippers with zero clipping across the full swing.
    """
    if ant_class == "combat":
        return (-0.10, +0.08, +0.16), (-0.16, +0.06, +0.02)
    if ant_class == "fire":
        return (+0.08, +0.16, +0.26), (-0.12, +0.08, -0.05)
    if ant_class == "thief":
        return (+0.06, +0.22, +0.20), (-0.12, +0.10, -0.04)
    if ant_class == "bomber":
        return (+0.08, +0.18, +0.26), (-0.12, +0.08, -0.05)
    if ant_class == "swimmer":
        return (+0.08, +0.18, +0.34), (-0.10, +0.10, -0.04)
    return (+0.08, +0.16, +0.26), (-0.12, +0.08, -0.05)


def _add_carry_walk(scene: SceneBuilder, ant_class: str) -> AnimationClip:
    """Attach bold 0.60 s `"CarryWalk"` with hip-locked 4-leg stride & left-hand lunchbox grip swing."""
    dur = CARRY_WALK_DURATION
    n_steps = 24
    times = [round(dur * k / n_steps, 5) for k in range(n_steps + 1)]
    l_sc, r_sc = _carry_arm_scales(ant_class)
    (al_rx, al_ry, al_rz), (fl_rx, fl_ry, fl_rz) = _carry_left_grip_pose(ant_class)
    bx, by, bz = _rest_t(scene, "upper_body")

    ub_t: List[Vec3] = []
    ub_d: List[Vec3] = []
    hd_d: List[Vec3] = []
    gs_d: List[Vec3] = []
    al_d: List[Vec3] = []
    fl_d: List[Vec3] = []
    ar_d: List[Vec3] = []
    fr_d: List[Vec3] = []
    ant_l_d: List[Vec3] = []
    ant_r_d: List[Vec3] = []
    tail_nodes = [n for n in ("bandana_tails", "bandana_tail_lower") if n in scene.nodes and scene.get_node(n)]
    tail_d: Dict[str, List[Vec3]] = {n: [] for n in tail_nodes}

    is_combat = ant_class == "combat"
    sway_m = 0.45 if is_combat else 1.0
    twist_m = 0.55 if is_combat else 1.0
    bob_m = 0.78 if is_combat else 1.0

    for k in range(n_steps + 1):
        ph = 2.0 * math.pi * (k / n_steps)
        s1, c1 = math.sin(ph), math.cos(ph)
        s2, c2 = math.sin(2.0 * ph), math.cos(2.0 * ph)
        bob = 0.5 * (1.0 - c2)
        # Subtle counter-lean (-rz leans slightly right to counterbalance lunchbox weight on the left!)
        ub_t.append((bx + 0.012 * sway_m * s1, by - 0.010 + 0.038 * bob_m * bob, bz + 0.010 + 0.008 * s2))
        ub_d.append((+0.11 + 0.055 * bob_m * bob, -0.105 * twist_m * s1, +0.042 * sway_m * s1 - 0.026 * sway_m))
        hd_d.append((-0.08 - 0.036 * bob_m * bob, +0.075 * twist_m * s1, -0.030 * sway_m * s1 + 0.018 * sway_m))
        gs_d.append((-0.07 + 0.13 * bob_m * c2, +0.10 * twist_m * s1, 0.0))
        # Left arm hangs naturally at the left hip and swings freely back and forth (`rx` fore-and-aft pendulum
        # in natural counter-phase to `arm_right`), carrying the swinging lunchbox beside the leg with clean clearance.
        l_swing = -0.54 * l_sc * s1
        al_d.append((
            al_rx + l_swing,
            al_ry - l_sc * 0.08 * s1,
            al_rz + l_sc * (0.04 * bob + 0.04 * abs(s1)),
        ))
        fl_d.append((
            fl_rx - l_sc * (0.16 * max(0.0, -l_swing) - 0.06 * max(0.0, l_swing)),
            fl_ry,
            fl_rz,
        ))
        # Right arm swings freely in natural walking counter-phase (forward when left lunchbox hand swings back).
        r_swing = +0.68 * r_sc * s1
        ar_d.append((r_swing, r_sc * (-0.12 * s1), r_sc * (-0.10 - 0.07 * c2)))
        fr_d.append((r_sc * (-0.20 - 0.26 * max(0.0, -r_swing)), 0.0, 0.0))
        ant_l_d.append((-0.16 * c2, 0.0, +0.12 * s1))
        ant_r_d.append((-0.16 * c2, 0.0, -0.12 * s1))
        for idx_t, tn in enumerate(tail_nodes):
            tail_d[tn].append((0.15 * s2, (0.22 if idx_t == 0 else -0.16) * s1, 0.0))

    ub_t[-1] = ub_t[0]
    ub_rs = _quat_track(_rest_r(scene, "upper_body"), ub_d)
    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), ub_t),
        AnimationChannel("upper_body", "rotation", list(times), ub_rs),
        AnimationChannel("head_group", "rotation", list(times), _quat_track(_rest_r(scene, "head_group"), hd_d)),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _quat_track(_rest_r(scene, "gaster_group"), gs_d)))
    for node_n, deltas in (
        ("arm_left", al_d),
        ("forearm_left", fl_d),
        ("arm_right", ar_d),
        ("forearm_right", fr_d),
        ("antenna_left", ant_l_d),
        ("antenna_right", ant_r_d),
    ):
        if node_n in scene.nodes and scene.get_node(node_n):
            channels.append(AnimationChannel(node_n, "rotation", list(times), _quat_track(_rest_r(scene, node_n), deltas)))
    for tn, deltas in tail_d.items():
        channels.append(AnimationChannel(tn, "rotation", list(times), _quat_track(_rest_r(scene, tn), deltas)))

    # Solve exact hip-locked 4-leg stride directly against CarryWalk's upper_body trajectory (0.000 mm hip gap!).
    channels.extend(solve_walk_leg_channels(scene, ant_class, times, ub_t, ub_rs, stride_scale=0.96))
    channels.extend(_hidden_prop_channels(scene, dur))
    return scene.add_animation("CarryWalk", channels, replace=True)


def _add_carry_idle(scene: SceneBuilder, ant_class: str) -> AnimationClip:
    """Attach 1.20 s calm breathing `"CarryIdle"` firmly gripping the lunchbox handle in the left hand."""
    dur = CARRY_IDLE_DURATION
    n_steps = 8
    times = [round(dur * k / n_steps, 5) for k in range(n_steps + 1)]
    l_sc, r_sc = _carry_arm_scales(ant_class)
    (al_rx, al_ry, al_rz), (fl_rx, fl_ry, fl_rz) = _carry_left_grip_pose(ant_class)
    bx, by, bz = _rest_t(scene, "upper_body")

    ub_t: List[Vec3] = []
    ub_d: List[Vec3] = []
    hd_d: List[Vec3] = []
    gs_d: List[Vec3] = []
    al_d: List[Vec3] = []
    fl_d: List[Vec3] = []
    ar_d: List[Vec3] = []
    fr_d: List[Vec3] = []
    ant_l_d: List[Vec3] = []
    ant_r_d: List[Vec3] = []

    for k in range(n_steps + 1):
        ph = 2.0 * math.pi * (k / n_steps)
        s1 = math.sin(ph)
        dip = 0.5 * (1.0 - math.cos(ph))
        ub_t.append((bx + 0.004 * s1, by - 0.009 * dip, bz + 0.006))
        ub_d.append((+0.05 + 0.022 * dip, -0.020 * s1, -0.024 - 0.014 * s1))
        hd_d.append((-0.04 - 0.016 * dip, +0.058 * s1, +0.018 + 0.014 * s1))
        gs_d.append((-0.04 + 0.030 * dip, 0.0, 0.0))
        # Left arm hangs relaxed beside the left hip holding the lunchbox handle with gentle breathing sway.
        al_d.append((al_rx - l_sc * 0.04 * s1, al_ry - l_sc * 0.015 * s1, al_rz + l_sc * 0.020 * dip))
        fl_d.append((fl_rx - l_sc * 0.025 * dip, fl_ry, fl_rz))
        # Right arm relaxed & balanced at the side (shovel/magnifying glass held steadily).
        ar_d.append((r_sc * (-0.04 + 0.04 * dip), 0.0, r_sc * (-0.10 - 0.03 * dip)))
        fr_d.append((r_sc * (-0.12 - 0.03 * dip), 0.0, 0.0))
        ant_l_d.append((0.045 * s1, 0.0, +0.025 * dip))
        ant_r_d.append((-0.045 * s1, 0.0, -0.025 * dip))

    ub_t[-1] = ub_t[0]
    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), ub_t),
        AnimationChannel("upper_body", "rotation", list(times), _quat_track(_rest_r(scene, "upper_body"), ub_d)),
        AnimationChannel("head_group", "rotation", list(times), _quat_track(_rest_r(scene, "head_group"), hd_d)),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _quat_track(_rest_r(scene, "gaster_group"), gs_d)))
    for node_n, deltas in (
        ("arm_left", al_d),
        ("forearm_left", fl_d),
        ("arm_right", ar_d),
        ("forearm_right", fr_d),
        ("antenna_left", ant_l_d),
        ("antenna_right", ant_r_d),
    ):
        if node_n in scene.nodes and scene.get_node(node_n):
            channels.append(AnimationChannel(node_n, "rotation", list(times), _quat_track(_rest_r(scene, node_n), deltas)))

    channels.extend(_hidden_prop_channels(scene, dur))
    clip = scene.add_animation("CarryIdle", channels, replace=True)
    sync_leg_flex_to_clip(scene, "CarryIdle", knee_bow=1.05, splay=0.25, swivel=0.0)
    return clip


def _add_death_clips(scene: SceneBuilder, ant_class: str) -> List[AnimationClip]:
    """Attach all 4 authentic 1998 shared death clips (`Death1..4`) with floor-clamped `"root"` arcs."""
    _ensure_hit_root(scene)
    arm_sc = 0.65 if ant_class == "combat" else (0.72 if ant_class == "swimmer" else 1.0)
    com_y = 0.40 if ant_class == "combat" else 0.43

    # Each spec: (name, duration, frac_times, root_eulers, root_z_com, min_air_y, head_rx, arm_spread)
    specs = (
        (
            "Death1",
            DEATH_DURATIONS["Death1"],
            [0.00, 0.10, 0.26, 0.46, 0.66, 0.84, 1.00],
            [(0.0, 0.0, 0.0), (-0.42, 0.06, 0.04), (-1.05, 0.12, 0.08), (-1.52, 0.10, 0.06), (-1.58, 0.08, 0.04), (-1.54, 0.08, 0.04), (-1.56, 0.08, 0.04)],
            [0.00, -0.05, -0.12, -0.17, -0.18, -0.18, -0.18],
            [0.000, 0.065, 0.090, 0.010, 0.004, 0.012, 0.004],
            [0.00, -0.18, -0.24, +0.16, +0.26, +0.22, +0.24],
            [0.00, 0.60, 0.95, 0.80, 0.65, 0.60, 0.55],
        ),
        (
            "Death2",
            DEATH_DURATIONS["Death2"],
            [0.00, 0.12, 0.28, 0.48, 0.68, 0.86, 1.00],
            [(0.0, 0.0, 0.0), (-0.14, 0.65, 0.28), (-0.08, 1.35, 0.78), (0.04, 1.72, 1.38), (0.08, 1.80, 1.54), (0.06, 1.82, 1.48), (0.08, 1.82, 1.54)],
            [0.00, -0.03, -0.06, -0.08, -0.09, -0.09, -0.09],
            [0.000, 0.050, 0.062, 0.012, 0.004, 0.010, 0.004],
            [0.00, -0.12, +0.10, +0.20, +0.24, +0.22, +0.24],
            [0.00, 0.55, 0.88, 0.72, 0.52, 0.48, 0.45],
        ),
        (
            "Death3",
            DEATH_DURATIONS["Death3"],
            [0.00, 0.12, 0.28, 0.48, 0.68, 0.84, 1.00],
            [(0.0, 0.0, 0.0), (-0.52, -0.10, -0.14), (-1.38, -0.16, -0.28), (-1.62, -0.14, -0.22), (-1.56, -0.14, -0.18), (-1.60, -0.14, -0.20), (-1.58, -0.14, -0.20)],
            [0.00, -0.04, -0.10, -0.14, -0.15, -0.15, -0.15],
            [0.000, 0.105, 0.135, 0.006, 0.016, 0.004, 0.004],
            [0.00, -0.22, -0.10, +0.28, +0.32, +0.30, +0.30],
            [0.00, 0.72, 1.02, 0.64, 0.46, 0.42, 0.40],
        ),
        (
            "Death4",
            DEATH_DURATIONS["Death4"],
            [0.00, 0.16, 0.36, 0.60, 0.82, 1.00],
            [(0.0, 0.0, 0.0), (+0.44, 0.04, 0.06), (+1.08, 0.06, 0.10), (+1.48, 0.06, 0.08), (+1.44, 0.06, 0.08), (+1.50, 0.06, 0.08)],
            [0.00, +0.04, +0.10, +0.15, +0.16, +0.16],
            [0.000, 0.036, 0.044, 0.004, 0.010, 0.004],
            [0.00, +0.12, +0.20, -0.10, -0.14, -0.12],
            [0.00, 0.48, 0.82, 0.66, 0.56, 0.52],
        ),
    )

    out_clips: List[AnimationClip] = []
    for name, dur, fracs, r_eulers, z_com, air_y, hd_rx, sp in specs:
        times = [round(dur * f, 5) for f in fracs]
        channels: List[AnimationChannel] = [
            AnimationChannel(
                "head_group",
                "rotation",
                list(times),
                _quat_track(_rest_r(scene, "head_group"), [(rx, 0.0, 0.0) for rx in hd_rx], close_loop=False),
            ),
        ]
        if "gaster_group" in scene.nodes:
            channels.append(
                AnimationChannel(
                    "gaster_group",
                    "rotation",
                    list(times),
                    _quat_track(_rest_r(scene, "gaster_group"), [(-0.22 * s, 0.0, 0.0) for s in sp], close_loop=False),
                )
            )
        for side_tag, sign in (("left", +1.0), ("right", -1.0)):
            arm_n, fore_n = f"arm_{side_tag}", f"forearm_{side_tag}"
            sc = arm_sc * (0.55 if (ant_class == "swimmer" and sign < 0.0) else 1.0)
            if arm_n in scene.nodes and scene.get_node(arm_n):
                channels.append(
                    AnimationChannel(
                        arm_n,
                        "rotation",
                        list(times),
                        _quat_track(
                            _rest_r(scene, arm_n),
                            [(-0.34 * sc * s, 0.0, sign * 0.72 * sc * s) for s in sp],
                            close_loop=False,
                        ),
                    )
                )
            if fore_n in scene.nodes and scene.get_node(fore_n):
                channels.append(
                    AnimationChannel(
                        fore_n,
                        "rotation",
                        list(times),
                        _quat_track(
                            _rest_r(scene, fore_n),
                            [(-0.26 * sc * s, 0.0, sign * 0.16 * sc * s) for s in sp],
                            close_loop=False,
                        ),
                    )
                )
        for ant_n, sign in (("antenna_left", +1.0), ("antenna_right", -1.0)):
            if ant_n in scene.nodes and scene.get_node(ant_n):
                channels.append(
                    AnimationChannel(
                        ant_n,
                        "rotation",
                        list(times),
                        _quat_track(
                            _rest_r(scene, ant_n),
                            [(0.28 * s, 0.0, sign * 0.14 * s) for s in sp],
                            close_loop=False,
                        ),
                    )
                )
        channels.extend(_hidden_prop_channels(scene, dur))
        clip = scene.add_animation(name, channels, replace=True)
        _solve_root_channels_general(scene, clip, times, r_eulers, z_com, air_y, com_y=com_y, close_loop=False)
        out_clips.append(clip)
    return out_clips


def _add_swimmer_idle_water(scene: SceneBuilder) -> AnimationClip:
    """Attach Swimmer's authentic 1998 4.365 s (`astw301`) snorkel-hover + upright head-peek IdleWater loop."""
    _ensure_hit_root(scene)
    dur = SWIMMER_EXTRA_DURATIONS["IdleWater"]
    # Exact 1998 `astw301` 85-subitem timing (4.365 s):
    #   0.000..2.880 s (66%): prone snorkel-hover (yellow snorkel above water, body submerged underneath)
    #   2.880..3.060 s (180 ms): smooth upright rise (sprites 2196 -> 2197)
    #   3.060..4.185 s (1.125 s): vertical water-tread hold with head, yellow goggles, antennae & snorkel
    #                             cleanly DRY above waterline while looking gently left & right (sprite 2198)
    #   4.185..4.365 s (180 ms): smooth duck back down into prone snorkel-hover (sprites 2197 -> 2196)
    times = [
        0.00, 0.24, 0.48, 0.72, 0.96, 1.20, 1.44, 1.68, 1.92, 2.16, 2.40, 2.64, 2.88,
        2.94, 3.00, 3.06,
        3.22, 3.38, 3.54, 3.70, 3.86, 4.02, 4.185,
        4.245, 4.305, round(dur, 5),
    ]

    def _smooth(x: float) -> float:
        c = max(0.0, min(1.0, x))
        return c * c * (3.0 - 2.0 * c)

    def _lerp3(a: Vec3, b: Vec3, w: float) -> Vec3:
        return (
            a[0] + (b[0] - a[0]) * w,
            a[1] + (b[1] - a[1]) * w,
            a[2] + (b[2] - a[2]) * w,
        )

    root_eulers: List[Vec3] = []
    root_z_com: List[float] = []
    min_air_y: List[float] = []
    head_d: List[Vec3] = []
    gaster_d: List[Vec3] = []
    al_d: List[Vec3] = []
    fl_d: List[Vec3] = []
    ar_d: List[Vec3] = []
    fr_d: List[Vec3] = []
    ant_l_d: List[Vec3] = []
    ant_r_d: List[Vec3] = []
    leg_d: Dict[str, List[Vec3]] = {n: [] for n in _LEG_NODES}

    for t in times:
        u = t / dur
        w2 = 4.0 * math.pi * u
        w4 = 8.0 * math.pi * u
        w6 = 12.0 * math.pi * u
        s2, c2 = math.sin(w2), math.cos(w2)
        s4 = math.sin(w4)

        if t <= 2.880:
            peek = 0.0
        elif t < 3.060:
            peek = _smooth((t - 2.880) / 0.180)
        elif t <= 4.185:
            peek = 1.0
        else:
            peek = 1.0 - _smooth((t - 4.185) / 0.180)

        peek_u = max(0.0, min(1.0, (t - 3.060) / 1.125))
        look_s = math.sin(2.0 * math.pi * peek_u)
        peek_bob = math.sin(4.0 * math.pi * peek_u)

        # Prone snorkel-hover (peek = 0) smoothly pitches upright to vertical water-tread (peek = 1).
        r_prone = (+1.14 + 0.040 * c2, 0.07 * s2, 0.05 * s2)
        r_upright = (+0.10 + 0.030 * peek_bob, 0.06 * look_s, 0.035 * look_s)
        root_eulers.append(_lerp3(r_prone, r_upright, peek))

        root_z_com.append((1.0 - peek) * (0.012 * s2))
        air_prone = 0.024 + 0.014 * s2
        air_upright = 0.020 + 0.026 * peek_bob
        min_air_y.append(air_prone + (air_upright - air_prone) * peek)

        # Head levels upright & scans left/right above the waterline during the 1.125 s hold.
        h_prone = (-0.76 - 0.035 * c2, 0.14 * s2, -0.04 * s2)
        h_upright = (-0.08 + 0.04 * peek_bob, 0.34 * look_s, -0.05 * look_s)
        head_d.append(_lerp3(h_prone, h_upright, peek))

        g_prone = (-0.30 + 0.07 * s2, 0.0, 0.0)
        g_upright = (-0.08 + 0.05 * peek_bob, 0.0, 0.0)
        gaster_d.append(_lerp3(g_prone, g_upright, peek))

        # Left arm sculls underwater to tread; right arm keeps yellow beach shovel tucked low underwater.
        al_prone = (-0.56 + 0.22 * s2, -0.22 + 0.14 * c2, +0.44 + 0.12 * s2)
        al_upright = (-0.18 + 0.18 * peek_bob, -0.10 + 0.16 * look_s, +0.34 + 0.14 * peek_bob)
        al_d.append(_lerp3(al_prone, al_upright, peek))

        fl_prone = (-0.34 + 0.14 * s4, 0.0, +0.10)
        fl_upright = (-0.28 + 0.12 * peek_bob, 0.0, +0.14)
        fl_d.append(_lerp3(fl_prone, fl_upright, peek))

        ar_prone = (-0.82 + 0.08 * s2, +0.06, -0.18)
        ar_upright = (+0.12 + 0.08 * peek_bob, +0.04, -0.22)
        ar_d.append(_lerp3(ar_prone, ar_upright, peek))

        fr_prone = (-0.26 + 0.05 * s2, 0.0, 0.0)
        fr_upright = (-0.14 + 0.06 * peek_bob, 0.0, -0.06)
        fr_d.append(_lerp3(fr_prone, fr_upright, peek))

        ant_l_d.append(_lerp3((+1.18 + 0.06 * s2, 0.0, +0.05 * s2), (-0.08 + 0.09 * peek_bob, 0.0, +0.11 * look_s), peek))
        ant_r_d.append(_lerp3((+1.18 - 0.06 * s2, 0.0, -0.05 * s2), (-0.08 - 0.09 * peek_bob, 0.0, -0.11 * look_s), peek))

        for ln, phase in (
            ("leg_mid_left", 0.0),
            ("leg_mid_right", math.pi),
            ("leg_rear_left", 0.5 * math.pi),
            ("leg_rear_right", 1.5 * math.pi),
        ):
            l_prone = (+0.42 + 0.16 * math.sin(w4 + phase), 0.0, 0.0)
            l_upright = (+0.18 + 0.22 * math.sin(w6 + phase), 0.0, 0.0)
            leg_d[ln].append(_lerp3(l_prone, l_upright, peek))

    channels: List[AnimationChannel] = [
        AnimationChannel("head_group", "rotation", list(times), _quat_track(_rest_r(scene, "head_group"), head_d)),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _quat_track(_rest_r(scene, "gaster_group"), gaster_d)))
    for node_n, deltas in (
        ("arm_left", al_d),
        ("forearm_left", fl_d),
        ("arm_right", ar_d),
        ("forearm_right", fr_d),
        ("antenna_left", ant_l_d),
        ("antenna_right", ant_r_d),
    ):
        if node_n in scene.nodes and scene.get_node(node_n):
            channels.append(AnimationChannel(node_n, "rotation", list(times), _quat_track(_rest_r(scene, node_n), deltas)))
    for ln, deltas in leg_d.items():
        if ln in scene.nodes and scene.get_node(ln):
            r0 = _rest_r(scene, ln)
            t0 = np.asarray(_rest_t(scene, ln), dtype=np.float64)
            xf_l = scene.get_node_transform(ln)
            s0 = np.asarray(xf_l.scale if xf_l is not None else (1.0, 1.0, 1.0), dtype=np.float64)
            rig_entry = next((item for item in leg_rig_info(scene) if item[0] == ln), None)
            q_list = _quat_track(r0, deltas)
            channels.append(AnimationChannel(ln, "rotation", list(times), q_list))
            if rig_entry is not None:
                hip_w = rig_entry[2]
                hip_loc = _quat_rotate(_quat_conj(r0), hip_w - t0) / np.where(np.abs(s0) > 1e-8, s0, 1.0)
                t_list = [tuple(float(c) for c in (hip_w - _quat_rotate(q, hip_loc * s0))) for q in q_list]
                t_list[-1] = t_list[0]
                channels.append(AnimationChannel(ln, "translation", list(times), t_list))
    channels.extend(_hidden_prop_channels(scene, dur))

    clip = scene.add_animation("IdleWater", channels, replace=True)
    _solve_root_channels_general(scene, clip, times, root_eulers, root_z_com, min_air_y, com_y=0.45, close_loop=True)
    return clip


def _add_swimmer_bridge_demolish(scene: SceneBuilder, clip_name: str, dur: float, *, water: bool) -> AnimationClip:
    """Attach Swimmer's authentic 1998 forward-dig & rearward scoop-back bridge removal clips (`asdbl` 0.48s / `asdbw` 0.50s)."""
    fracs = [0.00, 0.125, 0.25, 0.375, 0.50, 0.625, 0.75, 0.875, 1.00]
    times = [round(dur * f, 5) for f in fracs]
    bx, by, bz = _rest_t(scene, "upper_body")

    if water:
        # Authentic 1998 underwater bridge remove (`9asdw701..906.bmp`, 500 ms, shovelwater.wav at 180 ms):
        # Head/goggles/snorkel/antennae stay cleanly submerged below Y = +0.004 at depth_frac = -0.98, while
        # ONLY the yellow shovel rises out (`+0.30..+0.55`), reaches FORWARD onto the bridge, digs & scoops BACKWARD!
        ub_t = [
            (bx, by + dy, bz + dz)
            for dy, dz in (
                (-0.012, +0.006),  # f0 submerged start
                (+0.020, +0.028),  # f1 rising shovel lunges forward onto bridge
                (+0.036, +0.036),  # f2 shovel digs/wedges forward into bridge!
                (+0.048, +0.010),  # f3 lifting scoop out (shovelwater.wav 180 ms)
                (+0.054, -0.020),  # f4 high rearward scoop-back crest!
                (+0.036, -0.026),  # f5 flinging dug bridge debris backward!
                (+0.008, -0.012),  # f6 dipping back underwater
                (-0.008, -0.002),  # f7 resetting
                (-0.012, +0.006),  # loop wrap
            )
        ]
        ub_e = [
            (+0.22, +0.08, +0.02),
            (+0.28, +0.20, +0.06),
            (+0.32, +0.26, +0.08),
            (+0.22, +0.04,  0.00),
            (+0.14, -0.24, -0.08),
            (+0.18, -0.30, -0.10),
            (+0.24, -0.14, -0.04),
            (+0.22, -0.02,  0.00),
            (+0.22, +0.08, +0.02),
        ]
        hd_e = [
            (+0.56, -0.04, 0.0),
            (+0.64, -0.12, 0.0),
            (+0.68, -0.16, 0.0),
            (+0.74, -0.02, 0.0),
            (+0.78, +0.16, 0.0),
            (+0.72, +0.20, 0.0),
            (+0.62, +0.08, 0.0),
            (+0.58, +0.02, 0.0),
            (+0.56, -0.04, 0.0),
        ]
        ar_d = [
            (-1.35, +0.08, -0.44),  # f0 submerged preload
            (-1.58, +0.24, -0.42),  # f1 shovel rises reaching FORWARD onto bridge!
            (-1.66, +0.28, -0.40),  # f2 dig/wedge forward into bridge!
            (-1.82, +0.08, -0.48),  # f3 pry & heave UP out of water (shovelwater.wav)!
            (-1.90, -0.20, -0.50),  # f4 high rearward scoop-back!
            (-1.72, -0.28, -0.46),  # f5 fling debris backward!
            (-1.46, -0.12, -0.44),  # f6 dipping back down
            (-1.38,  0.00, -0.44),  # f7 reset
            (-1.35, +0.08, -0.44),
        ]
        fr_d = [
            (-0.10, +0.04,  0.00),
            (+0.16, +0.14, +0.14),  # extend forward into bridge
            (+0.22, +0.18, +0.18),  # dig bite!
            (-0.08,  0.00,  0.00),  # curl scoop upward
            (-0.34, -0.18, -0.18),  # snap wrist BACKWARD tossing debris!
            (-0.38, -0.20, -0.22),
            (-0.22, -0.08, -0.08),
            (-0.14,  0.00,  0.00),
            (-0.10, +0.04,  0.00),
        ]
        al_d = [
            (-0.36, -0.06, +0.36),
            (-0.50, -0.18, +0.44),
            (-0.56, -0.22, +0.48),
            (-0.42,  0.00, +0.40),
            (-0.24, +0.22, +0.48),
            (-0.20, +0.26, +0.52),
            (-0.28, +0.12, +0.42),
            (-0.34, +0.02, +0.38),
            (-0.36, -0.06, +0.36),
        ]
        sh_t0 = _rest_t(scene, "shovel")
        sh_r0 = _rest_r(scene, "shovel")
        sh_reach = [0.12, 0.28, 0.34, 0.40, 0.42, 0.32, 0.18, 0.12, 0.12]
        sh_pitch = [+0.06, +0.24, +0.30, +0.06, -0.24, -0.30, -0.10, 0.00, +0.06]
        sh_pos = [(sh_t0[0], sh_t0[1], sh_t0[2] + dz) for dz in sh_reach]
        sh_rot = _quat_track(sh_r0, [(rx, 0.0, 0.0) for rx in sh_pitch])
        ant_sweep = +1.18
        toss_pos: List[Vec3] = [
            _rest_t(scene, "swimmer_water_toss"),
            _rest_t(scene, "swimmer_water_toss"),
            (-0.14, 1.08, +0.68),  # f2 pried off bridge tile ahead!
            (-0.16, 1.28, +0.36),  # f3 hauled up & backward!
            (-0.14, 1.40, -0.02),  # f4 high rearward scoop-back crest!
            (-0.12, 1.28, -0.34),  # f5 flying backward into pond!
            (-0.10, 1.06, -0.54),  # f6 splashing behind swimmer
            _rest_t(scene, "swimmer_water_toss"),
            _rest_t(scene, "swimmer_water_toss"),
        ]
    else:
        # Grounded bank-side bridge REMOVE (`asdbl`, 0.48 s, shovelgravel.wav at 240 ms):
        # Lunge FAR FORWARD (+Z) onto bridge tile to dig/pick up dirt (f1-f2) -> yank HARD BACKWARD (-Z) scooping dirt behind (f3-f6)!
        ub_t = [
            (bx, by + dy, bz + dz)
            for dy, dz in (
                ( 0.000,  0.000),
                (-0.028, +0.032),  # f1 lunge forward toward bridge
                (-0.042, +0.046),  # f2 deep forward dig into bridge tile!
                (-0.014, +0.004),  # f3 breaking dirt loose
                (+0.020, -0.034),  # f4 explosive REARWARD haul & scoop-back (shovelgravel.wav)!
                (+0.024, -0.042),  # f5 full rearward toss over right shoulder!
                (+0.010, -0.020),  # f6 follow-through
                (-0.004, -0.004),  # f7 reset
                ( 0.000,  0.000),
            )
        ]
        ub_e = [
            ( 0.00,  0.00,  0.00),
            (+0.44, +0.16, +0.06),  # reach forward into bridge!
            (+0.58, +0.22, +0.08),  # deep forward dig wedge
            (+0.12, -0.04, -0.02),
            (-0.30, -0.28, -0.12),  # heavy rearward haul & twist back!
            (-0.38, -0.34, -0.14),  # scoop-back throw apex!
            (-0.20, -0.20, -0.08),
            (-0.06, -0.06, -0.02),
            ( 0.00,  0.00,  0.00),
        ]
        hd_e = [(-0.45 * rx, -0.55 * ry, 0.0) for rx, ry, _ in ub_e]
        ar_d = [
            ( 0.00,  0.00,  0.00),
            (-0.24, +0.20, -0.12),  # thrust shovel forward onto bridge!
            (-0.36, +0.26, -0.16),  # dig deep into forward bridge dirt
            (-0.18, +0.06, -0.22),  # lifting loaded bridge dirt
            (+0.24, -0.26, -0.44),  # YANK shovel BACKWARD & UP scooping dirt behind!
            (+0.38, -0.34, -0.52),  # rearward toss apex!
            (+0.18, -0.20, -0.34),
            (+0.04, -0.06, -0.12),
            ( 0.00,  0.00,  0.00),
        ]
        fr_d = [
            ( 0.00,  0.00,  0.00),
            (+0.18, +0.12, +0.10),  # reach blade straight forward
            (+0.26, +0.16, +0.14),  # wedge under bridge dirt
            (-0.16, -0.04, -0.04),
            (-0.44, -0.20, -0.24),  # whip wrist BACKWARD flinging dirt behind!
            (-0.50, -0.24, -0.28),
            (-0.28, -0.12, -0.14),
            (-0.08, -0.04, -0.04),
            ( 0.00,  0.00,  0.00),
        ]
        al_d = [
            ( 0.00,  0.00,  0.00),
            (+0.16, -0.14, +0.22),  # left arm counter-balances forward lunge
            (+0.24, -0.20, +0.30),
            (-0.10, +0.04, +0.36),
            (-0.38, +0.26, +0.48),  # left arm swings forward as counterweight to rearward haul!
            (-0.46, +0.32, +0.54),
            (-0.26, +0.18, +0.38),
            (-0.08, +0.06, +0.14),
            ( 0.00,  0.00,  0.00),
        ]
        sh_pos = None
        sh_rot = None
        ant_sweep = 0.0
        toss_pos = [
            _rest_t(scene, "swimmer_dirt_toss"),
            _rest_t(scene, "swimmer_dirt_toss"),
            (-0.18, 0.14, +0.76),  # f2 picked up from bridge tile ahead!
            (-0.22, 0.32, +0.46),  # f3 hauled back off bridge!
            (-0.20, 0.52, +0.10),  # f4 high rearward scoop-back (shovelgravel.wav)!
            (-0.16, 0.54, -0.26),  # f5 flying behind swimmer!
            (-0.12, 0.30, -0.50),  # f6 landing behind swimmer!
            _rest_t(scene, "swimmer_dirt_toss"),
            _rest_t(scene, "swimmer_dirt_toss"),
        ]

    # Floor safety guard: ensure shovel tip & body never clip below Y = 0.0 during low dig keyframes.
    node_verts = _visible_node_verts(scene)
    ub_qs = _quat_track(_rest_r(scene, "upper_body"), ub_e)
    hd_qs = _quat_track(_rest_r(scene, "head_group"), hd_e)
    ar_qs = _quat_track(_rest_r(scene, "arm_right"), ar_d) if "arm_right" in scene.nodes else []
    fr_qs = _quat_track(_rest_r(scene, "forearm_right"), fr_d) if "forearm_right" in scene.nodes else []
    al_qs = _quat_track(_rest_r(scene, "arm_left"), al_d) if "arm_left" in scene.nodes else []
    ub_t_safe: List[Vec3] = []
    for k in range(len(times)):
        px, py, pz = ub_t[k]
        ov: Dict[str, Dict[str, Tuple[float, ...]]] = {
            "upper_body": {"translation": (px, py, pz), "rotation": ub_qs[k]},
            "head_group": {"rotation": hd_qs[k]},
        }
        if ar_qs:
            ov["arm_right"] = {"rotation": ar_qs[k]}
        if fr_qs:
            ov["forearm_right"] = {"rotation": fr_qs[k]}
        if al_qs:
            ov["arm_left"] = {"rotation": al_qs[k]}
        if sh_pos is not None and sh_rot is not None and "shovel" in scene.nodes:
            ov["shovel"] = {"translation": sh_pos[k], "rotation": sh_rot[k]}
        my = _eval_pose_min_y(scene, ov, node_verts)
        if my < 0.004:
            py += 0.006 - my
        ub_t_safe.append((px, py, pz))
    ub_t_safe[-1] = ub_t_safe[0]

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), ub_t_safe),
        AnimationChannel("upper_body", "rotation", list(times), ub_qs),
        AnimationChannel("head_group", "rotation", list(times), hd_qs),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(
            AnimationChannel(
                "gaster_group",
                "rotation",
                list(times),
                _quat_track(_rest_r(scene, "gaster_group"), [(-0.38 * rx, 0.0, 0.0) for rx, _, _ in ub_e]),
            )
        )
    for node_n, deltas in (("arm_right", ar_d), ("forearm_right", fr_d), ("arm_left", al_d)):
        if node_n in scene.nodes and scene.get_node(node_n):
            channels.append(AnimationChannel(node_n, "rotation", list(times), _quat_track(_rest_r(scene, node_n), deltas)))
    if sh_pos is not None and sh_rot is not None and "shovel" in scene.nodes:
        channels.append(AnimationChannel("shovel", "translation", list(times), sh_pos))
        channels.append(AnimationChannel("shovel", "rotation", list(times), sh_rot))
    for node_n, side in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if node_n in scene.nodes and scene.get_node(node_n):
            ant_del = [(ant_sweep - 0.16 * rx, 0.0, side * 0.10 * ry) for rx, ry, _ in ub_e]
            channels.append(AnimationChannel(node_n, "rotation", list(times), _quat_track(_rest_r(scene, node_n), ant_del)))

    # Reuse Swimmer's hidden dirt/water toss FX prop to show dug mud clods/spray flying upward-back!
    toss_node = "swimmer_water_toss" if water else "swimmer_dirt_toss"
    if toss_node in scene.nodes:
        toss_sc: List[Vec3] = [
            _TINY,
            _TINY,
            (0.65, 0.65, 0.65),
            (1.05, 1.05, 1.05),
            (1.22, 1.15, 1.22) if water else (1.12, 1.08, 1.12),
            (1.15, 1.10, 1.15),
            (0.65, 0.65, 0.65),
            _TINY,
            _TINY,
        ]
        channels.append(AnimationChannel(toss_node, "translation", list(times), toss_pos))
        channels.append(AnimationChannel(toss_node, "scale", list(times), toss_sc))

    channels.extend(_hidden_prop_channels(scene, dur))
    clip = scene.add_animation(clip_name, channels, replace=True)
    sync_leg_flex_to_clip(scene, clip_name, knee_bow=1.05, splay=0.25, swivel=0.0)
    return clip


def add_gameplay_clips(scene: SceneBuilder, ant_class: str) -> Tuple[AnimationClip, ...]:
    """Attach team readability polish, `lunchbox_socket`, Carry/Death clips, and Swimmer extra clips."""
    apply_team_readability_polish(scene, ant_class)
    add_lunchbox_socket(scene, ant_class)
    clips: List[AnimationClip] = [
        _add_carry_walk(scene, ant_class),
        _add_carry_idle(scene, ant_class),
    ]
    clips.extend(_add_death_clips(scene, ant_class))
    if ant_class == "swimmer":
        clips.append(_add_swimmer_idle_water(scene))
        clips.append(_add_swimmer_bridge_demolish(scene, "BridgeDemolishLand", SWIMMER_EXTRA_DURATIONS["BridgeDemolishLand"], water=False))
        clips.append(_add_swimmer_bridge_demolish(scene, "BridgeDemolishWater", SWIMMER_EXTRA_DURATIONS["BridgeDemolishWater"], water=True))
    return tuple(clips)


__all__ = [
    "CARRY_IDLE_DURATION",
    "CARRY_WALK_DURATION",
    "DEATH_DURATIONS",
    "LUNCHBOX_SOCKET_NODE",
    "SWIMMER_EXTRA_DURATIONS",
    "add_gameplay_clips",
    "add_lunchbox_socket",
    "apply_team_readability_polish",
]
