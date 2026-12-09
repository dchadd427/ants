"""Authentic 1998 class-specific ability animations for Thief and Bomber.

Split into a dedicated module to keep `ant_thief.py` and `ant_bomber.py` well under
per-file line limits while staying pure-stdlib safe on import (CI without numpy).

Exact 1998 CHD ability animations (`docs/chd_table4_animations.json`):
- Thief  `"Steal"`      (`atcr501`, 33 frames, 3.51 s):
    sly lookout -> crouch & yank bottlecap open -> explosive backward fly-back arc ->
    snappy spring-up & fast headfirst torpedo dive into hole -> underground -> quick pop-out hop
- Bomber `"PlantBomb"`  (`absb`, 17 frames, 1.36 s):
    reach behind shoulder -> pull cup-bomb forward & inspect -> crouch & plant on ground -> hop upright
- Bomber `"DefuseBomb"` (`abdb`, 12 frames, 1.10 s):
    peer cautiously at ground bomb -> crouch & pinch/snuff fuse (squinting eyes) -> puff recoil -> brow wipe
"""
from __future__ import annotations

import math
from typing import Dict, List, Sequence, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from .base_ant import sync_leg_flex_to_clip
        from .gameplay_clips import _solve_root_channels_general, add_gameplay_clips
        from .leg_rig import _quat_conj, _quat_rotate, leg_rig_info
        from .mesh_core import (
            AnimationChannel,
            AnimationClip,
            MeshPart,
            SceneBuilder,
            curved_tube,
            cylinder,
            ellipsoid,
            get_lod,
            quat_from_axis_angle,
            quat_from_euler_xyz,
            quat_mul,
            rounded_box,
            sphere,
            torus_arc,
        )
    except ImportError:
        from base_ant import sync_leg_flex_to_clip  # type: ignore
        from gameplay_clips import _solve_root_channels_general, add_gameplay_clips  # type: ignore
        from leg_rig import _quat_conj, _quat_rotate, leg_rig_info  # type: ignore
        from mesh_core import (  # type: ignore
            AnimationChannel,
            AnimationClip,
            MeshPart,
            SceneBuilder,
            curved_tube,
            cylinder,
            ellipsoid,
            get_lod,
            quat_from_axis_angle,
            quat_from_euler_xyz,
            quat_mul,
            rounded_box,
            sphere,
            torus_arc,
        )

Vec3 = Tuple[float, float, float]
Quat = Tuple[float, float, float, float]
_TINY: Vec3 = (1e-4, 1e-4, 1e-4)
_ONE: Vec3 = (1.0, 1.0, 1.0)


def ensure_ability_root(scene: SceneBuilder) -> str:
    """Ensure an identity `"root"` node wraps all top-level nodes without altering rest pose."""
    if "root" not in scene.nodes:
        top_nodes = [n for n in list(scene.nodes.keys()) if scene.get_node_parent(n) is None]
        scene.nodes["root"] = []
        scene.set_node_transform(
            "root",
            translation=(0.0, 0.0, 0.0),
            rotation=(0.0, 0.0, 0.0, 1.0),
            scale=(1.0, 1.0, 1.0),
        )
        for n in top_nodes:
            scene.set_node_parent(n, "root")
    return "root"


def rest_t(scene: SceneBuilder, node: str) -> Vec3:
    xf = scene.get_node_transform(node)
    return xf.translation if xf is not None else (0.0, 0.0, 0.0)


def rest_r(scene: SceneBuilder, node: str) -> Quat:
    xf = scene.get_node_transform(node)
    return xf.rotation if xf is not None else (0.0, 0.0, 0.0, 1.0)


def quat_track(r0: Quat, deltas: Sequence[Vec3], *, close_loop: bool = True) -> List[Quat]:
    """Build a hemisphere-continuous quaternion list from Euler `(rx, ry, rz)` deltas."""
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


def _add_thief_loot_prop(scene: SceneBuilder) -> Tuple[str, Vec3]:
    """Add a gleaming golden food-loot sack/crumb hidden inside thorax (`scale=1e-4`) at rest."""
    node = "thief_loot_crumb"
    lod = get_lod()
    if lod == "lod1":
        parts = [rounded_box(0.14, 0.11, 0.13, bevel=0.0, name="loot_crumb_main", material="gear_gold")]
    elif lod == "lod0":
        parts = [
            ellipsoid(0.088, 0.072, 0.078, u_segs=10, v_segs=8, name="loot_crumb_main", material="gear_gold"),
            ellipsoid(0.056, 0.048, 0.052, u_segs=8, v_segs=6, name="loot_crumb_lobe_a", material="gear_gold").translate(+0.042, +0.020, +0.016),
            sphere(0.028, u_segs=8, v_segs=6, name="loot_crumb_gleam", material="gear_gold_metal").translate(+0.014, +0.042, +0.030),
        ]
    else:
        parts = [
            ellipsoid(0.078, 0.062, 0.070, u_segs=14, v_segs=10, name="loot_crumb_main", material="gear_gold"),
            ellipsoid(0.050, 0.042, 0.046, u_segs=12, v_segs=8, name="loot_crumb_lobe_a", material="gear_gold").translate(+0.038, +0.018, +0.014),
            ellipsoid(0.044, 0.038, 0.042, u_segs=12, v_segs=8, name="loot_crumb_lobe_b", material="gear_gold").translate(-0.036, -0.014, +0.020),
            sphere(0.022, u_segs=10, v_segs=8, name="loot_crumb_gleam", material="gear_gold_metal").translate(+0.014, +0.038, +0.028),
        ]
    for p in parts:
        scene.add(node, p)
    # Parent to upper_body at (0, 0, 0) inside the opaque thorax so rest/Idle/Attack/Hit bounds change by 0.000 mm!
    scene.set_node_parent(node, "upper_body")
    origin: Vec3 = (0.0, 0.0, 0.0)
    scene.set_node_transform(node, translation=origin, scale=_TINY)
    return node, origin


def _add_thief_steal(scene: SceneBuilder) -> AnimationClip:
    """Attach Thief's authentic 1998 3.51 s (`atcr501`, 33f) fly-back & fast headfirst dive `"Steal"` clip.

    Faithfully matches every 1998 `atcr501` frame & audio cue (`steala`/`stealb`/`stealc`) and the
    3D anthill bottlecap `Raid` hinge timeline (`items_anthills.py`):
    - 0.00..0.80 s (f00-f06): sneaky lookout glances left/right beside the bottlecap
    - 0.80..1.78 s (f07-f18): two big crouch-and-yank tugs prying the bottlecap loose
    - 1.78..2.30 s (f19-f23, steala): cap pops open -> explosive airborne FLY-BACK & crouched skid landing
    - 2.30..2.78 s (f24-f28, stealb): instant spring-up -> FAST headfirst Superman torpedo dive down the hole!
    - 2.78..3.22 s (f29): tucked underground rummaging inside enemy anthill (smoothly rolls upright)
    - 3.22..3.51 s (f30-f32, stealc): snappy pop-out hop onto surface just before cap slams shut
    """
    ensure_ability_root(scene)
    loot_node, _ = _add_thief_loot_prop(scene)

    times = [
        0.00, 0.24, 0.50, 0.76,   # 0..3:  sneaky lookout left/right
        0.98, 1.22, 1.44, 1.66,   # 4..7:  pry #1, yank #1, re-grip, straining yank #2 (cap breaks loose at 1.62s!)
        1.78, 1.94, 2.08, 2.22,   # 8..11: CAP POPS OPEN -> explosive airborne FLY-BACK -> crouched skid landing!
        2.38, 2.50, 2.62, 2.72,   # 12..15: instant spring-up -> FAST headfirst Superman torpedo dive straight into pit!
        2.80, 2.98, 3.16,         # 16..18: feet vanish straight down -> underground tuck-roll turning upright
        3.29, 3.40, 3.51,         # 19..21: snappy pop-out hop -> agile landing -> clean rest closure
    ]
    bx, by, bz = rest_t(scene, "upper_body")
    two_pi = 2.0 * math.pi

    # Root COM pitch/roll/yaw (rx < 0 = iconic backward fly-back recoil; rx > 0 = fast headfirst torpedo dive -> 2*pi rest).
    root_eulers: List[Vec3] = [
        (0.00,  0.00,  0.00),      # 0:  0.00 rest
        (0.00,  0.00,  0.00),      # 1:  0.24 lookout left
        (0.00,  0.00,  0.00),      # 2:  0.50 lookout right
        (0.00,  0.00,  0.00),      # 3:  0.76 crouch ready
        (+0.16, 0.00,  0.00),      # 4:  0.98 lean forward gripping cap rim
        (-0.22, 0.00,  0.00),      # 5:  1.22 yank #1 backward!
        (+0.20, 0.00,  0.00),      # 6:  1.44 re-grip low under cap lip
        (-0.34, 0.00,  0.00),      # 7:  1.66 straining yank #2 (heels braced as cap snaps!)
        (-0.68, 0.04, -0.06),      # 8:  1.78 BLASTED UP & BACK off popping cap!
        (-0.96, 0.05, +0.06),      # 9:  1.94 midair fly-back apex (startled face & yellow bandana readable!)
        (-0.64, 0.02, -0.04),      # 10: 2.08 arcing down backward
        (-0.14, 0.00,  0.00),      # 11: 2.22 lands crouched far back from hole!
        (+0.34, 0.00,  0.00),      # 12: 2.38 coiled spring-up lunge forward!
        (+1.48, 0.00,  0.00),      # 13: 2.50 FAST horizontal headfirst Superman torpedo!
        (+2.38, 0.00,  0.00),      # 14: 2.62 steep headfirst dive straight into pit center!
        (+2.86, 0.00,  0.00),      # 15: 2.72 near-vertical plunge (torso inside pit, kicking legs up!)
        (+3.02, 0.00,  0.00),      # 16: 2.80 vertical plunge (foot tips vanishing straight down pit!)
        (+4.10, 0.00,  0.00),      # 17: 2.98 underground tuck-roll
        (+5.55, 0.00,  0.00),      # 18: 3.16 underground turning upright
        (two_pi - 0.24, 0.0, 0.0), # 19: 3.29 bursts up & out of hole!
        (two_pi + 0.08, 0.0, 0.0), # 20: 3.40 agile landing outside closing cap
        (two_pi, 0.00, 0.00),      # 21: 3.51 exact rest closure (0 mod 2*pi)
    ]
    # Standalone viewer Z arc (stripped in live game by strip_root_xz so units_3d.cpp drives exact hill coords).
    root_z_com: List[float] = [
        0.00, 0.00, 0.00, 0.02,
        +0.06, -0.06, +0.08, -0.10,
        -0.24, -0.40, -0.46, -0.48,
        -0.38, -0.08, +0.14, +0.20,
        +0.20, +0.20, +0.14,
        +0.06, +0.02, 0.00,
    ]
    min_air_y: List[float] = [
        0.000, 0.000, 0.000, 0.000,
        0.000, 0.000, 0.000, 0.000,
        0.280, 0.420, 0.160, 0.000,
        0.060, 0.280, 0.060, 0.000,
        0.000, 0.000, 0.000,
        0.180, 0.015, 0.000,
    ]

    ub_d: List[Vec3] = [
        (0.000,  0.000,  0.000),  # 0
        (0.000, -0.024, +0.010),  # 1 lookout left
        (0.000, -0.026, +0.012),  # 2 lookout right
        (0.000, -0.038, +0.018),  # 3 crouch ready
        (0.000, -0.056, +0.032),  # 4 reach low for cap
        (0.000, -0.016, -0.018),  # 5 yank #1
        (0.000, -0.060, +0.036),  # 6 re-grip low
        (0.000, -0.012, -0.024),  # 7 straining yank #2
        (0.000, +0.010, -0.010),  # 8 blasted up & back
        (0.000, +0.012, -0.012),  # 9 fly-back apex
        (0.000, -0.010,  0.000),  # 10 arcing down
        (0.000, -0.054, +0.024),  # 11 crouched skid landing!
        (0.000, -0.026, +0.026),  # 12 spring-up coil!
        (0.000, +0.012, +0.020),  # 13 stretched Superman torpedo!
        (0.000, +0.014, +0.022),  # 14 steep headfirst dive!
        (0.000, +0.010, +0.018),  # 15 near-vertical plunge!
        (0.000, +0.008, +0.014),  # 16 vertical plunge!
        (0.000, -0.018,  0.000),  # 17 underground tuck
        (0.000, -0.014,  0.000),  # 18 underground turn
        (0.000, +0.014, -0.006),  # 19 pop-out hop!
        (0.000, -0.012, +0.006),  # 20 agile landing
        (0.000,  0.000,  0.000),  # 21 exact rest
    ]
    ub_eulers: List[Vec3] = [
        ( 0.00,  0.00,  0.00),    # 0
        (+0.24, +0.30, -0.10),    # 1 lookout left
        (+0.26, -0.34, +0.10),    # 2 lookout right
        (+0.44,  0.00,  0.00),    # 3 crouch ready
        (+0.62, +0.08, -0.04),    # 4 grip cap rim
        (-0.18, -0.06, +0.04),    # 5 yank #1 back
        (+0.68, -0.08, +0.04),    # 6 re-grip low
        (-0.24, +0.06, -0.04),    # 7 straining yank #2
        (-0.18, +0.08, -0.08),    # 8 fly-back launch
        (-0.22, -0.08, +0.08),    # 9 fly-back apex arch
        (+0.06,  0.00,  0.00),    # 10 bracing for landing
        (+0.50,  0.00,  0.00),    # 11 deep crouched landing
        (+0.30,  0.00,  0.00),    # 12 launching forward
        (-0.14,  0.00,  0.00),    # 13 arched streamlined Superman torpedo!
        (-0.12,  0.00,  0.00),    # 14 streamlined headfirst dive!
        (-0.08,  0.00,  0.00),    # 15 near-vertical plunge
        (-0.06,  0.00,  0.00),    # 16 vertical plunge
        (+0.24,  0.00,  0.00),    # 17 underground tuck
        (+0.18,  0.00,  0.00),    # 18 underground ready
        (-0.16, +0.12, -0.06),    # 19 triumphant pop-out
        (+0.10, -0.06,  0.00),    # 20 settle
        ( 0.00,  0.00,  0.00),    # 21 exact rest
    ]
    head_eulers: List[Vec3] = [
        ( 0.00,  0.00,  0.00),    # 0
        (-0.10, +0.82, -0.14),    # 1 sharp lookout left
        (-0.10, -0.84, +0.14),    # 2 sharp lookout right
        (+0.12,  0.00,  0.00),    # 3 locked on bottlecap
        (+0.16, -0.10, +0.04),    # 4 peering at cap lip
        (-0.22,  0.00,  0.00),    # 5 gritting teeth yanking #1
        (+0.18, +0.10, -0.04),    # 6 re-grip
        (-0.28,  0.00,  0.00),    # 7 straining yank #2!
        (+0.18, +0.12, -0.10),    # 8 startled wide-eyed glancing back at popping cap!
        (+0.24, -0.12, +0.10),    # 9 midair surprise (face tilted toward hole/camera!)
        (+0.28,  0.00,  0.00),    # 10 spotting landing
        (-0.32,  0.00,  0.00),    # 11 crouched eyes locked on open hole!
        (-0.36,  0.00,  0.00),    # 12 eyes locked on hole at takeoff
        (-0.42,  0.00,  0.00),    # 13 looking straight into hole during torpedo dive!
        (-0.26,  0.00,  0.00),    # 14 aiming nose-first down pit
        (+0.06,  0.00,  0.00),    # 15 plunging straight nose-first down pit
        (+0.10,  0.00,  0.00),    # 16 vertical plunge
        (+0.20,  0.00,  0.00),    # 17 tucked
        (+0.10,  0.00,  0.00),    # 18 ready
        (-0.20, +0.18, -0.08),    # 19 smug grin popping out!
        (-0.04,  0.00,  0.00),    # 20 land
        ( 0.00,  0.00,  0.00),    # 21 rest
    ]
    gaster_rx = [
        0.00, -0.14, -0.16, -0.24,
        -0.34, +0.14, -0.38, +0.18,
        +0.26, +0.32, +0.16, -0.28,
        -0.16, +0.28, +0.34, +0.36,
        +0.34, -0.22, -0.16,
        +0.18, -0.06, 0.00,
    ]

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx + dx, by + dy, bz + dz) for dx, dy, dz in ub_d]),
        AnimationChannel("upper_body", "rotation", list(times), quat_track(rest_r(scene, "upper_body"), ub_eulers)),
        AnimationChannel("head_group", "rotation", list(times), quat_track(rest_r(scene, "head_group"), head_eulers)),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(
            AnimationChannel(
                "gaster_group",
                "rotation",
                list(times),
                quat_track(rest_r(scene, "gaster_group"), [(rx, 0.0, 0.0) for rx in gaster_rx]),
            )
        )

    # Arms: pry/yank cap -> flung wide flailing in fly-back -> streamlined straight forward in Superman headfirst dive!
    for side, tag in ((+1.0, "left"), (-1.0, "right")):
        arm_n = f"arm_{tag}"
        fore_n = f"forearm_{tag}"
        if arm_n in scene.nodes:
            a_del = [
                ( 0.00,  0.00,  0.00),                 # 0 rest
                (-0.14, +side * 0.14, +side * 0.16),   # 1 lookout left
                (-0.14, -side * 0.14, +side * 0.18),   # 2 lookout right
                (-0.22, +side * 0.16, +side * 0.12),   # 3 crouch ready
                (-0.28, -side * 0.24, -side * 0.10),   # 4 reach forward gripping cap
                (-0.46, -side * 0.28, +side * 0.14),   # 5 yank #1 pulling toward chest!
                (-0.30, -side * 0.26, -side * 0.12),   # 6 re-grip low
                (-0.56, -side * 0.30, +side * 0.18),   # 7 straining yank #2!
                (-0.92, +side * 0.36, +side * 0.68),   # 8 FLUNG WIDE in air during fly-back!
                (-1.06, +side * 0.42, +side * 0.82),   # 9 arms flailing high at fly-back apex!
                (-0.58, +side * 0.22, +side * 0.52),   # 10 catching balance descending
                (-0.18, +side * 0.14, +side * 0.28),   # 11 braced in crouched landing
                (+0.44, +side * 0.18, +side * 0.24),   # 12 arms swept back coiling for dive launch!
                (-1.38, -side * 0.28, -side * 0.18),   # 13 SUPERMAN ARMS STREAMLINED STRAIGHT PAST HEAD!
                (-1.46, -side * 0.30, -side * 0.20),   # 14 streamlined headfirst dive!
                (-1.44, -side * 0.28, -side * 0.18),   # 15 near-vertical plunge!
                (-1.40, -side * 0.26, -side * 0.16),   # 16 vertical plunge!
                (-0.36, -side * 0.18, +side * 0.08),   # 17 tucked underground
                (-0.28, -side * 0.14, +side * 0.08),   # 18 ready to burst up
                (-0.72, +side * 0.24, +side * 0.46),   # 19 triumphant pop-out hop!
                (-0.14, +side * 0.08, +side * 0.12),   # 20 land
                ( 0.00,  0.00,  0.00),                 # 21 rest
            ]
            channels.append(AnimationChannel(arm_n, "rotation", list(times), quat_track(rest_r(scene, arm_n), a_del)))
        if fore_n in scene.nodes:
            f_del = [
                ( 0.00,  0.00, 0.00),                  # 0
                (-0.10, -side * 0.08, 0.00),           # 1
                (-0.10, +side * 0.08, 0.00),           # 2
                (-0.16, -side * 0.10, 0.00),           # 3
                (+0.18, -side * 0.18, 0.00),           # 4 grip rim
                (-0.44, -side * 0.22, 0.00),           # 5 pull hard #1
                (+0.22, -side * 0.20, 0.00),           # 6 re-grip
                (-0.52, -side * 0.24, 0.00),           # 7 pull hard #2
                (-0.28, +side * 0.18, 0.00),           # 8 flailing in fly-back
                (-0.22, +side * 0.24, 0.00),           # 9 flailing apex
                (-0.16, +side * 0.12, 0.00),           # 10 descending
                (-0.12,  0.00, 0.00),                  # 11 crouched land
                (+0.20,  0.00, 0.00),                  # 12 launch coil
                (-0.18, -side * 0.12, 0.00),           # 13 straight Superman extension!
                (-0.14, -side * 0.12, 0.00),           # 14 straight dive!
                (-0.12, -side * 0.10, 0.00),           # 15 straight plunge!
                (-0.10, -side * 0.08, 0.00),           # 16 vertical plunge!
                (-0.30,  0.00, 0.00),                  # 17 tucked
                (-0.24,  0.00, 0.00),                  # 18 ready
                (-0.32, +side * 0.12, 0.00),           # 19 pop-out!
                (-0.08,  0.00, 0.00),                  # 20 land
                ( 0.00,  0.00, 0.00),                  # 21 rest
            ]
            channels.append(AnimationChannel(fore_n, "rotation", list(times), quat_track(rest_r(scene, fore_n), f_del)))

    # Hip-locked expressive legs: planted during lookout/pry -> frantic air-kicks in fly-back ->
    # streamlined trailing behind in Superman headfirst dive & vertical kicking plunge!
    rig_by_name = {item[0]: item for item in leg_rig_info(scene)}
    leg_tracks: Dict[str, List[Vec3]] = {
        "leg_mid_left": [
            (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
            (0.00, 0.0, 0.0), (-0.12, 0.0, 0.0), (0.00, 0.0, 0.0), (-0.18, 0.0, 0.0),
            (-0.56, 0.0, +0.26), (-0.34, 0.0, +0.34), (-0.42, 0.0, +0.18), (-0.16, 0.0, +0.10),
            (+0.28, 0.0, +0.06), (+0.68, 0.0, +0.06), (+0.78, 0.0, +0.04), (+0.52, 0.0, +0.08),
            (+0.86, 0.0, +0.04), (-0.24, 0.0, 0.0), (-0.14, 0.0, 0.0),
            (+0.32, 0.0, +0.14), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
        ],
        "leg_mid_right": [
            (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
            (0.00, 0.0, 0.0), (-0.12, 0.0, 0.0), (0.00, 0.0, 0.0), (-0.18, 0.0, 0.0),
            (-0.30, 0.0, -0.26), (-0.64, 0.0, -0.34), (-0.28, 0.0, -0.18), (-0.16, 0.0, -0.10),
            (+0.28, 0.0, -0.06), (+0.74, 0.0, -0.06), (+0.68, 0.0, -0.04), (+0.86, 0.0, -0.08),
            (+0.56, 0.0, -0.04), (-0.24, 0.0, 0.0), (-0.14, 0.0, 0.0),
            (+0.26, 0.0, -0.14), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
        ],
        "leg_rear_left": [
            (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
            (0.00, 0.0, 0.0), (+0.10, 0.0, 0.0), (0.00, 0.0, 0.0), (+0.16, 0.0, 0.0),
            (-0.22, 0.0, +0.28), (-0.54, 0.0, +0.32), (-0.26, 0.0, +0.16), (-0.12, 0.0, +0.08),
            (+0.38, 0.0, +0.06), (+0.80, 0.0, +0.04), (+0.88, 0.0, +0.04), (+0.92, 0.0, +0.06),
            (+0.72, 0.0, +0.04), (-0.22, 0.0, 0.0), (-0.12, 0.0, 0.0),
            (+0.36, 0.0, +0.12), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
        ],
        "leg_rear_right": [
            (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
            (0.00, 0.0, 0.0), (+0.10, 0.0, 0.0), (0.00, 0.0, 0.0), (+0.16, 0.0, 0.0),
            (-0.52, 0.0, -0.28), (-0.28, 0.0, -0.32), (-0.40, 0.0, -0.16), (-0.12, 0.0, -0.08),
            (+0.38, 0.0, -0.06), (+0.74, 0.0, -0.04), (+0.92, 0.0, -0.04), (+0.64, 0.0, -0.06),
            (+0.94, 0.0, -0.04), (-0.22, 0.0, 0.0), (-0.12, 0.0, 0.0),
            (+0.40, 0.0, -0.12), (0.00, 0.0, 0.0), (0.00, 0.0, 0.0),
        ],
    }
    for ln, deltas in leg_tracks.items():
        if ln in scene.nodes and scene.get_node(ln):
            r0 = rest_r(scene, ln)
            t0 = np.asarray(rest_t(scene, ln), dtype=np.float64)
            xf_l = scene.get_node_transform(ln)
            s0 = np.asarray(xf_l.scale if xf_l is not None else (1.0, 1.0, 1.0), dtype=np.float64)
            q_list = quat_track(r0, deltas)
            channels.append(AnimationChannel(ln, "rotation", list(times), q_list))
            rig_entry = rig_by_name.get(ln)
            if rig_entry is not None:
                hip_w = rig_entry[2]
                hip_loc = _quat_rotate(_quat_conj(r0), hip_w - t0) / np.where(np.abs(s0) > 1e-8, s0, 1.0)
                t_list = [tuple(float(c) for c in (hip_w - _quat_rotate(q, hip_loc * s0))) for q in q_list]
                t_list[-1] = t_list[0]
                channels.append(AnimationChannel(ln, "translation", list(times), t_list))

    # Lively bandana tail streaming & antenna whip tracking glances, fly-back air rush, and headfirst dive!
    for node_n, amp in (("bandana_tails", 1.0), ("bandana_tail_lower", 1.25)):
        if node_n in scene.nodes:
            b_del = []
            for idx_k, (_, hy, _) in enumerate(head_eulers):
                air_rx = +0.55 * amp if idx_k in (8, 9, 10) else (-0.42 * amp if idx_k in (13, 14, 15, 16) else 0.0)
                b_del.append((air_rx, -0.35 * amp * hy, +0.25 * amp * hy))
            channels.append(AnimationChannel(node_n, "rotation", list(times), quat_track(rest_r(scene, node_n), b_del)))
    for node_n, side in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if node_n in scene.nodes and scene.get_node(node_n):
            ant_del = [
                (-0.24 * urx, 0.0, side * 0.14 * hy)
                for (urx, _, _), (_, hy, _) in zip(ub_eulers, head_eulers)
            ]
            channels.append(AnimationChannel(node_n, "rotation", list(times), quat_track(rest_r(scene, node_n), ant_del)))

    # Keep hidden golden food-loot crumb strictly hidden at rest & during fly-back/dive; brief flash on pop-out!
    loot_pos: List[Vec3] = [(0.0, 0.0, 0.0)] * len(times)
    loot_sc: List[Vec3] = [_TINY] * len(times)
    loot_pos[19] = (0.0, +0.225, +0.210)
    loot_sc[19] = (1.18, 1.18, 1.18)
    loot_pos[20] = (0.0, +0.055, +0.145)
    loot_sc[20] = (0.55, 0.55, 0.55)
    channels.append(AnimationChannel(loot_node, "translation", list(times), loot_pos))
    channels.append(AnimationChannel(loot_node, "scale", list(times), loot_sc))

    clip = scene.add_animation("Steal", channels, replace=True)
    _solve_root_channels_general(scene, clip, times, root_eulers, root_z_com, min_air_y, com_y=0.43, close_loop=True)
    return clip


def _add_bomber_ability_props(scene: SceneBuilder) -> Tuple[str, str, Vec3]:
    """Add Bomber's hidden held/ground cup-bomb & defuse-puff props (`scale=1e-4` inside thorax at rest)."""
    bx, by, bz = rest_t(scene, "upper_body")
    hide_origin: Vec3 = (bx, by, bz)

    bomb_node = "bomber_held_bomb"
    h = 0.146
    lod = get_lod()
    if lod == "lod1":
        # Match placed ground bomb (`items_structures.py`): team-colored tapered cup + hot-magenta top charge!
        b_parts: List[MeshPart] = [
            cylinder(0.56 * h, 0.62 * h, 0.24 * h, radial_segs=10, bevel=0.0, axis="y", name="hb_base", material="gear_dark").translate(0.0, 0.12 * h, 0.0),
            cylinder(0.60 * h, 0.88 * h, 1.16 * h, radial_segs=12, bevel=0.0, axis="y", name="hb_wall", material="chitin_team").translate(0.0, 0.80 * h, 0.0),
            cylinder(0.88 * h, 0.92 * h, 0.26 * h, radial_segs=12, bevel=0.0, axis="y", name="hb_collar", material="chitin_team").translate(0.0, 1.50 * h, 0.0),
            cylinder(0.58 * h, 0.50 * h, 0.14 * h, radial_segs=10, bevel=0.0, axis="y", name="hb_charge", material="bomb_charge").translate(0.0, 1.66 * h, 0.0),
        ]
        for p in b_parts:
            scene.add(bomb_node, p)
        scene.set_node_parent(bomb_node, "root")
        scene.set_node_transform(bomb_node, translation=hide_origin, scale=_TINY)
        puff_node = "bomber_defuse_puff"
        scene.add(puff_node, sphere(0.07, u_segs=8, v_segs=6, name="puff_core", material="gear_gold"))
        scene.set_node_parent(puff_node, "root")
        scene.set_node_transform(puff_node, translation=hide_origin, scale=_TINY)
        return bomb_node, puff_node, hide_origin
    if lod == "lod0":
        # Match placed ground bomb (`items_structures.py`) 1:1 so handoff to `items_3d.cpp` has ZERO black->team snap:
        # narrow dark base skirt -> tapered team-colored cup -> dark shoulder ring -> wide team collar -> hot-magenta top charge + S-fuse!
        b_parts = [
            cylinder(0.54 * h, 0.61 * h, 0.22 * h, radial_segs=10, bevel=0.0, axis="y", name="hb_base", material="gear_dark").translate(0.0, 0.11 * h, 0.0),
            cylinder(0.60 * h, 0.88 * h, 1.14 * h, radial_segs=12, bevel=0.0, axis="y", name="hb_wall", material="chitin_team").translate(0.0, 0.78 * h, 0.0),
            cylinder(0.90 * h, 0.90 * h, 0.07 * h, radial_segs=12, bevel=0.0, axis="y", name="hb_band", material="gear_dark").translate(0.0, 1.36 * h, 0.0),
            cylinder(0.88 * h, 0.93 * h, 0.25 * h, radial_segs=12, bevel=0.0, axis="y", name="hb_collar", material="chitin_team").translate(0.0, 1.49 * h, 0.0),
            cylinder(0.64 * h, 0.64 * h, 0.06 * h, radial_segs=10, bevel=0.0, axis="y", name="hb_bezel", material="gear_dark").translate(0.0, 1.61 * h, 0.0),
            cylinder(0.58 * h, 0.50 * h, 0.14 * h, radial_segs=10, bevel=0.0, axis="y", name="hb_charge", material="bomb_charge").translate(0.0, 1.64 * h, 0.0),
            cylinder(0.15 * h, 0.13 * h, 0.08 * h, radial_segs=6, bevel=0.0, axis="y", name="hb_sock", material="gear_gold_metal").translate(0.0, 1.71 * h, 0.0),
            curved_tube(
                [(0.0, 1.72 * h, 0.0), (0.20 * h, 2.28 * h, -0.08 * h), (0.56 * h, 2.58 * h, -0.04 * h)],
                [0.052 * h, 0.046 * h, 0.038 * h],
                samples_per_seg=2,
                radial_segs=6,
                cap_rings=1,
                name="hb_fuse",
                material="fuse_white",
            ),
            sphere(0.12 * h, u_segs=6, v_segs=5, name="hb_spark", material="gear_yellow_plastic").translate(0.56 * h, 2.58 * h, -0.04 * h),
        ]
        for p in b_parts:
            scene.add(bomb_node, p)
        scene.set_node_parent(bomb_node, "root")
        scene.set_node_transform(bomb_node, translation=hide_origin, scale=_TINY)
        puff_node = "bomber_defuse_puff"
        p_parts = [
            sphere(0.055, u_segs=8, v_segs=6, name="puff_core", material="gear_gold"),
            sphere(0.042, u_segs=8, v_segs=6, name="puff_a", material="fuse_white").translate(+0.048, +0.024, +0.012),
            sphere(0.040, u_segs=8, v_segs=6, name="puff_b", material="fuse_white").translate(-0.046, +0.026, +0.014),
        ]
        for p in p_parts:
            scene.add(puff_node, p)
        scene.set_node_parent(puff_node, "root")
        scene.set_node_transform(puff_node, translation=hide_origin, scale=_TINY)
        return bomb_node, puff_node, hide_origin
    # Showcase held team-colored cup-bomb with hot-magenta top charge matching placed ground bomb (`items_structures.py`)!
    # Resting with bottom at local Y = 0.0 so placing at Y = 0.0 sits flush on ground!
    b_parts: List[MeshPart] = [
        cylinder(0.54 * h, 0.61 * h, 0.22 * h, radial_segs=20, bevel=0.012 * h, axis="y", name="hb_bot", material="gear_dark").translate(0.0, 0.11 * h, 0.0),
        torus_arc(0.61 * h, 0.036 * h, u_segs=20, v_segs=8, plane="xz", name="hb_base_ring", material="gear_dark").translate(0.0, 0.21 * h, 0.0),
        cylinder(0.60 * h, 0.88 * h, 1.14 * h, radial_segs=22, bevel=0.016 * h, axis="y", name="hb_wall", material="chitin_team").translate(0.0, 0.78 * h, 0.0),
        torus_arc(0.89 * h, 0.038 * h, u_segs=22, v_segs=8, plane="xz", name="hb_rim", material="gear_dark").translate(0.0, 1.36 * h, 0.0),
        cylinder(0.88 * h, 0.94 * h, 0.25 * h, radial_segs=22, bevel=0.026 * h, axis="y", name="hb_collar", material="chitin_team").translate(0.0, 1.49 * h, 0.0),
        torus_arc(0.61 * h, 0.038 * h, u_segs=20, v_segs=8, plane="xz", name="hb_bezel", material="gear_dark").translate(0.0, 1.61 * h, 0.0),
        cylinder(0.59 * h, 0.51 * h, 0.14 * h, radial_segs=20, bevel=0.028 * h, axis="y", name="hb_charge", material="bomb_charge").translate(0.0, 1.63 * h, 0.0),
        cylinder(0.16 * h, 0.13 * h, 0.08 * h, radial_segs=14, bevel=0.008 * h, axis="y", name="hb_sock", material="gear_gold_metal").translate(0.0, 1.71 * h, 0.0),
        curved_tube(
            [
                (0.0, 1.72 * h, 0.0),
                (0.08 * h, 2.08 * h, -0.06 * h),
                (0.32 * h, 2.42 * h, -0.10 * h),
                (0.56 * h, 2.58 * h, -0.04 * h),
            ],
            [0.052 * h, 0.048 * h, 0.044 * h, 0.038 * h],
            samples_per_seg=3,
            radial_segs=8,
            cap_rings=2,
            name="hb_fuse",
            material="fuse_white",
        ),
        sphere(0.115 * h, u_segs=10, v_segs=8, name="hb_spark", material="gear_yellow_plastic").translate(0.56 * h, 2.58 * h, -0.04 * h),
        sphere(0.072 * h, u_segs=8, v_segs=6, name="hb_spark_core", material="eye_catchlight").translate(0.56 * h, 2.58 * h, -0.04 * h),
        ellipsoid(0.22 * h, 0.042 * h, 0.042 * h, u_segs=8, v_segs=6, name="hb_spark_ray_x", material="gear_gold").translate(0.56 * h, 2.58 * h, -0.04 * h),
        ellipsoid(0.042 * h, 0.22 * h, 0.042 * h, u_segs=8, v_segs=6, name="hb_spark_ray_y", material="gear_gold").translate(0.56 * h, 2.58 * h, -0.04 * h),
        ellipsoid(0.042 * h, 0.042 * h, 0.22 * h, u_segs=8, v_segs=6, name="hb_spark_ray_z", material="gear_gold").translate(0.56 * h, 2.58 * h, -0.04 * h),
    ]
    for p in b_parts:
        scene.add(bomb_node, p)
    scene.set_node_parent(bomb_node, "root")
    scene.set_node_transform(bomb_node, translation=hide_origin, scale=_TINY)

    # Tiny cartoon defuse fizzle-puff (only visible during DefuseBomb f6-f8, matching `abdb301`/`abdb901`!).
    puff_node = "bomber_defuse_puff"
    p_parts: List[MeshPart] = [
        sphere(0.052, u_segs=12, v_segs=8, name="puff_core", material="gear_gold"),
        sphere(0.040, u_segs=10, v_segs=8, name="puff_a", material="fuse_white").translate(+0.052, +0.024, +0.012),
        sphere(0.038, u_segs=10, v_segs=8, name="puff_b", material="fuse_white").translate(-0.048, +0.028, +0.016),
        sphere(0.036, u_segs=10, v_segs=8, name="puff_c", material="fuse_white").translate(+0.014, +0.052, -0.024),
        sphere(0.034, u_segs=10, v_segs=8, name="puff_d", material="gear_gold").translate(-0.018, -0.024, +0.042),
    ]
    for p in p_parts:
        scene.add(puff_node, p)
    scene.set_node_parent(puff_node, "root")
    scene.set_node_transform(puff_node, translation=hide_origin, scale=_TINY)
    return bomb_node, puff_node, hide_origin


def _add_bomber_plant_bomb(scene: SceneBuilder, bomb_node: str, hide_origin: Vec3) -> AnimationClip:
    """Attach Bomber's authentic 1998 1.36 s (`absb`, 17f) bomb-planting `"PlantBomb"` clip.

    Matches every 1998 `absb301`/`absb901` story beat:
    - f0-f2 (0.00-0.18s): reach back to rucksack & draw center cup-bomb (`pack_bomb_center` hides)
    - f3-f4 (0.22-0.42s): cradle sparking bomb out front in BOTH hands (zero goggle collision!)
    - f5-f8 (0.46-0.86s): sneaky look hard LEFT then hard RIGHT checking coast is clear!
    - f9-f13 (0.90-1.16s): deep crouch/bend forward lowering bomb squarely onto Y = 0.0 with both hands
    - f14-f16 (1.20-1.36s): release & spring upright leaving armed sparking bomb planted on ground
    """
    times = [0.00, 0.12, 0.22, 0.36, 0.50, 0.64, 0.76, 0.88, 0.98, 1.08, 1.16, 1.24, 1.32, 1.36]
    bx, by, bz = rest_t(scene, "upper_body")

    ub_d: List[Vec3] = [
        (0.0,  0.000,  0.000),  # 0.00 rest
        (0.0, +0.006, -0.006),  # 0.12 reach back to backpack
        (0.0, -0.008, +0.008),  # 0.22 draw bomb forward
        (0.0, -0.010, +0.014),  # 0.36 hold out front in both hands
        (0.0, -0.012, +0.014),  # 0.50 sneaky check LEFT!
        (0.0, -0.012, +0.014),  # 0.64 hold check LEFT
        (0.0, -0.012, +0.016),  # 0.76 whip check RIGHT!
        (0.0, -0.022, +0.030),  # 0.88 lunge forward starting set-down!
        (0.0, -0.058, +0.044),  # 0.98 lean forward lowering bomb onto target tile!
        (0.0, -0.082, +0.052),  # 1.08 deep crouch setting bomb solidly forward!
        (0.0, -0.072, +0.044),  # 1.16 steady release pat
        (0.0, +0.012, -0.012),  # 1.24 spring cleanly back upright!
        (0.0, +0.004, -0.004),  # 1.32 settle proud
        (0.0,  0.000,  0.000),  # 1.36 exact rest wrap
    ]
    ub_eulers: List[Vec3] = [
        ( 0.00,  0.00,  0.00),
        (-0.14, -0.20, +0.06),
        (+0.10, +0.04,  0.00),
        (+0.12,  0.00,  0.00),
        (+0.12, +0.10, -0.04),
        (+0.12, +0.12, -0.04),
        (+0.12, -0.12, +0.04),
        (+0.18,  0.00,  0.00),
        (+0.50,  0.00,  0.00),
        (+0.62,  0.00,  0.00),
        (+0.56,  0.00,  0.00),
        (-0.10,  0.00,  0.00),
        (-0.04,  0.00,  0.00),
        ( 0.00,  0.00,  0.00),
    ]
    head_eulers: List[Vec3] = [
        ( 0.00,  0.00,  0.00),
        (-0.08, -0.22, +0.06),
        (+0.12,  0.00,  0.00),
        (+0.14,  0.00,  0.00),
        (+0.06, +0.62, -0.08),  # f5: sneaky look HARD LEFT!
        (+0.06, +0.68, -0.10),  # f6: hold look LEFT!
        (+0.06, -0.66, +0.10),  # f7-f8: whip look HARD RIGHT!
        (+0.14,  0.00,  0.00),  # f9: snap back forward!
        (+0.06,  0.00,  0.00),  # f10: watching bomb descend (goggles clear!)
        (-0.04,  0.00,  0.00),  # f11-f12: peering cleanly above planted bomb!
        (+0.02,  0.00,  0.00),  # f13: releasing
        (-0.10,  0.00,  0.00),  # f14-f15: upright admiring!
        (-0.04,  0.00,  0.00),
        ( 0.00,  0.00,  0.00),
    ]
    gaster_rx = [0.00, +0.10, -0.06, -0.08, -0.08, -0.08, -0.08, -0.12, -0.28, -0.34, -0.30, +0.08, +0.03, 0.00]

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx + dx, by + dy, bz + dz) for dx, dy, dz in ub_d]),
        AnimationChannel("upper_body", "rotation", list(times), quat_track(rest_r(scene, "upper_body"), ub_eulers)),
        AnimationChannel("head_group", "rotation", list(times), quat_track(rest_r(scene, "head_group"), head_eulers)),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(
            AnimationChannel("gaster_group", "rotation", list(times), quat_track(rest_r(scene, "gaster_group"), [(rx, 0.0, 0.0) for rx in gaster_rx]))
        )

    # Spry subtle step-back recoil at f15 (1.24s) while keeping feet solidly grounded at Y = 0.0!
    root_t: List[Vec3] = [(0.0, 0.0, 0.0)] * len(times)
    root_t[11] = (0.0, 0.022, -0.022)
    root_t[12] = (0.0, 0.004, -0.008)
    channels.append(AnimationChannel("root", "translation", list(times), root_t))

    # Coordinated two-handed reach back -> forward hold -> deep ground plant -> release!
    # Negative `ry` on left arm (+X) and positive `ry` on right arm (-X) pull BOTH hands INWARD
    # to physically grip the left & right sides of the cup-bomb at every held and ground-plant frame!
    arm_left_d = [
        ( 0.00,  0.00,  0.00),
        (-0.22, +0.16, +0.26),  # balance while right pulls bomb
        (-0.14, -0.18, -0.06),  # reach forward & cup bomb sides
        (-0.10, -0.22, -0.08),  # hands gripping bomb sides out front!
        (-0.10, -0.22, -0.08),  # steady while looking left
        (-0.10, -0.22, -0.08),  # steady
        (-0.10, -0.22, -0.08),  # steady while looking right
        (-0.14, -0.22, -0.06),  # starting to lower forward
        (-0.18, -0.20, -0.04),  # reaching forward & down as torso pitches +0.44
        (-0.22, -0.20, -0.04),  # hands gripping bomb sides squarely on Y = 0.0!
        (-0.20, -0.18, -0.04),  # patting upright on ground
        (-0.26, +0.20, +0.36),  # pull hands clear as he springs back!
        (-0.10, +0.08, +0.14),
        ( 0.00,  0.00,  0.00),
    ]
    arm_right_d = [
        ( 0.00,  0.00,  0.00),
        (-1.18, +0.38, -0.44),  # reach back over shoulder to grab center pack bomb!
        (-0.14, +0.18, +0.06),  # bring bomb forward between both hands
        (-0.10, +0.22, +0.08),  # hands gripping bomb sides out front!
        (-0.10, +0.22, +0.08),  # steady while looking left
        (-0.10, +0.22, +0.08),  # steady
        (-0.10, +0.22, +0.08),  # steady while looking right
        (-0.14, +0.22, +0.06),  # starting to lower forward
        (-0.18, +0.20, +0.04),  # reaching forward & down as torso pitches +0.44
        (-0.22, +0.20, +0.04),  # hands gripping bomb sides squarely on Y = 0.0!
        (-0.20, +0.18, +0.04),  # patting upright on ground
        (-0.26, -0.20, -0.36),  # pull hands clear!
        (-0.10, -0.08, -0.14),
        ( 0.00,  0.00,  0.00),
    ]
    fore_left_d = [
        ( 0.00,  0.00, 0.00),
        (-0.14,  0.00, 0.00),
        (+0.10, -0.06, 0.00),
        (+0.14, -0.08, 0.00),
        (+0.14, -0.08, 0.00),
        (+0.14, -0.08, 0.00),
        (+0.14, -0.08, 0.00),
        (+0.16, -0.08, 0.00),
        (+0.20, -0.08, 0.00),
        (+0.22, -0.08, 0.00),
        (+0.20, -0.06, 0.00),
        (-0.22,  0.00, 0.00),
        (-0.08,  0.00, 0.00),
        ( 0.00,  0.00, 0.00),
    ]
    fore_right_d = [
        ( 0.00,  0.00, 0.00),
        (-0.36,  0.00, 0.00),
        (+0.10, +0.06, 0.00),
        (+0.14, +0.08, 0.00),
        (+0.14, +0.08, 0.00),
        (+0.14, +0.08, 0.00),
        (+0.14, +0.08, 0.00),
        (+0.16, +0.08, 0.00),
        (+0.20, +0.08, 0.00),
        (+0.22, +0.08, 0.00),
        (+0.20, +0.06, 0.00),
        (-0.22,  0.00, 0.00),
        (-0.08,  0.00, 0.00),
        ( 0.00,  0.00, 0.00),
    ]
    for node_n, track in (
        ("arm_left", arm_left_d),
        ("arm_right", arm_right_d),
        ("forearm_left", fore_left_d),
        ("forearm_right", fore_right_d),
    ):
        if node_n in scene.nodes:
            channels.append(AnimationChannel(node_n, "rotation", list(times), quat_track(rest_r(scene, node_n), track)))

    for node_n, side in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if node_n in scene.nodes and scene.get_node(node_n):
            ant_del = [(-0.24 * urx, 0.0, side * 0.14 * hry) for (urx, _, _), (_, hry, _) in zip(ub_eulers, head_eulers)]
            channels.append(AnimationChannel(node_n, "rotation", list(times), quat_track(rest_r(scene, node_n), ant_del)))

    # Hide center backpack bomb while Bomber holds & plants it, restoring cleanly on wrap!
    if "pack_bomb_center" in scene.nodes:
        pack_sc: List[Vec3] = [
            _ONE, _TINY, _TINY, _TINY, _TINY, _TINY, _TINY,
            _TINY, _TINY, _TINY, _TINY, _TINY, _TINY, _ONE,
        ]
        channels.append(AnimationChannel("pack_bomb_center", "scale", list(times), pack_sc))

    # Held/planted cup-bomb trajectory: drawn from pack -> held cleanly OUT FRONT between both hands ->
    # extended forward toward the target tile. In game LOD (`lod0`/`lod1`), hands off smoothly at 0.88s (`u=0.65`)
    # directly to the real 3D world team bomb gliding onto the target tile in `items_3d.cpp` (zero double bomb / zero snap!).
    is_game_lod = get_lod() != "showcase"
    bomb_pos: List[Vec3] = [
        hide_origin,            # 0.00 hidden in pack
        (-0.08, 0.46, -0.14),   # 0.12 lifted from backpack pocket
        ( 0.00, 0.255, +0.28),  # 0.22 swung forward between both hands
        ( 0.00, 0.250, +0.30),  # 0.36 held cleanly out front between hands!
        ( 0.00, 0.250, +0.30),  # 0.50 held while looking left
        ( 0.00, 0.250, +0.30),  # 0.64 held while looking left
        ( 0.00, 0.250, +0.32),  # 0.76 held while looking right
        ( 0.00, 0.23, +0.42) if is_game_lod else (0.00, 0.17, +0.30),  # 0.88 reaching forward / handoff!
        hide_origin if is_game_lod else (0.00, 0.06, +0.33),  # 0.98
        hide_origin if is_game_lod else (0.00, 0.00, +0.34),  # 1.08
        hide_origin if is_game_lod else (0.00, 0.00, +0.34),  # 1.16
        hide_origin if is_game_lod else (0.00, -0.022, +0.362),  # 1.24
        hide_origin if is_game_lod else (0.00, -0.004, +0.348),  # 1.32
        hide_origin,            # 1.36 wrap
    ]
    bomb_rot = quat_track(
        (0.0, 0.0, 0.0, 1.0),
        [
            (0.0, 0.0, 0.0),
            (-0.32, 0.0, +0.26),
            (+0.12, 0.0,  0.00),
            (+0.10, 0.0,  0.00),
            (+0.10, +0.10, -0.04),
            (+0.10, +0.12, -0.04),
            (+0.10, -0.12, +0.04),
            (+0.08, 0.0,  0.00),
            (+0.04, 0.0,  0.00),
            ( 0.00, 0.0,  0.00),
            ( 0.00, 0.0,  0.00),
            ( 0.00, 0.0,  0.00),
            ( 0.00, 0.0,  0.00),
            ( 0.00, 0.0,  0.00),
        ],
    )
    if is_game_lod:
        bomb_sc: List[Vec3] = [
            _TINY, (0.94, 0.94, 0.94), _ONE, _ONE, _ONE, _ONE, _ONE,
            _TINY, _TINY, _TINY, _TINY, _TINY, _TINY, _TINY,
        ]
    else:
        bomb_sc = [
            _TINY, (0.82, 0.82, 0.82), _ONE, _ONE, _ONE, _ONE, _ONE,
            _ONE, _ONE, _ONE, _ONE, _ONE, _ONE, _TINY,
        ]
    channels.append(AnimationChannel(bomb_node, "translation", list(times), bomb_pos))
    channels.append(AnimationChannel(bomb_node, "rotation", list(times), bomb_rot))
    channels.append(AnimationChannel(bomb_node, "scale", list(times), bomb_sc))

    clip = scene.add_animation("PlantBomb", channels, replace=True)
    sync_leg_flex_to_clip(scene, "PlantBomb", knee_bow=1.05, splay=0.25, swivel=0.0)
    return clip


def _add_bomber_defuse_bomb(scene: SceneBuilder, bomb_node: str, puff_node: str, hide_origin: Vec3) -> AnimationClip:
    """Attach Bomber's punchy 1.10s (`abdb`, 12f) Push-Down & Fuse-Snuff `"DefuseBomb"` clip.

    Synced directly to 1998 audio cues 73 (220 ms) & 74 (620 ms) and the live 3D ground bomb:
    - Beat 1 (0.00-0.22s): brisk forward lunge reaching onto the adjacent ground bomb tile
    - Beat 2 (0.22-0.58s): deep braced two-handed downward push & twist-cram smothering the sparking fuse
    - Beat 3 (0.62-0.86s): startled snuff-out recoil hop backward right as cue 74 steam/disarm VFX erupts
    - Beat 4 (0.86-1.10s): relieved right-hand brow-wipe & upright settle
    """
    times = [0.00, 0.08, 0.16, 0.22, 0.34, 0.46, 0.56, 0.64, 0.74, 0.86, 0.98, 1.10]
    bx, by, bz = rest_t(scene, "upper_body")

    ub_d: List[Vec3] = [
        (0.0,  0.000,  0.000),  # 0.00 rest
        (0.0, -0.018, +0.048),  # 0.08 brisk lean-in start
        (0.0, -0.042, +0.115),  # 0.16 lunging onto bomb tile
        (0.0, -0.068, +0.165),  # 0.22 cue 73: hands contact bomb top!
        (0.0, -0.105, +0.235),  # 0.34 deep braced push-down #1!
        (0.0, -0.112, +0.255),  # 0.46 twist-cram smothering fuse!
        (0.0, -0.106, +0.245),  # 0.56 final hard downward press!
        (0.0, +0.022, -0.055),  # 0.64 cue 74: POOF! startled recoil back!
        (0.0, +0.014, -0.042),  # 0.74 catching breath as steam clears
        (0.0, +0.004, -0.012),  # 0.86 phew! safe!
        (0.0, +0.006,  0.000),  # 0.98 proud brow wipe
        (0.0,  0.000,  0.000),  # 1.10 exact rest wrap
    ]
    ub_eulers: List[Vec3] = [
        ( 0.00,  0.00,  0.00),
        (+0.22,  0.00, +0.06),
        (+0.38,  0.00, -0.04),
        (+0.50,  0.00,  0.00),
        (+0.68, +0.16, +0.08),  # rhythmic braced push-twist right
        (+0.72, -0.16, -0.08),  # rhythmic braced push-twist left
        (+0.68, +0.12, +0.05),  # final downward cram
        (-0.26,  0.00,  0.00),  # snappy startled lean-back!
        (-0.18,  0.00, +0.05),
        (+0.02,  0.00, -0.04),
        (-0.05, +0.08, +0.06),
        ( 0.00,  0.00,  0.00),
    ]
    head_eulers: List[Vec3] = [
        ( 0.00,  0.00,  0.00),
        (+0.14, +0.06, +0.10),
        (+0.18, -0.06, -0.10),
        (+0.14,  0.00,  0.00),
        (-0.06, -0.14, +0.10),  # bracing chin slightly up while watching fuse
        (-0.08, +0.14, -0.10),
        (-0.10, -0.08, +0.06),
        (-0.24,  0.00,  0.00),  # startled jolt back on steam hiss!
        (-0.14,  0.00, +0.08),
        (+0.06, +0.16, -0.08),  # relieved sigh shake
        (-0.06, -0.16, +0.08),  # brow wipe
        ( 0.00,  0.00,  0.00),
    ]
    gaster_rx = [0.00, -0.10, -0.18, -0.26, -0.34, -0.36, -0.32, +0.20, +0.14, -0.02, +0.04, 0.00]

    # Crisp recoil hop on root at cue 74 (0.64-0.74s) keeping feet strictly >= Y=0.0 across all frames!
    root_t: List[Vec3] = [(0.0, 0.0, 0.0)] * len(times)
    root_t[7] = (0.0, 0.065, -0.032)
    root_t[8] = (0.0, 0.024, -0.020)
    root_t[9] = (0.0, 0.000, -0.006)

    channels: List[AnimationChannel] = [
        AnimationChannel("root", "translation", list(times), root_t),
        AnimationChannel("upper_body", "translation", list(times), [(bx + dx, by + dy, bz + dz) for dx, dy, dz in ub_d]),
        AnimationChannel("upper_body", "rotation", list(times), quat_track(rest_r(scene, "upper_body"), ub_eulers)),
        AnimationChannel("head_group", "rotation", list(times), quat_track(rest_r(scene, "head_group"), head_eulers)),
    ]
    if "gaster_group" in scene.nodes:
        channels.append(
            AnimationChannel("gaster_group", "rotation", list(times), quat_track(rest_r(scene, "gaster_group"), [(rx, 0.0, 0.0) for rx in gaster_rx]))
        )

    # Bold overhead-readable two-handed push-down & twist -> wide recoil fling -> triumphant brow-wipe!
    arm_left_d = [
        ( 0.00,  0.00,  0.00),
        (-0.34, -0.14, +0.08),  # reach forward toward bomb
        (-0.56, -0.22, +0.04),  # hands extending onto bomb top
        (-0.68, -0.26, -0.04),  # cue 73: pressing down on bomb!
        (-0.78, -0.30, -0.10),  # deep push-down #1
        (-0.82, -0.24, -0.06),  # push-twist cram
        (-0.76, -0.28, -0.10),  # final snuff press
        (-0.56, +0.34, +0.76),  # startled wide fling!
        (-0.38, +0.24, +0.52),
        (-0.16, +0.08, +0.20),
        (-0.08,  0.00, +0.10),
        ( 0.00,  0.00,  0.00),
    ]
    arm_right_d = [
        ( 0.00,  0.00,  0.00),
        (-0.34, +0.14, -0.08),
        (-0.56, +0.22, -0.04),
        (-0.68, +0.26, +0.04),
        (-0.78, +0.24, +0.06),
        (-0.82, +0.30, +0.10),
        (-0.76, +0.28, +0.10),
        (-0.56, -0.34, -0.76),  # startled wide fling!
        (-0.38, -0.24, -0.52),
        (-0.74, -0.26, -0.24),  # raise right hand to wipe goggles!
        (-0.80, -0.10, -0.38),  # triumphant brow-wipe sweep!
        ( 0.00,  0.00,  0.00),
    ]
    fore_left_d = [
        ( 0.00,  0.00,  0.00),
        (+0.12, -0.04,  0.00),
        (+0.24, -0.08,  0.00),
        (+0.34, -0.10,  0.00),
        (+0.42, -0.12,  0.00),
        (+0.46, -0.08,  0.00),
        (+0.40, -0.10,  0.00),
        (-0.36,  0.00,  0.00),
        (-0.22,  0.00,  0.00),
        (-0.08,  0.00,  0.00),
        (-0.04,  0.00,  0.00),
        ( 0.00,  0.00,  0.00),
    ]
    fore_right_d = [
        ( 0.00,  0.00,  0.00),
        (+0.12, +0.04,  0.00),
        (+0.24, +0.08,  0.00),
        (+0.34, +0.10,  0.00),
        (+0.42, +0.08,  0.00),
        (+0.46, +0.12,  0.00),
        (+0.40, +0.10,  0.00),
        (-0.36,  0.00,  0.00),
        (-0.22,  0.00,  0.00),
        (-0.54, +0.10,  0.00),  # bend forearm crisply for brow wipe
        (-0.62, +0.16,  0.00),
        ( 0.00,  0.00,  0.00),
    ]
    for node_n, track in (
        ("arm_left", arm_left_d),
        ("arm_right", arm_right_d),
        ("forearm_left", fore_left_d),
        ("forearm_right", fore_right_d),
    ):
        if node_n in scene.nodes:
            channels.append(AnimationChannel(node_n, "rotation", list(times), quat_track(rest_r(scene, node_n), track)))

    # Tight nervous squinting eyelids during push-down & snuff recoil (f3-f8), reopening cleanly!
    for lid_n in ("eyelid_left", "eyelid_right"):
        if lid_n in scene.nodes:
            r0_lid = rest_r(scene, lid_n)
            squints = [0.0, 0.0, 0.20, 0.62, 0.88, 0.96, 0.94, 0.98, 0.62, 0.16, 0.0, 0.0]
            q_lid = [quat_mul(r0_lid, quat_from_axis_angle((1.0, 0.0, 0.0), sq)) for sq in squints]
            q_lid[-1] = q_lid[0]
            channels.append(AnimationChannel(lid_n, "rotation", list(times), q_lid))

    for node_n, side in (("antenna_left", +1.0), ("antenna_right", -1.0)):
        if node_n in scene.nodes and scene.get_node(node_n):
            ant_del = [(-0.22 * urx, 0.0, side * 0.14 * hrz) for (urx, _, _), (_, _, hrz) in zip(ub_eulers, head_eulers)]
            channels.append(AnimationChannel(node_n, "rotation", list(times), quat_track(rest_r(scene, node_n), ant_del)))

    # Keep duplicate fake ground bomb & static opaque sphere puff permanently hidden during DefuseBomb:
    # the live 3D ground bomb on the adjacent tile squashes/sinks in items_3d.cpp while vfx_3d_collect.cpp
    # drives the choking fuse sparks, steam hiss cloud, and safe-disarm ring directly on the real bomb!
    hidden_pos = [hide_origin] * len(times)
    hidden_sc = [_TINY] * len(times)
    channels.append(AnimationChannel(bomb_node, "translation", list(times), hidden_pos))
    channels.append(AnimationChannel(bomb_node, "scale", list(times), hidden_sc))
    channels.append(AnimationChannel(puff_node, "translation", list(times), hidden_pos))
    channels.append(AnimationChannel(puff_node, "scale", list(times), hidden_sc))

    clip = scene.add_animation("DefuseBomb", channels, replace=True)
    sync_leg_flex_to_clip(scene, "DefuseBomb", knee_bow=1.05, splay=0.25, swivel=0.0)
    return clip


def add_thief_abilities(scene: SceneBuilder) -> AnimationClip:
    """Attach Thief's class-specific 1998 ability clip (`"Steal"`) and shared gameplay clips."""
    clip = _add_thief_steal(scene)
    add_gameplay_clips(scene, "thief")
    return clip


def add_bomber_abilities(scene: SceneBuilder) -> Tuple[AnimationClip, AnimationClip]:
    """Attach Bomber's class-specific 1998 ability clips (`"PlantBomb"`, `"DefuseBomb"`) and shared gameplay clips."""
    ensure_ability_root(scene)
    bomb_node, puff_node, hide_origin = _add_bomber_ability_props(scene)
    c_plant = _add_bomber_plant_bomb(scene, bomb_node, hide_origin)
    c_defuse = _add_bomber_defuse_bomb(scene, bomb_node, puff_node, hide_origin)
    add_gameplay_clips(scene, "bomber")
    return c_plant, c_defuse


__all__ = [
    "add_bomber_abilities",
    "add_thief_abilities",
    "ensure_ability_root",
    "quat_track",
    "rest_r",
    "rest_t",
]
