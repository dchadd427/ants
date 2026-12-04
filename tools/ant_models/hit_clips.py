"""Authentic 1998 Get-Hit (`*gh`) 3D `"Hit"` clips for Worker, Combat, and Fire Ants.

Pure-stdlib safe on import (mirrors `hit_clips_special.py` / `leg_rig.py`) and uses the exact
same COM-pivoted, floor-clamped `"root"` Y-hop & backward Z-recoil solver as Thief, Bomber,
and Swimmer so all 6 ant classes share unified knockback arcs (`min_y >= 0.0` at every sample):
- Worker `aggh` (0.80 s, 9 frames `[100, 100, 120, 80, 70, 60, 60, 60, 150]` ms):
  airborne Y-hop knockback onto back -> snappy kip-up forward roll -> upright rest.
- Combat `acgh` (0.88 s, 9 frames `[100, 100, 100, 100, 80, 100, 120, 120, 60]` ms):
  heavy Y-hop stagger back -> doubled-over gut-punch reel -> solid heave upright.
- Fire `afgh` (1.00 s, 10 frames `[100 x 10]` ms):
  jolt Y-hop recoil back -> helmet-heavy forward whiplash stumble -> proud recovery.
"""
from __future__ import annotations

import math
from typing import List, Optional, Sequence, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from .base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip
        from .gameplay_clips import add_gameplay_clips
        from .hit_clips_special import _ensure_hit_root, _quat_track, _solve_root_channels
        from .leg_rig import _quat_conj, _shortest_arc_quat
        from .mesh_core import AnimationChannel, AnimationClip, SceneBuilder, quat_from_euler_xyz, quat_mul
        from .shared_clips_hazards import add_hazard_clips
        from .shared_clips_loco import add_shared_loco_clips
    except ImportError:
        from base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip  # type: ignore
        from gameplay_clips import add_gameplay_clips  # type: ignore
        from hit_clips_special import _ensure_hit_root, _quat_track, _solve_root_channels  # type: ignore
        from leg_rig import _quat_conj, _shortest_arc_quat  # type: ignore
        from mesh_core import AnimationChannel, AnimationClip, SceneBuilder, quat_from_euler_xyz, quat_mul  # type: ignore
        from shared_clips_hazards import add_hazard_clips  # type: ignore
        from shared_clips_loco import add_shared_loco_clips  # type: ignore

Vec3 = Tuple[float, float, float]
Quat = Tuple[float, float, float, float]


def _rest_t(scene: SceneBuilder, node: str) -> Vec3:
    xf = scene.get_node_transform(node)
    return xf.translation if xf is not None else (0.0, 0.0, 0.0)


def _rest_r(scene: SceneBuilder, node: str) -> Quat:
    xf = scene.get_node_transform(node)
    return xf.rotation if xf is not None else (0.0, 0.0, 0.0, 1.0)


def _align_quats(qs: Sequence[Quat], *, close_loop: bool = True) -> List[Quat]:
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


def _quat_rot_mat(q: Quat) -> np.ndarray:
    x, y, z, w = q
    return np.array(
        [
            [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - z * w), 2.0 * (x * z + y * w)],
            [2.0 * (x * y + z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - x * w)],
            [2.0 * (x * z - y * w), 2.0 * (y * z + x * w), 1.0 - 2.0 * (x * x + y * y)],
        ],
        dtype=np.float64,
    )


def _blink_closed_angle(scene: SceneBuilder) -> float:
    """Read the scene's calibrated Blink closed X-rotation angle so hit squints never over-rotate."""
    blink = next((c for c in scene.animations if c.name == "Blink"), None)
    if blink is not None:
        for ch in blink.channels:
            if ch.target_node == "eyelid_left" and ch.path == "rotation" and ch.values:
                r0 = _rest_r(scene, "eyelid_left")
                inv0 = _quat_conj(r0)
                best = 0.0
                for q in ch.values:
                    dq = quat_mul(inv0, q)
                    ang = 2.0 * math.atan2(float(dq[0]), max(1e-9, abs(float(dq[3]))))
                    if ang > best:
                        best = ang
                if best > 0.1:
                    return best
    return float(EYELID_CLOSED_ANGLE)


def _eyelid_channels(
    scene: SceneBuilder,
    times: Sequence[float],
    squints: Sequence[float],
    *,
    closed_angle: Optional[float] = None,
) -> List[AnimationChannel]:
    """Animate `eyelid_left` and `eyelid_right` squinting in shock during impact recoil."""
    ang_max = float(closed_angle if closed_angle is not None else _blink_closed_angle(scene))
    out: List[AnimationChannel] = []
    for lid_n in ("eyelid_left", "eyelid_right"):
        if lid_n not in scene.nodes or not scene.get_node(lid_n):
            continue
        r0 = _rest_r(scene, lid_n)
        qs = _align_quats([quat_mul(r0, quat_from_euler_xyz(rx=ang_max * float(sq))) for sq in squints])
        out.append(AnimationChannel(lid_n, "rotation", list(times), qs))
    return out


def add_worker_hit(scene: SceneBuilder) -> AnimationClip:
    """Authentic `aggh` 0.80 s (9-frame) unified `"root"` Y-hop knockback onto back + kip-up roll recovery."""
    _ensure_hit_root(scene)
    times = [0.00, 0.04, 0.10, 0.20, 0.32, 0.36, 0.40, 0.47, 0.53, 0.59, 0.65, 0.80]
    root_eulers = [
        (0.00, 0.0, 0.0),   # 0.00 rest wrap
        (-0.68, 0.0, 0.0),  # 0.04 impact Y-hop launch
        (-1.32, 0.0, 0.0),  # 0.10 airborne back-flip peak
        (-1.54, 0.0, 0.0),  # 0.20 flat thump onto back
        (-1.38, 0.0, 0.0),  # 0.32 coil for kip-up
        (-0.52, 0.0, 0.0),  # 0.36 kip-up mid-air snap
        (0.00, 0.0, 0.0),   # 0.40 planted crouch land
        (0.00, 0.0, 0.0),   # 0.47 forward roll
        (0.00, 0.0, 0.0),   # 0.53 deep forward bow
        (0.00, 0.0, 0.0),   # 0.59 rising upright
        (0.00, 0.0, 0.0),   # 0.65 upright settle
        (0.00, 0.0, 0.0),   # 0.80 exact rest wrap
    ]
    root_z_com = [0.00, -0.055, -0.115, -0.145, -0.125, -0.055, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00]
    min_air_y = [0.000, 0.068, 0.092, 0.004, 0.004, 0.032, 0.000, 0.000, 0.000, 0.000, 0.000, 0.000]

    bx, by, bz = _rest_t(scene, "upper_body")
    ub_d = [
        (0.0, 0.000, 0.000),
        (0.0, 0.000, 0.000),
        (0.0, 0.000, 0.000),
        (0.0, 0.000, 0.000),
        (0.0, 0.000, 0.000),
        (0.0, -0.008, +0.008),
        (0.0, -0.028, +0.016),
        (0.0, -0.018, +0.040),
        (0.0, -0.006, +0.048),
        (0.0, -0.014, +0.022),
        (0.0, 0.000, 0.000),
        (0.0, 0.000, 0.000),
    ]
    ub_rx = [0.00, 0.00, 0.00, 0.00, 0.00, +0.16, +0.36, +0.86, +1.08, +0.58, 0.00, 0.00]
    head_rx = [0.00, -0.18, -0.08, +0.08, +0.20, +0.22, +0.24, +0.24, +0.20, +0.10, 0.00, 0.00]
    gaster_rx = [0.00, -0.16, -0.20, -0.10, +0.08, +0.16, +0.18, +0.22, +0.26, +0.14, 0.00, 0.00]
    arm_rx = [0.00, -0.44, -0.22, +0.16, +0.30, +0.12, -0.34, -0.50, -0.54, -0.24, 0.00, 0.00]
    arm_rz = [0.00, +0.82, +0.98, +1.02, +0.78, +0.52, +0.48, +0.64, +0.70, +0.36, 0.00, 0.00]
    fore_rx = [0.00, -0.16, -0.12, -0.08, -0.14, -0.22, -0.22, -0.28, -0.30, -0.14, 0.00, 0.00]
    ant_rx = [0.00, -0.26, -0.38, -0.14, +0.04, +0.14, +0.18, +0.22, +0.24, +0.10, 0.00, 0.00]
    squints = [0.00, 0.45, 0.72, 0.90, 0.55, 0.18, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00]

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx + dx, by + dy, bz + dz) for dx, dy, dz in ub_d]),
        AnimationChannel("upper_body", "rotation", list(times), _quat_track(_rest_r(scene, "upper_body"), [(rx, 0.0, 0.0) for rx in ub_rx])),
        AnimationChannel("head_group", "rotation", list(times), _quat_track(_rest_r(scene, "head_group"), [(rx, 0.0, 0.0) for rx in head_rx])),
        AnimationChannel("gaster_group", "rotation", list(times), _quat_track(_rest_r(scene, "gaster_group"), [(rx, 0.0, 0.0) for rx in gaster_rx])),
    ]
    for side_tag, s in (("left", +1.0), ("right", -1.0)):
        arm_n, fore_n = f"arm_{side_tag}", f"forearm_{side_tag}"
        if arm_n in scene.nodes and scene.get_node(arm_n):
            channels.append(AnimationChannel(arm_n, "rotation", list(times), _quat_track(_rest_r(scene, arm_n), [(ax, 0.0, s * az) for ax, az in zip(arm_rx, arm_rz)])))
        if fore_n in scene.nodes and scene.get_node(fore_n):
            channels.append(AnimationChannel(fore_n, "rotation", list(times), _quat_track(_rest_r(scene, fore_n), [(fx, 0.0, s * 0.20 * az) for fx, az in zip(fore_rx, arm_rz)])))
    for node_n, s in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if node_n in scene.nodes and scene.get_node(node_n):
            channels.append(AnimationChannel(node_n, "rotation", list(times), _quat_track(_rest_r(scene, node_n), [(ax, 0.0, s * 0.10 * abs(urx)) for ax, urx in zip(ant_rx, ub_rx)])))
    channels.extend(_eyelid_channels(scene, times, squints))

    clip = scene.add_animation("Hit", channels, replace=True)
    sync_leg_flex_to_clip(scene, "Hit", knee_bow=1.05, splay=0.25, swivel=0.0)
    _solve_root_channels(scene, clip, times, root_eulers, root_z_com, min_air_y, com_y=0.42)
    add_shared_loco_clips(scene, "worker")
    add_hazard_clips(scene, "worker")
    add_gameplay_clips(scene, "worker")
    return clip


def add_combat_hit(scene: SceneBuilder) -> AnimationClip:
    """Authentic `acgh` 0.88 s (9-frame) unified `"root"` Y-hop stagger back + gut-punch reel."""
    _ensure_hit_root(scene)
    q_id: Quat = (0.0, 0.0, 0.0, 1.0)
    el_rel_l = np.asarray(_rest_t(scene, "forearm_left"), dtype=np.float64)
    el_rel_r = np.asarray(_rest_t(scene, "forearm_right"), dtype=np.float64)
    lf_v = np.vstack([np.asarray(p.positions, dtype=np.float64) for p in scene.get_node("forearm_left")])
    rf_v = np.vstack([np.asarray(p.positions, dtype=np.float64) for p in scene.get_node("forearm_right")])
    f_vec_l = lf_v[int(np.argmax(np.linalg.norm(lf_v, axis=1)))]
    f_vec_r = rf_v[int(np.argmax(np.linalg.norm(rf_v, axis=1)))]

    r_ub0 = _rest_r(scene, "upper_body")

    def _aim_pair_world(ub_rx: float, u_world_l: Vec3, f_world_l: Vec3) -> Tuple[Quat, Quat, Quat, Quat]:
        r_ub_inv = _quat_rot_mat(quat_mul(r_ub0, quat_from_euler_xyz(rx=ub_rx))).T
        u_l = r_ub_inv @ np.asarray(u_world_l, dtype=np.float64)
        f_l = r_ub_inv @ np.asarray(f_world_l, dtype=np.float64)
        q_sh_l = _shortest_arc_quat(el_rel_l, u_l)
        q_el_l = _shortest_arc_quat(f_vec_l, _quat_rot_mat(q_sh_l).T @ f_l)
        u_r = r_ub_inv @ np.array([-u_world_l[0], u_world_l[1], u_world_l[2]], dtype=np.float64)
        f_r = r_ub_inv @ np.array([-f_world_l[0], f_world_l[1], f_world_l[2]], dtype=np.float64)
        q_sh_r = _shortest_arc_quat(el_rel_r, u_r)
        q_el_r = _shortest_arc_quat(f_vec_r, _quat_rot_mat(q_sh_r).T @ f_r)
        return q_sh_l, q_el_l, q_sh_r, q_el_r

    arms_f0 = _aim_pair_world(-0.18, (+0.78, -0.52, +0.34), (+0.18, -0.78, +0.60))
    arms_f1 = _aim_pair_world(-0.22, (+0.82, -0.46, +0.34), (+0.24, -0.76, +0.60))
    arms_f2 = _aim_pair_world(+0.30, (+0.72, -0.60, +0.35), (+0.10, -0.76, +0.64))
    arms_f3 = _aim_pair_world(+0.80, (+0.74, -0.58, +0.34), (+0.14, -0.72, +0.68))
    arms_f4 = _aim_pair_world(+1.16, (+0.78, -0.54, +0.32), (+0.18, -0.64, +0.74))
    arms_f5 = _aim_pair_world(+1.28, (+0.80, -0.52, +0.30), (+0.20, -0.60, +0.77))
    arms_f6 = _aim_pair_world(+1.20, (+0.78, -0.54, +0.32), (+0.18, -0.64, +0.74))
    arms_f7 = _aim_pair_world(+0.62, (+0.70, -0.64, +0.32), (+0.04, -0.76, +0.65))
    arms_rest = (q_id, q_id, q_id, q_id)

    # (t, root_rx, root_z, air_y, dy, dz, ub_rx, head_rx, gaster_rx, squint, arms_tuple)
    rows = [
        (0.00, 0.00, 0.000, 0.000, +0.000, +0.000, 0.00, 0.00, 0.00, 0.00, arms_rest),  # rest wrap
        (0.04, -0.30, -0.048, 0.056, +0.004, -0.010, -0.14, -0.14, -0.12, 0.70, arms_f0),  # Y-hop impact back
        (0.10, -0.40, -0.088, 0.072, +0.006, -0.012, -0.18, -0.18, -0.16, 0.80, arms_f1),  # peak stagger back
        (0.20, -0.10, -0.045, 0.016, -0.006, +0.012, +0.30, +0.08, +0.10, 0.40, arms_f2),  # thump land & snap forward
        (0.30, 0.00, 0.000, 0.000, +0.014, +0.028, +0.80, +0.16, +0.20, 0.25, arms_f3),  # doubling over
        (0.40, 0.00, 0.000, 0.000, +0.034, +0.042, +1.16, +0.18, +0.26, 0.30, arms_f4),  # deep gut-punch reel
        (0.48, 0.00, 0.000, 0.000, +0.042, +0.046, +1.28, +0.18, +0.28, 0.35, arms_f5),  # peak hunched over knees
        (0.58, 0.00, 0.000, 0.000, +0.038, +0.042, +1.20, +0.16, +0.26, 0.25, arms_f6),  # holding hunch
        (0.70, 0.00, 0.000, 0.000, +0.008, +0.022, +0.62, +0.06, +0.14, 0.10, arms_f7),  # heaving upright
        (0.82, 0.00, 0.000, 0.000, +0.000, +0.000, 0.00, 0.00, 0.00, 0.00, arms_rest),  # solidly upright
        (0.88, 0.00, 0.000, 0.000, +0.000, +0.000, 0.00, 0.00, 0.00, 0.00, arms_rest),  # exact rest wrap
    ]
    times = [round(r[0], 4) for r in rows]
    bx, by, bz = _rest_t(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx, by + r[4], bz + r[5]) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats([quat_mul(r_ub0, quat_from_euler_xyz(rx=r[6])) for r in rows])),
        AnimationChannel("head_group", "rotation", list(times), _align_quats([quat_mul(r_hd0, quat_from_euler_xyz(rx=r[7])) for r in rows])),
        AnimationChannel("gaster_group", "rotation", list(times), _align_quats([quat_from_euler_xyz(rx=r[8]) for r in rows])),
        AnimationChannel("arm_left", "rotation", list(times), _align_quats([r[10][0] for r in rows])),
        AnimationChannel("forearm_left", "rotation", list(times), _align_quats([r[10][1] for r in rows])),
        AnimationChannel("arm_right", "rotation", list(times), _align_quats([r[10][2] for r in rows])),
        AnimationChannel("forearm_right", "rotation", list(times), _align_quats([r[10][3] for r in rows])),
    ]
    channels.extend(_eyelid_channels(scene, times, [r[9] for r in rows]))

    clip = scene.add_animation("Hit", channels, replace=True)
    sync_leg_flex_to_clip(scene, "Hit", swivel=0.0)
    _solve_root_channels(
        scene,
        clip,
        times,
        [(r[1], 0.0, 0.0) for r in rows],
        [r[2] for r in rows],
        [r[3] for r in rows],
        com_y=0.40,
    )
    add_shared_loco_clips(scene, "combat")
    add_hazard_clips(scene, "combat")
    add_gameplay_clips(scene, "combat")
    return clip


def add_fire_hit(scene: SceneBuilder, *, hold_magnifying_glass: bool = False) -> AnimationClip:
    """Authentic `afgh` 1.00 s (10-frame) unified `"root"` Y-hop recoil + helmet-heavy forward whiplash."""
    _ensure_hit_root(scene)
    # (t, root_rx, root_z, air_y, dy, dz, ub_rx, ub_rz, head_rx, gaster_rx, arm_ry, arm_rz, arm_rx, fore_rx, squint)
    rows = [
        (0.00, 0.00, 0.000, 0.000, +0.000, +0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),  # rest wrap
        (0.04, -0.38, -0.052, 0.062, +0.012, -0.008, -0.16, -0.06, -0.10, -0.12, +0.16, +0.66, -0.22, -0.18, 0.72),  # Y-hop jolt back
        (0.10, -0.52, -0.098, 0.082, +0.008, -0.006, -0.12, -0.14, -0.06, -0.08, +0.24, +0.68, -0.20, -0.18, 0.60),  # peak recoil hop
        (0.20, -0.12, -0.052, 0.020, +0.002, +0.018, +0.40, -0.22, +0.08, +0.12, +0.42, +0.76, -0.38, -0.28, 0.30),  # land & tip forward
        (0.30, 0.00, 0.000, 0.000, -0.002, +0.032, +0.76, -0.26, +0.14, +0.20, +0.58, +0.84, -0.52, -0.36, 0.20),  # stumbling forward
        (0.40, 0.00, 0.000, 0.000, +0.008, +0.042, +1.08, -0.24, +0.18, +0.26, +0.68, +0.90, -0.62, -0.44, 0.25),  # deep helmet stumble
        (0.50, 0.00, 0.000, 0.000, +0.018, +0.048, +1.28, -0.20, +0.18, +0.28, +0.74, +0.92, -0.66, -0.48, 0.30),  # crown over face
        (0.60, 0.00, 0.000, 0.000, +0.022, +0.050, +1.34, -0.14, +0.18, +0.30, +0.74, +0.94, -0.68, -0.50, 0.25),  # peak whiplash
        (0.70, 0.00, 0.000, 0.000, +0.002, +0.028, +0.86, -0.08, +0.08, +0.16, +0.44, +0.56, -0.38, -0.28, 0.10),  # heaving upright
        (0.80, 0.00, 0.000, 0.000, -0.006, +0.010, +0.34, -0.03, +0.02, +0.06, +0.18, +0.24, -0.16, -0.12, 0.00),  # nearly upright
        (0.90, 0.00, 0.000, 0.000, +0.000, +0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),  # proud recovery
        (1.00, 0.00, 0.000, 0.000, +0.000, +0.000, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0.00),  # exact rest wrap
    ]
    times = [round(r[0], 4) for r in rows]
    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx, by + r[4], bz + r[5]) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats([quat_mul(r_ub0, quat_from_euler_xyz(rx=r[6], rz=r[7])) for r in rows])),
        AnimationChannel("head_group", "rotation", list(times), _align_quats([quat_mul(r_hd0, quat_from_euler_xyz(rx=r[8])) for r in rows])),
    ]
    if "gaster_group" in scene.nodes:
        r_gs0 = _rest_r(scene, "gaster_group")
        channels.append(AnimationChannel("gaster_group", "rotation", list(times), _align_quats([quat_mul(r_gs0, quat_from_euler_xyz(rx=r[9])) for r in rows])))
    for side_tag, sign, scale in (("left", +1.0, 1.0), ("right", -1.0, 0.55 if hold_magnifying_glass else 1.0)):
        arm_n, fore_n = f"arm_{side_tag}", f"forearm_{side_tag}"
        if arm_n in scene.nodes and scene.get_node(arm_n):
            r0_a = _rest_r(scene, arm_n)
            channels.append(
                AnimationChannel(
                    arm_n,
                    "rotation",
                    list(times),
                    _align_quats([
                        quat_mul(r0_a, quat_from_euler_xyz(rx=scale * r[12], ry=sign * scale * r[10], rz=sign * scale * r[11]))
                        for r in rows
                    ]),
                )
            )
        if fore_n in scene.nodes and scene.get_node(fore_n):
            r0_f = _rest_r(scene, fore_n)
            channels.append(
                AnimationChannel(
                    fore_n,
                    "rotation",
                    list(times),
                    _align_quats([quat_mul(r0_f, quat_from_euler_xyz(rx=scale * r[13])) for r in rows]),
                )
            )
    channels.extend(_eyelid_channels(scene, times, [r[14] for r in rows]))

    clip = scene.add_animation("Hit", channels, replace=True)
    sync_leg_flex_to_clip(scene, "Hit", swivel=0.0)
    _solve_root_channels(
        scene,
        clip,
        times,
        [(r[1], 0.0, 0.0) for r in rows],
        [r[2] for r in rows],
        [r[3] for r in rows],
        com_y=0.44,
    )
    add_shared_loco_clips(scene, "fire")
    add_hazard_clips(scene, "fire")
    return clip


__all__ = ["add_combat_hit", "add_fire_hit", "add_worker_hit"]
