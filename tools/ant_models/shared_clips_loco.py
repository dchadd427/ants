"""Authentic 1998 shared locomotion & action glTF clips across all 6 ant classes.

Pure-stdlib safe on import (mirrors `hit_clips.py` / `thief_attack.py`) and hooked at the end
of the six hit builders:
- `"Walk"`    (`*wg`, 12 frames, `0.60 s` on all 6 classes): alternating opposite-pair leg
  strides, hip bounce, counter-swinging arms (both standard & Combat rig), head stabilization,
  and seamless loop closure with stance soles planted on `Y = 0.0`.
- `"Harvest"` (`*gf`, exact CHD durations `0.32..0.44 s`): snappy forward stoop, reaching arms
  & mandible scoop-chomp, grounded soles, and upright recovery.
- `"CantGo"`  (`*cg`, exact CHD durations `0.36..1.38 s`): class-specific 1998 head-shake,
  shrug, side-lean, and exasperated gestures with grounded soles.
- `"Enter"`   (0.50..1.24 s): full-size headfirst dive, deposit and reverse ascent.
- `"Hatch"`   (0.30..0.64 s): full-size backwards climb, abdomen first, then upright landing.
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
        from .base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip
        from .leg_rig import LEG_NODES, _quat_conj, _quat_rotate, _shortest_arc_quat, _solve_knee_scale, leg_rig_info
        from .mesh_core import AnimationChannel, AnimationClip, SceneBuilder, quat_from_axis_angle, quat_from_euler_xyz, quat_mul
    except ImportError:
        from base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip  # type: ignore
        from leg_rig import LEG_NODES, _quat_conj, _quat_rotate, _shortest_arc_quat, _solve_knee_scale, leg_rig_info  # type: ignore
        from mesh_core import AnimationChannel, AnimationClip, SceneBuilder, quat_from_axis_angle, quat_from_euler_xyz, quat_mul  # type: ignore

Vec3 = Tuple[float, float, float]
Quat = Tuple[float, float, float, float]

_HIDE_SCALE: Vec3 = (1e-4, 1e-4, 1e-4)
_SHOW_SCALE: Vec3 = (1.0, 1.0, 1.0)
_HIDDEN_PROP_NODES: Tuple[str, ...] = (
    "thief_whip_lasso",
    "thief_whip_crack",
    "thief_whip_recoil",
    "snorkel_water_glob",
    "snorkel_water_spray_a",
    "snorkel_water_spray_b",
)

# Exact 1998 CHD durations (seconds) from `docs/chd_table4_animations.json`.
_DURATIONS: Dict[str, Dict[str, float]] = {
    "Walk": {"worker": 0.60, "combat": 0.60, "thief": 0.60, "bomber": 0.60, "swimmer": 0.60, "fire": 0.60},
    "Harvest": {"worker": 0.42, "combat": 0.36, "thief": 0.34, "bomber": 0.44, "swimmer": 0.32, "fire": 0.40},
    "CantGo": {"worker": 0.36, "combat": 0.62, "thief": 0.89, "bomber": 1.38, "swimmer": 0.96, "fire": 0.66},
    "Enter": {"worker": 1.00, "combat": 1.20, "thief": 1.00, "bomber": 1.24, "swimmer": 0.90, "fire": 0.50},
    "Hatch": {"worker": 0.52, "combat": 0.64, "thief": 0.52, "bomber": 0.64, "swimmer": 0.48, "fire": 0.30},
}


def _rest_t(scene: SceneBuilder, node: str) -> Vec3:
    xf = scene.get_node_transform(node)
    return xf.translation if xf is not None else (0.0, 0.0, 0.0)


def _rest_r(scene: SceneBuilder, node: str) -> Quat:
    xf = scene.get_node_transform(node)
    return xf.rotation if xf is not None else (0.0, 0.0, 0.0, 1.0)


def _rest_s(scene: SceneBuilder, node: str) -> Vec3:
    xf = scene.get_node_transform(node)
    return xf.scale if xf is not None else (1.0, 1.0, 1.0)


def _align_quats(qs: Sequence[Quat], *, close_loop: bool = False) -> List[Quat]:
    out: List[Quat] = [qs[0]]
    for q in qs[1:]:
        if sum(a * b for a, b in zip(out[-1], q)) < 0.0:
            q = (-q[0], -q[1], -q[2], -q[3])
        out.append(q)
    if close_loop and len(out) >= 2:
        q_end = out[0]
        if sum(a * b for a, b in zip(out[-2], q_end)) < 0.0:
            q_end = (-q_end[0], -q_end[1], -q_end[2], -q_end[3])
        out[-1] = q_end
    return out


def _quat_rot_mat(q: Quat) -> "np.ndarray":
    x, y, z, w = q
    return np.array(
        [
            [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w)],
            [2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)],
            [2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y)],
        ],
        dtype=np.float64,
    )


def _arm_pairs(scene: SceneBuilder) -> List[Tuple[str, str, float]]:
    """Return `(upper_arm_node, forearm_node, side_sign)` handling both standard & Combat rigs."""
    pairs: List[Tuple[str, str, float]] = []
    if "left_arm_group" in scene.nodes and "right_arm_group" in scene.nodes:
        pairs.append(("left_arm_group", "left_forearm_group", +1.0))
        pairs.append(("right_arm_group", "right_forearm_group", -1.0))
    else:
        for side_tag, s in (("left", +1.0), ("right", -1.0)):
            a_n, f_n = f"arm_{side_tag}", f"forearm_{side_tag}"
            if a_n in scene.nodes:
                pairs.append((a_n, f_n if f_n in scene.nodes else "", s))
    return pairs


def _arm_scale(ant_class: str, side: float) -> float:
    if ant_class == "swimmer" and side < 0.0:
        return 0.45  # keep Swimmer's beach shovel smoothly clear of legs & floor
    if ant_class == "combat":
        return 0.72
    if ant_class == "fire" and side < 0.0:
        return 0.78
    return 1.0


def _hidden_prop_channels(scene: SceneBuilder, dur: float) -> List[AnimationChannel]:
    """Keep attack-only prop nodes (`thief_whip_*`, `snorkel_water_*`) hidden & worn bandana shown."""
    out: List[AnimationChannel] = []
    ts = [0.0, round(float(dur), 5)]
    for n in _HIDDEN_PROP_NODES:
        if n in scene.nodes:
            out.append(AnimationChannel(n, "scale", list(ts), [_HIDE_SCALE, _HIDE_SCALE], interpolation="STEP"))
    if "bandana_worn_group" in scene.nodes:
        out.append(AnimationChannel("bandana_worn_group", "scale", list(ts), [_SHOW_SCALE, _SHOW_SCALE], interpolation="STEP"))
    return out


def _visible_node_verts(scene: SceneBuilder) -> Dict[str, "np.ndarray"]:
    """Collect vertices of all visible rest nodes (excluding hidden `1e-4` attack props)."""
    out: Dict[str, "np.ndarray"] = {}
    hidden = set(_HIDDEN_PROP_NODES)
    for n, ps in scene.nodes.items():
        if not ps or n in hidden:
            continue
        sx, sy, sz = _rest_s(scene, n)
        if max(abs(sx), abs(sy), abs(sz)) < 0.01:
            continue
        out[n] = np.vstack([np.asarray(p.positions, dtype=np.float64) for p in ps])
    return out


def _pose_matrices(scene: SceneBuilder, overrides, nodes) -> Dict[str, "np.ndarray"]:
    """Resolve animated local transforms through the rig, including unkeyed parents."""
    world: Dict[str, "np.ndarray"] = {}

    def _get(n: str) -> "np.ndarray":
        if n in world:
            return world[n]
        ov = overrides.get(n)
        t = ov["translation"] if (ov and "translation" in ov) else _rest_t(scene, n)
        r = ov["rotation"] if (ov and "rotation" in ov) else _rest_r(scene, n)
        s = ov["scale"] if (ov and "scale" in ov) else _rest_s(scene, n)
        m = np.eye(4, dtype=np.float64)
        m[:3, :3] = _quat_rot_mat(r) * np.asarray(s, dtype=np.float64)[None, :]
        m[:3, 3] = np.asarray(t, dtype=np.float64)
        parent = scene.get_node_parent(n)
        if parent:
            m = _get(parent) @ m
        world[n] = m
        return m

    for node in nodes:
        _get(node)
    return world


def _eval_pose_yz(
    scene: SceneBuilder,
    overrides: Dict[str, Dict[str, Tuple[float, ...]]],
    node_verts: Dict[str, "np.ndarray"],
) -> Tuple["np.ndarray", "np.ndarray"]:
    """Return stacked world-space `(Y, Z)` arrays across all visible vertices for a single pose."""
    world = _pose_matrices(scene, overrides, node_verts)
    ys_list: List["np.ndarray"] = []
    zs_list: List["np.ndarray"] = []
    for n, verts in node_verts.items():
        m = world[n]
        ys_list.append(verts @ m[1, :3] + m[1, 3])
        zs_list.append(verts @ m[2, :3] + m[2, 3])
    if not ys_list:
        return np.zeros(1, dtype=np.float64), np.zeros(1, dtype=np.float64)
    return np.concatenate(ys_list), np.concatenate(zs_list)


def _eval_pose_min_y(
    scene: SceneBuilder,
    overrides: Dict[str, Dict[str, Tuple[float, ...]]],
    node_verts: Dict[str, "np.ndarray"],
) -> float:
    """Exact world-space minimum Y across every visible mesh vertex for a single pose."""
    ys, _ = _eval_pose_yz(scene, overrides, node_verts)
    return float(ys.min())


def _leg_infos(scene: SceneBuilder, node_verts: Dict[str, "np.ndarray"]) -> list:
    t_ub0 = np.asarray(_rest_t(scene, "upper_body"), dtype=np.float64)
    r_ub0 = _rest_r(scene, "upper_body")
    inv_ub0 = _quat_conj(r_ub0)
    infos = []
    for node, pivot, hip in leg_rig_info(scene):
        lt0 = np.asarray(_rest_t(scene, node), dtype=np.float64)
        lr0 = _rest_r(scene, node)
        ls0 = np.asarray(_rest_s(scene, node), dtype=np.float64)
        verts = node_verts[node]
        hip_loc = _quat_rotate(_quat_conj(lr0), hip - lt0) / np.where(np.abs(ls0) > 1e-8, ls0, 1.0)
        hip_in_ub = _quat_rotate(inv_ub0, hip - t_ub0)
        v_rest = hip - lt0
        min_y_v = float(verts[:, 1].min())
        foot_low = verts[verts[:, 1] <= min_y_v + 0.014]
        if len(foot_low) == 0:
            foot_low = verts[[int(np.argmin(verts[:, 1]))]]
        foot_rest_min_y = float(_quat_rotate(lr0, foot_low * ls0)[:, 1].min())
        side = 1.0 if float(pivot[0]) >= 0.0 else -1.0
        is_rear = "rear" in node
        infos.append((node, lt0, lr0, ls0, hip_loc, hip_in_ub, v_rest, foot_low, foot_rest_min_y, side, is_rear))
    return infos


def _blink_closed_angle(scene: SceneBuilder) -> float:
    blink = next((c for c in scene.animations if c.name == "Blink"), None)
    if blink is not None:
        for ch in blink.channels:
            if ch.target_node == "eyelid_left" and ch.path == "rotation" and ch.values:
                inv0 = _quat_conj(_rest_r(scene, "eyelid_left"))
                best = 0.0
                for q in ch.values:
                    dq = quat_mul(inv0, q)
                    best = max(best, 2.0 * math.atan2(float(dq[0]), max(1e-9, abs(float(dq[3])))))
                if best > 0.1:
                    return best
    return float(EYELID_CLOSED_ANGLE)


def _eyelid_squint_channels(scene: SceneBuilder, times: Sequence[float], squints: Sequence[float], *, close_loop: bool = False) -> List[AnimationChannel]:
    if max((abs(s) for s in squints), default=0.0) < 1e-5:
        return []
    ang_max = _blink_closed_angle(scene)
    out: List[AnimationChannel] = []
    for lid_n in ("eyelid_left", "eyelid_right"):
        if lid_n in scene.nodes and scene.get_node(lid_n):
            r0 = _rest_r(scene, lid_n)
            qs = _align_quats([quat_mul(r0, quat_from_euler_xyz(rx=ang_max * float(sq))) for sq in squints], close_loop=close_loop)
            out.append(AnimationChannel(lid_n, "rotation", list(times), qs))
    return out


def _interp_rows(rows: Sequence[Tuple[float, ...]], u: float) -> Tuple[float, ...]:
    if u <= rows[0][0]:
        return rows[0]
    if u >= rows[-1][0]:
        return rows[-1]
    for i in range(len(rows) - 1):
        u0, u1 = rows[i][0], rows[i + 1][0]
        if u0 <= u <= u1:
            a = (u - u0) / max(1e-9, u1 - u0)
            return tuple((1.0 - a) * x + a * y for x, y in zip(rows[i], rows[i + 1]))
    return rows[-1]


# ---------------------------------------------------------------------------
# 1. Walk (`*wg`, 12 frames = 0.60 s seamless opposite-pair stride cycle)
# ---------------------------------------------------------------------------

# Bold, unmistakable overhead-readable `*wg` gait per ant class (exact 0.60 s loop, soles strictly >= 0.0).
# Tuple: (stride_z, lift_y, bounce_y, sway_x, lean_rx, twist_ry, roll_rz, arm_swing, rear_lead, lr_asym, duty, hip_swivel).
_WALK_GAIT_CFG: Dict[str, Tuple[float, ...]] = {
    "worker":  (0.174, 0.110, 0.046, 0.015, 0.14, 0.140, 0.048, 0.88, 0.28, 0.04, 0.54, 0.20),
    "combat":  (0.180, 0.106, 0.032, 0.007, 0.16, 0.095, 0.022, 0.78, 0.34, 0.05, 0.56, 0.12),
    "thief":   (0.166, 0.102, 0.040, 0.012, 0.20, 0.145, 0.044, 0.82, 0.38, 0.06, 0.52, 0.24),
    "bomber":  (0.162, 0.104, 0.044, 0.018, 0.14, 0.135, 0.056, 0.74, 0.32, 0.05, 0.56, 0.18),
    "swimmer": (0.160, 0.114, 0.040, 0.016, 0.12, 0.130, 0.052, 0.72, 0.36, 0.05, 0.54, 0.22),
    "fire":    (0.172, 0.116, 0.050, 0.015, 0.14, 0.138, 0.048, 0.80, 0.32, 0.04, 0.52, 0.20),
}


def solve_walk_leg_channels(
    scene: SceneBuilder,
    ant_class: str,
    times: Sequence[float],
    ub_ts: Sequence[Vec3],
    ub_rs: Sequence[Quat],
    legs: Optional[list] = None,
    *,
    stride_scale: float = 1.0,
) -> List[AnimationChannel]:
    """Solve exact hip-locked, floor-safe (Y >= 0) 4-leg stride channels for Walk & CarryWalk."""
    if legs is None:
        legs = _leg_infos(scene, _visible_node_verts(scene))
    (
        stride_z, lift_y, _bounce_y, _sway_x, _lean_rx, _twist_ry, _roll_rz, _arm_amp,
        rear_lead, lr_asym, duty, hip_swivel,
    ) = _WALK_GAIT_CFG.get(ant_class, _WALK_GAIT_CFG["worker"])
    stride_z *= float(stride_scale)
    lift_y *= (0.88 + 0.12 * float(stride_scale))
    swing_frac = 1.0 - duty
    n_steps = len(times) - 1

    leg_ts: Dict[str, List[Vec3]] = {info[0]: [] for info in legs}
    leg_rs: Dict[str, List[Quat]] = {info[0]: [] for info in legs}
    leg_ss: Dict[str, List[Vec3]] = {info[0]: [] for info in legs}

    for i in range(n_steps + 1):
        phi = 2.0 * math.pi * (i / max(1, n_steps))
        t_ub = np.asarray(ub_ts[i], dtype=np.float64)
        q_ub = ub_rs[i]
        for node, lt0, lr0, ls0, hip_loc, hip_in_ub, v_rest, foot_low, _foot_rest_min_y, side, is_rear in legs:
            h_target = t_ub + _quat_rotate(q_ub, hip_in_ub)
            # Pair A (mid_left + rear_right) vs Pair B (mid_right + rear_left), offset by rear_lead & L/R asymmetry.
            pair_b = (side < 0.0) ^ is_rear
            psi = (phi + (math.pi if pair_b else 0.0) + (rear_lead if is_rear else 0.0) + (lr_asym if side > 0.0 else -lr_asym)) % (2.0 * math.pi)
            u_cyc = psi / (2.0 * math.pi)
            if u_cyc < swing_frac:
                s_u = u_cyc / max(swing_frac, 1e-4)
                swing = math.sin(math.pi * s_u)
                z_off = -stride_z * math.cos(math.pi * s_u)
            else:
                st_u = (u_cyc - swing_frac) / max(duty, 1e-4)
                swing = 0.0
                z_off = stride_z * (1.0 - 2.0 * st_u)
            y_off = lift_y * (swing ** 1.05)
            # Crisp outward swing arc so overhead cameras clearly see each leg stepping & clearing
            # (tighter lateral swing on Combat keeps his heavy stride grounded without waddling).
            lat_arc = 0.012 if ant_class == "combat" else 0.026
            x_off = side * lat_arc * swing
            t_cur = np.array([lt0[0] + x_off, lt0[1] + y_off, lt0[2] + z_off], dtype=np.float64)
            s_cur = ls0.copy()
            q_swivel = quat_from_euler_xyz(ry=side * hip_swivel * swing) if swing > 1e-4 else (0.0, 0.0, 0.0, 1.0)
            q_base = quat_mul(q_swivel, lr0)
            q_cur = lr0
            for step in range(4):
                d_vec = h_target - t_cur
                s_rel = _solve_knee_scale(hip_loc * ls0, float(v_rest[1]), d_vec, knee_bow=1.22, splay=0.32, flex_bias=0.10 * swing)
                s_cur = ls0 * s_rel
                v_scaled = _quat_rotate(q_base, hip_loc * s_cur)
                q_cur = quat_mul(_shortest_arc_quat(v_scaled, d_vec), q_base)
                if step < 3:
                    foot_now = _quat_rotate(q_cur, foot_low * s_cur)
                    min_world_y = float(t_cur[1] + foot_now[:, 1].min())
                    t_cur[1] += y_off - min_world_y
            # Final sole floor lock: stance foot sits flush at Y=0.0, swing foot strictly >= y_off!
            foot_final = _quat_rotate(q_cur, foot_low * s_cur)
            t_cur[1] += max(0.0, y_off) - float(t_cur[1] + foot_final[:, 1].min())
            # Re-aim once more after final Y clamp for sub-0.2 mm hip accuracy!
            d_vec = h_target - t_cur
            s_rel = _solve_knee_scale(hip_loc * ls0, float(v_rest[1]), d_vec, knee_bow=1.22, splay=0.32, flex_bias=0.10 * swing)
            s_cur = ls0 * s_rel
            v_scaled = _quat_rotate(q_base, hip_loc * s_cur)
            q_cur = quat_mul(_shortest_arc_quat(v_scaled, d_vec), q_base)
            foot_final2 = _quat_rotate(q_cur, foot_low * s_cur)
            floor_err = float(t_cur[1] + foot_final2[:, 1].min())
            if floor_err < 0.0:
                t_cur[1] -= floor_err

            leg_ts[node].append((float(t_cur[0]), float(t_cur[1]), float(t_cur[2])))
            leg_rs[node].append(q_cur)
            leg_ss[node].append((float(s_cur[0]), float(s_cur[1]), float(s_cur[2])))

    out: List[AnimationChannel] = []
    for info in legs:
        n = info[0]
        leg_ts[n][-1] = leg_ts[n][0]
        leg_ss[n][-1] = leg_ss[n][0]
        out.append(AnimationChannel(n, "translation", list(times), leg_ts[n]))
        out.append(AnimationChannel(n, "rotation", list(times), _align_quats(leg_rs[n], close_loop=True)))
        out.append(AnimationChannel(n, "scale", list(times), leg_ss[n]))
    return out


def _add_walk_clip(scene: SceneBuilder, ant_class: str, node_verts: Dict[str, "np.ndarray"], legs: list) -> AnimationClip:
    del node_verts
    dur = _DURATIONS["Walk"][ant_class]
    n_steps = 24
    times = [round(dur * (i / n_steps), 5) for i in range(n_steps + 1)]
    (
        _stride_z, _lift_y, bounce_y, sway_x, lean_rx, twist_ry, roll_rz, arm_amp,
        _rear_lead, _lr_asym, _duty, _hip_swivel,
    ) = _WALK_GAIT_CFG.get(ant_class, _WALK_GAIT_CFG["worker"])

    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")
    r_gs0 = _rest_r(scene, "gaster_group") if "gaster_group" in scene.nodes else None
    arms = _arm_pairs(scene)
    r_arms = {n: _rest_r(scene, n) for a, f, _ in arms for n in (a, f) if n}
    ant_nodes = [n for n in ("antenna_left", "antenna_right") if n in scene.nodes and scene.get_node(n)]
    r_ants = {n: _rest_r(scene, n) for n in ant_nodes}
    tail_nodes = [n for n in ("bandana_tails", "bandana_tail_lower") if n in scene.nodes and scene.get_node(n)]
    r_tails = {n: _rest_r(scene, n) for n in tail_nodes}

    ub_ts: List[Vec3] = []
    ub_rs: List[Quat] = []
    hd_rs: List[Quat] = []
    gs_rs: List[Quat] = []
    arm_rs: Dict[str, List[Quat]] = {n: [] for n in r_arms}
    ant_rs: Dict[str, List[Quat]] = {n: [] for n in ant_nodes}
    tail_rs: Dict[str, List[Quat]] = {n: [] for n in tail_nodes}

    for i in range(n_steps + 1):
        phi = 2.0 * math.pi * (i / n_steps)
        s1, c1 = math.sin(phi), math.cos(phi)
        s2, c2 = math.sin(2.0 * phi), math.cos(2.0 * phi)
        # Lively double-frequency insect march bounce + brisk swagger!
        dy = -0.012 + bounce_y * (0.5 - 0.5 * c2)
        dx = sway_x * s1
        dz = 0.012 * s2
        t_ub = (bx + dx, by + dy, bz + dz)
        q_ub = quat_mul(r_ub0, quat_from_euler_xyz(rx=lean_rx + 0.08 * s2, ry=twist_ry * s1, rz=-roll_rz * s1))
        ub_ts.append(t_ub)
        ub_rs.append(q_ub)

        # Head counter-stabilizes briskly while nodding lightly with each stride.
        hd_rs.append(quat_mul(r_hd0, quat_from_euler_xyz(rx=-0.06 - 0.05 * s2, ry=-0.62 * twist_ry * s1, rz=0.68 * roll_rz * s1)))
        if r_gs0 is not None:
            gs_rs.append(quat_mul(r_gs0, quat_from_euler_xyz(rx=-0.06 + 0.16 * c2, ry=-0.14 * s1)))

        # Bold opposite-arm counter-swing + lively elbow pump (unmistakable from 53 deg overhead!).
        for a_n, f_n, side in arms:
            k = _arm_scale(ant_class, side)
            swing_a = -side * arm_amp * k * s1
            arm_rs[a_n].append(quat_mul(r_arms[a_n], quat_from_euler_xyz(rx=swing_a, ry=side * 0.14 * k * s1, rz=side * (0.10 + 0.08 * c2) * k)))
            if f_n:
                f_bend = (-0.22 - 0.34 * max(0.0, -swing_a)) * k
                arm_rs[f_n].append(quat_mul(r_arms[f_n], quat_from_euler_xyz(rx=f_bend)))

        for idx_a, an in enumerate(ant_nodes):
            sgn = +1.0 if idx_a == 0 else -1.0
            ant_rs[an].append(quat_mul(r_ants[an], quat_from_euler_xyz(rx=-0.22 * c2, rz=sgn * 0.18 * s1)))
        for idx_t, tn in enumerate(tail_nodes):
            tail_rs[tn].append(quat_mul(r_tails[tn], quat_from_euler_xyz(rx=0.18 * s2, ry=(0.26 if idx_t == 0 else -0.20) * s1)))

    # Enforce exact periodic loop closure (frame -1 == frame 0).
    ub_ts[-1] = ub_ts[0]
    ub_rs_aligned = _align_quats(ub_rs, close_loop=True)
    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), ub_ts),
        AnimationChannel("upper_body", "rotation", list(times), ub_rs_aligned),
        AnimationChannel("head_group", "rotation", list(times), _align_quats(hd_rs, close_loop=True)),
    ]
    if r_gs0 is not None:
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _align_quats(gs_rs, close_loop=True)))
    for n, qs in arm_rs.items():
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(qs, close_loop=True)))
    for n, qs in ant_rs.items():
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(qs, close_loop=True)))
    for n, qs in tail_rs.items():
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(qs, close_loop=True)))
    channels.extend(solve_walk_leg_channels(scene, ant_class, times, ub_ts, ub_rs_aligned, legs))
    channels.extend(_hidden_prop_channels(scene, dur))
    return scene.add_animation("Walk", channels, replace=True)


# ---------------------------------------------------------------------------
# 2. Harvest (`*gf`, snappy forward stoop, reach & mandible chomp-scoop)
# ---------------------------------------------------------------------------

def _add_harvest_clip(scene: SceneBuilder, ant_class: str, node_verts: Dict[str, "np.ndarray"]) -> AnimationClip:
    dur = _DURATIONS["Harvest"][ant_class]
    # Limit forward stoop slightly on tall-helmet/goggle/shovel classes so face/gear stay clear of Y=0.
    stoop_scale = {"worker": 1.00, "combat": 0.78, "thief": 0.92, "bomber": 0.78, "swimmer": 0.74, "fire": 0.72}.get(ant_class, 0.85)
    # Rows: (u, dy, dz, ub_rx, hd_rx, gs_rx, arm_rx, arm_rz, fore_rx, mand_rx, mand_sx)
    key_rows = [
        (0.00, +0.000, +0.000, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, 1.00),
        (0.16, -0.014, +0.022, +0.34 * stoop_scale, +0.10, +0.10, +0.26, +0.16, -0.14, +0.18, 1.12),
        (0.36, -0.036, +0.056, +0.78 * stoop_scale, +0.16, +0.24, +0.58, +0.28, -0.26, +0.28, 1.18),
        (0.54, -0.044, +0.068, +0.94 * stoop_scale, +0.12, +0.30, +0.70, +0.18, -0.34, -0.20, 0.84),  # deep scoop & chomp shut!
        (0.70, -0.030, +0.048, +0.62 * stoop_scale, -0.04, +0.18, +0.44, +0.22, -0.22, -0.14, 0.90),  # lift food up
        (0.86, +0.008, +0.008, -0.08, -0.06, -0.06, -0.10, +0.10, -0.08, +0.04, 1.02),                # brisk upright rebound
        (1.00, +0.000, +0.000, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, 1.00),
    ]
    us = [round(i / 16.0, 5) for i in range(17)]
    times = [round(dur * u, 5) for u in us]
    samples = [_interp_rows(key_rows, u) for u in us]

    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")
    r_gs0 = _rest_r(scene, "gaster_group") if "gaster_group" in scene.nodes else None
    arms = _arm_pairs(scene)
    r_arms = {n: _rest_r(scene, n) for a, f, _ in arms for n in (a, f) if n}

    ub_ts: List[Vec3] = []
    ub_rs: List[Quat] = []
    hd_rs: List[Quat] = []
    gs_rs: List[Quat] = []
    arm_rs: Dict[str, List[Quat]] = {n: [] for n in r_arms}

    for row in samples:
        _, dy, dz, ub_rx, hd_rx, gs_rx, a_rx, a_rz, f_rx, _, _ = row
        q_ub = quat_mul(r_ub0, quat_from_euler_xyz(rx=ub_rx))
        q_hd = quat_mul(r_hd0, quat_from_euler_xyz(rx=hd_rx))
        ov: Dict[str, Dict[str, Tuple[float, ...]]] = {
            "upper_body": {"translation": (bx, by + dy, bz + dz), "rotation": q_ub},
            "head_group": {"rotation": q_hd},
        }
        if r_gs0 is not None:
            q_gs = quat_mul(r_gs0, quat_from_euler_xyz(rx=gs_rx))
            ov["gaster_group"] = {"rotation": q_gs}
            gs_rs.append(q_gs)
        for a_n, f_n, side in arms:
            k = _arm_scale(ant_class, side)
            qa = quat_mul(r_arms[a_n], quat_from_euler_xyz(rx=a_rx * k, rz=side * a_rz * k))
            ov[a_n] = {"rotation": qa}
            arm_rs[a_n].append(qa)
            if f_n:
                qf = quat_mul(r_arms[f_n], quat_from_euler_xyz(rx=f_rx * k))
                ov[f_n] = {"rotation": qf}
                arm_rs[f_n].append(qf)
        # Floor safety guard: if tall headgear, fists, or shovel dip near Y=0 during stoop, gently lift `dy`.
        min_y = _eval_pose_min_y(scene, ov, node_verts)
        if min_y < 0.006:
            dy += 0.008 - min_y
        ub_ts.append((bx, by + dy, bz + dz))
        ub_rs.append(q_ub)
        hd_rs.append(q_hd)

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), ub_ts),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats(ub_rs, close_loop=True)),
        AnimationChannel("head_group", "rotation", list(times), _align_quats(hd_rs, close_loop=True)),
    ]
    if r_gs0 is not None:
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _align_quats(gs_rs, close_loop=True)))
    for n, qs in arm_rs.items():
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(qs, close_loop=True)))
    if "mandibles" in scene.nodes and scene.get_node("mandibles"):
        r_m0 = _rest_r(scene, "mandibles")
        s_m0 = _rest_s(scene, "mandibles")
        channels.append(AnimationChannel("mandibles", "rotation", list(times), _align_quats([quat_mul(r_m0, quat_from_euler_xyz(rx=r[9])) for r in samples], close_loop=True)))
        channels.append(AnimationChannel("mandibles", "scale", list(times), [(s_m0[0] * r[10], s_m0[1], s_m0[2]) for r in samples]))
    for ant_n, s in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if ant_n in scene.nodes and scene.get_node(ant_n):
            r_a0 = _rest_r(scene, ant_n)
            channels.append(AnimationChannel(ant_n, "rotation", list(times), _align_quats([quat_mul(r_a0, quat_from_euler_xyz(rx=-0.26 * r[3], rz=s * 0.08 * r[3])) for r in samples], close_loop=True)))
    channels.extend(_hidden_prop_channels(scene, dur))
    clip = scene.add_animation("Harvest", channels, replace=True)
    sync_leg_flex_to_clip(scene, "Harvest", swivel=0.0)
    return clip


# ---------------------------------------------------------------------------
# 3. CantGo (`*cg`, class-specific 1998 "nope / can't go!" gesture)
# ---------------------------------------------------------------------------

def _add_cantgo_clip(scene: SceneBuilder, ant_class: str) -> AnimationClip:
    dur = _DURATIONS["CantGo"][ant_class]
    # Columns: (u, dx, dy, ub_rx, ub_ry, ub_rz, hd_ry, hd_rz, arm_rx, arm_rz, fore_rx, squint)
    if ant_class == "worker":
        # Snappy quick left-right-left head shake NO + perked shrug (agcg301, 0.36s).
        rows = [
            (0.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
            (0.18, +0.006, +0.008, -0.04, +0.06, -0.04, +0.42, -0.10, -0.24, +0.34, -0.22, 0.12),
            (0.45, -0.006, +0.010, -0.06, -0.08, +0.05, -0.46, +0.12, -0.28, +0.40, -0.26, 0.16),
            (0.72, +0.004, +0.006, -0.04, +0.05, -0.03, +0.32, -0.08, -0.20, +0.30, -0.18, 0.10),
            (1.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
        ]
    elif ant_class == "combat":
        # Heavy brawler palms-out shrug + gruff head-shake NO & squint (accg301, 0.62s).
        rows = [
            (0.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
            (0.20, 0.000, +0.012, -0.08, +0.08, -0.04, +0.34, -0.08, -0.34, +0.48, -0.28, 0.34),
            (0.42, 0.000, +0.016, -0.10, -0.10, +0.05, -0.38, +0.10, -0.42, +0.56, -0.32, 0.42),
            (0.66, 0.000, +0.014, -0.08, +0.08, -0.04, +0.30, -0.08, -0.36, +0.50, -0.26, 0.36),
            (0.84, 0.000, +0.004, -0.02, -0.03, +0.02, -0.12, +0.03, -0.12, +0.18, -0.10, 0.12),
            (1.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
        ]
    elif ant_class == "thief":
        # Playful exasperated big side-to-side body tilt & arm-fling shrug (atcg301, 0.89s).
        rows = [
            (0.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
            (0.16, +0.014, +0.006, -0.06, +0.10, -0.18, +0.26, -0.14, -0.38, +0.54, -0.26, 0.10),
            (0.38, -0.016, +0.004, -0.08, -0.12, +0.24, -0.32, +0.18, -0.46, +0.64, -0.30, 0.16),
            (0.60, -0.020, +0.002, -0.06, -0.14, +0.28, -0.28, +0.22, -0.44, +0.62, -0.28, 0.18),
            (0.80, +0.010, +0.006, -0.04, +0.08, -0.12, +0.20, -0.10, -0.24, +0.36, -0.16, 0.08),
            (1.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
        ]
    elif ant_class == "bomber":
        # Long comic double head-shake NO + rocking goggle-bob shrug (abcg301, 1.38s).
        rows = [
            (0.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
            (0.14, +0.008, +0.008, -0.06, +0.08, -0.06, +0.38, -0.12, -0.28, +0.44, -0.24, 0.14),
            (0.32, -0.010, +0.010, -0.08, -0.10, +0.08, -0.42, +0.14, -0.34, +0.52, -0.28, 0.18),
            (0.50, +0.010, +0.008, -0.06, +0.10, -0.08, +0.40, -0.14, -0.32, +0.48, -0.26, 0.16),
            (0.68, -0.008, +0.010, -0.08, -0.08, +0.06, -0.38, +0.12, -0.30, +0.46, -0.24, 0.16),
            (0.84, +0.005, +0.004, -0.04, +0.04, -0.04, +0.20, -0.06, -0.16, +0.26, -0.14, 0.08),
            (1.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
        ]
    elif ant_class == "swimmer":
        # Expressive scuba-mask head roll side-to-side + nope shrug (ascg301, 0.96s).
        rows = [
            (0.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
            (0.18, +0.010, +0.006, -0.04, +0.08, -0.08, +0.24, -0.28, -0.30, +0.46, -0.22, 0.12),
            (0.42, -0.012, +0.008, -0.06, -0.10, +0.10, -0.28, +0.32, -0.36, +0.54, -0.26, 0.16),
            (0.66, +0.010, +0.006, -0.04, +0.08, -0.08, +0.22, -0.26, -0.28, +0.44, -0.20, 0.12),
            (0.84, -0.004, +0.002, -0.02, -0.04, +0.04, -0.10, +0.12, -0.12, +0.20, -0.10, 0.05),
            (1.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
        ]
    else:
        # Fire: emphatic fire-helmet shake NO + crisp hands-out shrug (afcg301, 0.66s).
        rows = [
            (0.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
            (0.18, +0.008, +0.008, -0.05, +0.08, -0.06, +0.36, -0.14, -0.28, +0.42, -0.24, 0.14),
            (0.40, -0.010, +0.010, -0.06, -0.10, +0.08, -0.40, +0.16, -0.34, +0.48, -0.28, 0.18),
            (0.64, +0.008, +0.008, -0.05, +0.08, -0.06, +0.34, -0.14, -0.28, +0.42, -0.22, 0.14),
            (0.84, -0.004, +0.003, -0.02, -0.04, +0.03, -0.16, +0.06, -0.12, +0.18, -0.10, 0.06),
            (1.00, 0.000, 0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),
        ]

    times = [round(dur * r[0], 5) for r in rows]
    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")
    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx + r[1], by + r[2], bz) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats([quat_mul(r_ub0, quat_from_euler_xyz(rx=r[3], ry=r[4], rz=r[5])) for r in rows], close_loop=True)),
        AnimationChannel("head_group", "rotation", list(times), _align_quats([quat_mul(r_hd0, quat_from_euler_xyz(ry=r[6], rz=r[7])) for r in rows], close_loop=True)),
    ]
    if "gaster_group" in scene.nodes:
        r_gs0 = _rest_r(scene, "gaster_group")
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _align_quats([quat_mul(r_gs0, quat_from_euler_xyz(ry=-0.5 * r[4], rz=-0.6 * r[5])) for r in rows], close_loop=True)))
    for a_n, f_n, side in _arm_pairs(scene):
        k = _arm_scale(ant_class, side)
        r_a0 = _rest_r(scene, a_n)
        channels.append(AnimationChannel(a_n, "rotation", list(times), _align_quats([quat_mul(r_a0, quat_from_euler_xyz(rx=r[8] * k, rz=side * r[9] * k)) for r in rows], close_loop=True)))
        if f_n:
            r_f0 = _rest_r(scene, f_n)
            channels.append(AnimationChannel(f_n, "rotation", list(times), _align_quats([quat_mul(r_f0, quat_from_euler_xyz(rx=r[10] * k)) for r in rows], close_loop=True)))
    for ant_n, s in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if ant_n in scene.nodes and scene.get_node(ant_n):
            r_an0 = _rest_r(scene, ant_n)
            channels.append(AnimationChannel(ant_n, "rotation", list(times), _align_quats([quat_mul(r_an0, quat_from_euler_xyz(rx=0.12 * abs(r[6]), rz=s * 0.28 * r[6])) for r in rows], close_loop=True)))
    for tn, mult in (("bandana_tails", 1.0), ("bandana_tail_lower", 0.8)):
        if tn in scene.nodes and scene.get_node(tn):
            r_t0 = _rest_r(scene, tn)
            channels.append(AnimationChannel(tn, "rotation", list(times), _align_quats([quat_mul(r_t0, quat_from_euler_xyz(ry=-0.55 * mult * r[6], rz=0.45 * mult * r[7])) for r in rows], close_loop=True)))
    for side in ("left", "right"):
        ball = f"eye_ball_{side}"
        if ball in scene.nodes:
            r_b0 = _rest_r(scene, ball)
            channels.append(AnimationChannel(ball, "rotation", list(times), _align_quats([quat_mul(r_b0, quat_from_axis_angle((0.0, 1.0, 0.0), 0.35 * r[6])) for r in rows], close_loop=True)))
    channels.extend(_eyelid_squint_channels(scene, times, [r[11] for r in rows], close_loop=True))
    channels.extend(_hidden_prop_channels(scene, dur))
    clip = scene.add_animation("CantGo", channels, replace=True)
    sync_leg_flex_to_clip(scene, "CantGo", swivel=0.0)
    return clip


# ---------------------------------------------------------------------------
# 4 & 5. Enter (`*en`) and Hatch (`*hatch`) — headfirst dive and backwards climb
# ---------------------------------------------------------------------------

# Rigid equipment poses in each node's local frame: Euler angles, pivot,
# offset. The raincoat and bomb pack are wider than the throat, so turn
# their long axes along the shaft. Keep arm-mounted props on their arms.
_BURROW_TUCKS = {
    "combat": {
        "gear_bandolier": ((-0.307, -0.118, -0.011), (0, 0.577, -0.002), (0.001, 0, 0)),
        "weather_rain_body": ((0, -0.08, 1.411), (0, 0.483, -0.015), (-0.078, 0.001, 0.003)),
        "gear_bow": ((0.728, 0.656, 0.103), (-0.404, 0.497, 0.076), (0.001, -0.005, -0.039)),
    },
    "thief": {
        "bandana_tails": ((-0.044, 0.062, 0.251), (0, 0, 0), (-0.003, 0, 0.001)),
        "bandana_tail_lower": ((-0.331, 0.965, 0.777), (0, 0, 0), (-0.011, -0.006, 0.026)),
    },
    "bomber": {
        "dynamite_pack": ((0.123, 0.023, 1.342), (0, 0.504, -0.12), (0.028, -0.008, 0.064)),
        "pack_bomb_center": ((0.178, 0, 0), (0, 0, 0), (0, 0, 0)),
    },
    "swimmer": {"shovel": ((1.132, 0.708, 0), (0, 0, 0), (0, 0.001, -0.031))},
    "fire": {"fire_helmet": ((-0.367, 0.148, 0.016), (0, 0.816, -0.018), (0.001, -0.006, 0.015))},
}


def _build_burrow_clip(
    scene: SceneBuilder,
    ant_class: str,
    clip_name: str,
    key_rows: Sequence[Tuple[float, ...]],
    node_verts: Dict[str, "np.ndarray"],
    legs: list,
    *,
    close_loop: bool,
) -> AnimationClip:
    """Rows give time, sink fraction, body/head/gaster pitch, arm pitch/roll, kick and tuck."""
    dur = _DURATIONS[clip_name][ant_class]
    # Key each 30 Hz runtime sample so independent glTF translation and
    # rotation interpolation cannot separate the hips between authored poses.
    intervals = math.ceil(float(np.float32(dur)) * 30)
    n_sub = intervals * math.ceil(36 / intervals)
    us = sorted({i / n_sub for i in range(n_sub + 1)} | {round(row[0], 6) for row in key_rows})
    times = [dur * u for u in us]
    samples = [_interp_rows(key_rows, u) for u in us]

    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")
    r_gs0 = _rest_r(scene, "gaster_group") if "gaster_group" in scene.nodes else None
    arms = _arm_pairs(scene)
    r_arms = {n: _rest_r(scene, n) for a, f, _ in arms for n in (a, f) if n}
    ant_nodes = [n for n in ("antenna_left", "antenna_right") if n in scene.nodes and scene.get_node(n)]
    r_ants = {n: _rest_r(scene, n) for n in ant_nodes}

    ub_ts: List[Vec3] = []
    ub_rs: List[Quat] = []
    hd_rs: List[Quat] = []
    gs_rs: List[Quat] = []
    arm_rs: Dict[str, List[Quat]] = {n: [] for n in r_arms}
    ant_rs: Dict[str, List[Quat]] = {n: [] for n in ant_nodes}
    leg_ts: Dict[str, List[Vec3]] = {info[0]: [] for info in legs}
    leg_rs: Dict[str, List[Quat]] = {info[0]: [] for info in legs}
    # Combat's poncho is attached after the hit builder. Author its track
    # against identity rest TRS even though its mesh is not attached yet.
    tucks = _BURROW_TUCKS.get(ant_class, {})
    extra = {}

    # Some simplified soles end just above ground. Find the smallest inward
    # rotation around each hip that brings an outward sole vertex to Y = 0.
    stance = {}
    for node, lt0, lr0, ls0, hip_loc, _, _, foot_low, _, side, _ in legs:
        hip_y = lt0[1] + _quat_rotate(lr0, hip_loc * ls0)[1]
        foot = _quat_rotate(lr0, (foot_low - hip_loc) * ls0)
        radius = np.hypot(foot[:, 0], foot[:, 1])
        reach = (side * foot[:, 0] > 0) & (radius >= hip_y)
        angles = np.arctan2(side * foot[reach, 0], -foot[reach, 1]) - np.arccos(hip_y / radius[reach])
        stance[node] = -side * float(angles.min()) if angles.size else 0.0

    for row in samples:
        u, sink_frac, ub_rx, hd_rx, gs_rx, a_rx, a_rz, kick, air_w = row
        t_ub = np.array([bx, by, bz], dtype=np.float64)
        scramble = air_w * math.sin(math.tau * (5.0 if close_loop else 4.0) * u)
        q_ub = quat_mul(r_ub0, quat_from_euler_xyz(rx=ub_rx))
        q_ub = quat_mul(quat_from_euler_xyz(ry=0.065 * scramble), q_ub)
        q_delta_ub = quat_mul(q_ub, _quat_conj(r_ub0))
        q_hd = quat_mul(r_hd0, quat_from_euler_xyz(rx=hd_rx))

        ov: Dict[str, Dict[str, Tuple[float, ...]]] = {
            "upper_body": {"translation": tuple(float(c) for c in t_ub), "rotation": q_ub},
            "head_group": {"rotation": q_hd},
        }
        if r_gs0 is not None:
            q_gs = quat_mul(r_gs0, quat_from_euler_xyz(rx=gs_rx))
            ov["gaster_group"] = {"rotation": q_gs}
            gs_rs.append(q_gs)
        for a_n, f_n, side in arms:
            k = _arm_scale(ant_class, side)
            qa = quat_mul(r_arms[a_n], quat_from_euler_xyz(rx=a_rx * k, rz=side * a_rz * k))
            ov[a_n] = {}
            if ant_class == "combat":
                qa = quat_mul(r_arms[a_n], quat_from_euler_xyz(rx=0.25 * air_w, rz=-side * 0.14 * air_w))
                x, y, z = _rest_t(scene, a_n)
                ov[a_n]["translation"] = (x + side * 0.026 * air_w, y, z)
                extra.setdefault((a_n, "translation"), []).append(ov[a_n]["translation"])
            ov[a_n]["rotation"] = qa
            arm_rs[a_n].append(qa)
            if f_n:
                qf = quat_mul(r_arms[f_n], quat_from_euler_xyz(rx=-0.18 * abs(a_rx) * k))
                ov[f_n] = {"rotation": qf}
                arm_rs[f_n].append(qf)
        for idx_a, an in enumerate(ant_nodes):
            sgn = +1.0 if idx_a == 0 else -1.0
            q_an = quat_mul(r_ants[an], quat_from_euler_xyz(rx=-0.12 * min(ub_rx, 1.5), rz=sgn * 0.08 * min(abs(ub_rx), 1.5)))
            ov[an] = {"rotation": q_an}
            ant_rs[an].append(q_an)

        for name, (angles, pivot, offset) in tucks.items():
            turn = quat_from_euler_xyz(*(air_w * a for a in angles))
            shift = np.asarray(pivot) - _quat_rotate(turn, np.asarray(pivot)) + air_w * np.asarray(offset)
            ov[name] = {
                "rotation": quat_mul(_rest_r(scene, name), turn),
                "translation": tuple(float(c) for c in (_rest_t(scene, name) + shift)),
            }
            for path, value in ov[name].items():
                extra.setdefault((name, path), []).append(value)

        # Lock every leg's hip onto full-size pitched `upper_body` (`0.000 mm` separation!).
        # Grounded at rest (`air_w == 0`), kicking skyward beside the vertical gaster during burrow dive!
        frame_legs: Dict[str, Tuple[np.ndarray, Quat]] = {}
        for node, _, lr0, ls0, hip_loc, hip_in_ub, *_, side, is_rear in legs:
            h_target = t_ub + _quat_rotate(q_ub, hip_in_ub)
            # Rotate about the attached hip. Opposite pairs paddle in phase.
            stroke = side * scramble * (1.0 if is_rear else -1.0)
            kick_rx = kick * (0.28 if is_rear else 0.14) + 0.24 * stroke
            if ant_class == "swimmer" and not is_rear:
                kick_rx += 0.22 * air_w  # sweep the broad flippers in beside the body
            kick_rz = stance[node] * (1.0 - air_w) - side * (0.25 * air_w + 0.09 * stroke)
            q_kick = quat_from_euler_xyz(rx=kick_rx, rz=kick_rz)
            q_use = quat_mul(q_delta_ub, quat_mul(q_kick, lr0))
            t_cur = h_target - _quat_rotate(q_use, hip_loc * ls0)
            frame_legs[node] = (t_cur, q_use)
            ov[node] = {"translation": tuple(float(c) for c in t_cur), "rotation": q_use}

        # Pivot above the lip before translating down the shaft. Center the entire
        # submerged silhouette, including gear well below the rim.
        ys, zs = _eval_pose_yz(scene, ov, node_verts)
        lift = -float(ys.min()) - sink_frac * (float(np.ptp(ys)) + 0.05)
        # Carry the head clear through the horizontal part of the pivot.
        # Worker hoods are attached after clip generation and need extra room.
        arc = 0.135 if ant_class == "worker" else 0.055
        lift += arc * math.sin(math.pi * max(0.0, ub_rx) / 3.02)
        sub = zs[ys + lift <= 0.14]
        z_mid = 0.5 * (zs.min() + zs.max())
        z_center = 0.5 * (sub.min() + sub.max())
        pitch_w = min(1.0, abs(ub_rx) / 2.72)
        pitch_w *= pitch_w * (3.0 - 2.0 * pitch_w)
        # Keep the shaft axis stable as the extremal vertex changes from
        # antenna to equipment to feet. Allow only a small fore/aft correction.
        axis = {"combat": -0.01, "fire": -0.04}.get(ant_class, 0.0)
        correction = -0.8 * z_mid - 0.2 * z_center - (axis - bz)
        z_comp = pitch_w * (axis - bz + max(-0.005, min(0.005, correction)))
        t_ub[1] += lift
        t_ub[2] += z_comp
        ub_ts.append((float(t_ub[0]), float(t_ub[1]), float(t_ub[2])))
        ub_rs.append(q_ub)
        hd_rs.append(q_hd)
        for node, (t_l, q_l) in frame_legs.items():
            t_l[1] += lift
            t_l[2] += z_comp
            leg_ts[node].append((float(t_l[0]), float(t_l[1]), float(t_l[2])))
            leg_rs[node].append(q_l)

    if close_loop:
        ub_ts[-1] = ub_ts[0]
        for info in legs:
            n = info[0]
            leg_ts[n][-1] = leg_ts[n][0]

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), ub_ts),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats(ub_rs, close_loop=close_loop)),
        AnimationChannel("head_group", "rotation", list(times), _align_quats(hd_rs, close_loop=close_loop)),
    ]
    if r_gs0 is not None:
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _align_quats(gs_rs, close_loop=close_loop)))
    for n, qs in arm_rs.items():
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(qs, close_loop=close_loop)))
    for n, qs in ant_rs.items():
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(qs, close_loop=close_loop)))
    for info in legs:
        n = info[0]
        channels.append(AnimationChannel(n, "translation", list(times), leg_ts[n]))
        channels.append(AnimationChannel(n, "rotation", list(times), _align_quats(leg_rs[n], close_loop=close_loop)))
    for (name, path), values in extra.items():
        if path == "rotation":
            values = _align_quats(values, close_loop=close_loop)
        elif close_loop:
            values[-1] = values[0]
        channels.append(AnimationChannel(name, path, list(times), values))
    channels.extend(_hidden_prop_channels(scene, dur))
    return scene.add_animation(clip_name, channels, replace=True)


def _add_enter_clip(scene: SceneBuilder, ant_class: str, node_verts: Dict[str, "np.ndarray"], legs: list) -> AnimationClip:
    # Mirror the dive around the deposit beat, including the short Fire clip.
    dive = [
        (0.00, 0.00, 0.00, 0.00,  0.00, 0.00,  0.00, 0.00, 0.00),
        (0.04, 0.00, 0.24, 0.10, -0.06, 0.12, -0.04, 0.10, 0.15),
        (0.10, 0.00, 1.46, 0.16, -0.36, 0.28, -0.10, 0.35, 0.70),
        (0.16, 0.00, 2.72, 0.08, -0.74, 0.24, -0.15, 0.55, 1.00),
        (0.20, 0.00, 3.02, 0.04, -0.86, 0.22, -0.16, 0.70, 1.00),
        (0.24, 0.10, 3.02, 0.04, -0.86, 0.22, -0.16, 0.80, 1.00),
        (0.38, 1.00, 3.02, 0.04, -0.86, 0.22, -0.16, 0.70, 1.00),
        (0.42, 1.18, 3.02, 0.04, -0.86, 0.22, -0.16, 0.55, 1.00),
    ]
    rows = dive + [(1.0 - row[0], *row[1:]) for row in reversed(dive)]
    return _build_burrow_clip(scene, ant_class, "Enter", rows, node_verts, legs, close_loop=True)


def _add_hatch_clip(scene: SceneBuilder, ant_class: str, node_verts: Dict[str, "np.ndarray"], legs: list) -> AnimationClip:
    rows = [
        (0.00, 1.16, 3.02, 0.04, -0.86, 0.22, -0.16, 0.50, 1.00),
        (0.08, 1.00, 3.02, 0.04, -0.86, 0.22, -0.16, 0.80, 1.00),
        (0.48, 0.12, 3.02, 0.04, -0.86, 0.22, -0.16, 0.65, 1.00),
        (0.56, 0.00, 3.02, 0.04, -0.86, 0.22, -0.16, 0.50, 1.00),
        (0.60, 0.00, 2.72, 0.10, -0.70, 0.30, -0.10, 0.40, 0.90),
        (0.74, 0.00, 1.34, 0.14, -0.30, 0.34,  0.08, 0.20, 0.50),
        (0.88, 0.00, -0.08, -0.06, 0.04, -0.12,  0.14, 0.00, 0.00),
        (1.00, 0.00, 0.00, 0.00,  0.00, 0.00,  0.00, 0.00, 0.00),
    ]
    return _build_burrow_clip(scene, ant_class, "Hatch", rows, node_verts, legs, close_loop=False)


# ---------------------------------------------------------------------------
# Public entrypoint hooked by `hit_clips.py` & `hit_clips_special.py`
# ---------------------------------------------------------------------------

def add_shared_loco_clips(scene: SceneBuilder, ant_class: str) -> List[AnimationClip]:
    """Attach authentic 1998 `"Walk"`, `"Harvest"`, `"CantGo"`, `"Enter"`, and `"Hatch"` clips."""
    cls = str(ant_class).strip().lower()
    if cls not in _DURATIONS["Walk"]:
        raise ValueError(f"Unknown ant_class {ant_class!r}")
    node_verts = _visible_node_verts(scene)
    legs = _leg_infos(scene, node_verts)
    return [
        _add_walk_clip(scene, cls, node_verts, legs),
        _add_harvest_clip(scene, cls, node_verts),
        _add_cantgo_clip(scene, cls),
        _add_enter_clip(scene, cls, node_verts, legs),
        _add_hatch_clip(scene, cls, node_verts, legs),
    ]


__all__ = ["add_shared_loco_clips", "solve_walk_leg_channels"]
