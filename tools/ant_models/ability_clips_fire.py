"""Authentic 1998 Fire Ant ability animations (`StartFire` `afsf` 1.76 s & `Extinguish` `afxf` 1.20 s).

Pure-stdlib safe on import (mirrors `hit_clips.py` / `thief_attack.py`) and keeps `ant_fire.py`
compact while leaving `Idle`, `Attack`, `Hit`, `Blink`, and rest bounding box 100% unchanged:
- `StartFire` (`afsf`, 22f, 1.76 s): pulls out Fire Ant's brass magnifying glass (`fire_mag_glass`,
  reused directly from `ant_fire.build_magnifying_glass`), angles the lens forward while
  leaning in squinting at the focused sunbeam & glowing ember (`fire_spark`), ignites a bright
  flame burst on the ground, then stows the glass cleanly away.
- `Extinguish` (`afxf`, 12f, 1.20 s): crouches to grab a handheld crimson/steel fire extinguisher
  (`fire_extinguisher`), braces back heroically on planted legs blasting a billowing frothy white
  foam plume (`fire_foam`) forward onto the fire, then stows it cleanly back to rest.

All temporary prop/FX nodes rest
hidden at `_HIDE_SCALE = (1e-4, 1e-4, 1e-4)` so rest/Idle/Attack/Hit bounds change by 0.000 mm.
"""
from __future__ import annotations

import math
from typing import Callable, Dict, List, Sequence, Tuple

try:
    import numpy as np
except ImportError:  # pragma: no cover - pure-stdlib import safety for CI
    np = None  # type: ignore

if np is not None:
    try:
        from .base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip
        from .gameplay_clips import add_gameplay_clips
        from .leg_rig import _quat_conj
        from .mesh_core import (
            AnimationChannel,
            AnimationClip,
            MeshPart,
            SceneBuilder,
            cone,
            cylinder,
            ellipsoid,
            get_lod,
            quat_from_euler_xyz,
            quat_mul,
            NodeTransform,
            lathe,
            swept_tube,
            torus_arc,
        )
    except ImportError:
        from base_ant import EYELID_CLOSED_ANGLE, sync_leg_flex_to_clip  # type: ignore
        from gameplay_clips import add_gameplay_clips  # type: ignore
        from leg_rig import _quat_conj  # type: ignore
        from mesh_core import (  # type: ignore
            AnimationChannel,
            AnimationClip,
            MeshPart,
            SceneBuilder,
            cone,
            cylinder,
            ellipsoid,
            get_lod,
            quat_from_euler_xyz,
            quat_mul,
            NodeTransform,
            lathe,
            swept_tube,
            torus_arc,
        )

Vec3 = Tuple[float, float, float]
Quat = Tuple[float, float, float, float]

_HIDE_SCALE: Vec3 = (1e-4, 1e-4, 1e-4)
_HIDE_POS: Vec3 = (0.0, 0.35, 0.0)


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


def _blink_closed_angle(scene: SceneBuilder) -> float:
    blink = next((c for c in scene.animations if c.name == "Blink"), None)
    if blink is not None:
        for ch in blink.channels:
            if ch.target_node == "eyelid_left" and ch.path == "rotation" and ch.values:
                inv0 = _quat_conj(_rest_r(scene, "eyelid_left"))
                best = 0.0
                for q in ch.values:
                    dq = quat_mul(inv0, q)
                    ang = 2.0 * math.atan2(float(dq[0]), max(1e-9, abs(float(dq[3]))))
                    if ang > best:
                        best = ang
                if best > 0.1:
                    return best
    return float(EYELID_CLOSED_ANGLE)


def _eyelid_channels(scene: SceneBuilder, times: Sequence[float], squints: Sequence[float]) -> List[AnimationChannel]:
    ang_max = _blink_closed_angle(scene)
    out: List[AnimationChannel] = []
    for lid_n in ("eyelid_left", "eyelid_right"):
        if lid_n not in scene.nodes or not scene.get_node(lid_n):
            continue
        r0 = _rest_r(scene, lid_n)
        qs = _align_quats([quat_mul(r0, quat_from_euler_xyz(rx=ang_max * float(sq))) for sq in squints])
        out.append(AnimationChannel(lid_n, "rotation", list(times), qs))
    return out


def _attach_fire_mag_glass(
    scene: SceneBuilder,
    anchors: Dict[str, Tuple[float, ...]],
    mag_builder: Callable[..., None],
) -> Tuple[str, Vec3]:
    """Build hidden `fire_mag_glass` on `forearm_right` by reusing `ant_fire.build_magnifying_glass`."""
    tmp = SceneBuilder(name="mag_tmp")
    mag_builder(tmp, (0.0, 0.0, 0.0), (0.0, 0.0, 1.0))
    raw_parts = tmp.nodes.get("magnifying_glass", [])
    # Undo the display pose from build_magnifying_glass before setting the wrist.
    display = quat_from_euler_xyz(18, -12, 10, degrees=True)
    undo = NodeTransform(rotation=_quat_conj(display)).to_matrix()
    parts = []
    for raw in raw_parts:
        part = raw.transform(undo).scale(1.18, 1.18, 1.18)
        part.name = "fire_" + raw.name
        parts.append(part)
    hand_local = tuple(float(a - b) for a, b in zip(anchors["right_hand"], anchors["elbow_right"]))
    scene.add("fire_mag_glass", parts, parent="forearm_right")
    scene.set_node_transform("fire_mag_glass", translation=hand_local, scale=_HIDE_SCALE)
    return "fire_mag_glass", hand_local


def _attach_fire_sunbeam(scene: SceneBuilder, height: float, lens_frame: np.ndarray) -> None:
    """Open tilted aperture in the actual lens plane, with one vertex at the ground focus."""
    low = get_lod() in ("lod1", "web_ant")
    count = 8 if low else 28
    angles = np.arange(count) * (math.tau / count)
    rim = np.column_stack((np.cos(angles), np.sin(angles))) @ lens_frame[:3, :2].T
    top = np.array([0.0, height, 0.0])
    verts = np.vstack(([0, 0, 0], top + 0.177 * rim))
    faces = [(0, i + 1, (i + 1) % count + 1) for i in range(count)]
    cone_part = MeshPart("sunbeam_cone", "glass_clear", verts, np.zeros_like(verts), faces).recompute_normals()
    parts = [
        cone_part,
        lathe([(0.001, 0), (0.004, height)], 8, False, False,
              name="sunbeam_core", material="eye_catchlight"),
    ]
    for name, center, size in (("rim_glint", top + 0.19 * rim[0], 0.012),
                               ("pinpoint", (0, 0.006, 0), 0.009)):
        parts.append(lathe([(0, -0.006), (size, 0), (0, 0.006)], 8, False, False,
                           name="sunbeam_" + name, material="eye_catchlight").translate(*center))
    scene.add("fire_sunbeam", parts)
    scene.set_node_transform("fire_sunbeam", translation=_HIDE_POS, scale=_HIDE_SCALE)


def _attach_fire_spark(scene: SceneBuilder) -> str:
    """Attach hidden roaring layered campfire flame + billowing ignition smoke cloud (`afsf f17-f21`)."""
    lod = get_lod()
    if lod == "lod1":
        parts = [cone(0.11, 0.36, radial_segs=6, name="fire_tongue_center", material="gear_yellow_plastic").translate(0.0, 0.18, 0.0)]
        scene.add("fire_spark", parts)
        scene.set_node_transform("fire_spark", translation=_HIDE_POS, scale=_HIDE_SCALE)
        return "fire_spark"
    if lod == "lod0":
        parts = [
            cone(0.102, 0.37, radial_segs=8, name="fire_tongue_center", material="gear_yellow_plastic").translate(0.0, 0.195, 0.0),
            ellipsoid(0.088, 0.092, 0.088, u_segs=8, v_segs=6, name="fire_ember_core", material="eye_catchlight").translate(0.0, 0.086, 0.0),
        ]
        for i in range(4):
            az = 0.5 * math.pi * i + 0.35
            parts.append(
                cone(0.068, 0.28, radial_segs=6, name=f"fire_tongue_{i}", material="gear_accent" if i % 2 == 0 else "gear_gold")
                .rotate_xyz(rx=0.34)
                .rotate_xyz(ry=az)
                .translate(0.078 * math.sin(az), 0.135, 0.078 * math.cos(az))
            )
        scene.add("fire_spark", parts)
        scene.set_node_transform("fire_spark", translation=_HIDE_POS, scale=_HIDE_SCALE)
        return "fire_spark"
    # Built with flame base seated cleanly at local Y = 0.0 (`~0.38m` tall roaring flame matching `afsf901`!).
    parts: List[MeshPart] = [
        # Hot glowing white-yellow heart + tall vibrant golden flame spire.
        ellipsoid(0.076, 0.084, 0.076, u_segs=16, v_segs=12, name="fire_ember_core", material="eye_catchlight")
        .translate(0.0, 0.076, 0.0),
        ellipsoid(0.112, 0.128, 0.112, u_segs=16, v_segs=12, name="fire_inner_body", material="gear_yellow_plastic")
        .translate(0.0, 0.116, 0.0),
        cone(0.098, 0.37, radial_segs=14, name="fire_tongue_center", material="gear_yellow_plastic")
        .translate(0.0, 0.210, 0.0),
    ]
    # Ring of 7 tall dynamic outer flame tongues (alternating crimson-orange & bright gold) flaring outward!
    for i in range(7):
        az = 2.0 * math.pi * i / 7.0
        tall = 0.32 if i % 2 == 0 else 0.26
        tilt = 0.38 if i % 2 == 0 else 0.28
        mat = "gear_accent" if i % 2 == 0 else "gear_gold"
        rad = 0.070 if i % 2 == 0 else 0.056
        parts.append(
            cone(rad, tall, radial_segs=12, name=f"fire_tongue_{i}", material=mat)
            .rotate_xyz(rx=tilt)
            .rotate_xyz(ry=az)
            .translate(0.082 * math.sin(az), 0.140, 0.082 * math.cos(az))
        )
    # Soft wide billowing white smoke cloud crowning the freshly ignited flame (`afsf901 f18-f19`).
    for s_idx, (sx, sy, sz, rx, ry, rz) in enumerate((
        (0.000, 0.385, 0.000, 0.096, 0.054, 0.092),
        (+0.072, 0.398, +0.028, 0.068, 0.044, 0.064),
        (-0.070, 0.402, -0.024, 0.066, 0.046, 0.064),
        (+0.014, 0.432, -0.022, 0.064, 0.042, 0.060),
    )):
        parts.append(
            ellipsoid(rx, ry, rz, u_segs=14, v_segs=10, name=f"fire_smoke_puff_{s_idx}", material="eye_white")
            .translate(sx, sy, sz)
        )
    scene.add("fire_spark", parts)
    scene.set_node_transform("fire_spark", translation=_HIDE_POS, scale=_HIDE_SCALE)
    return "fire_spark"


def _attach_fire_extinguisher_and_foam(scene: SceneBuilder) -> Tuple[str, str]:
    """Attach hidden handheld crimson fire extinguisher (`fire_extinguisher`) & billowing foam (`fire_foam`)."""
    # Local +Z runs from foot to valve. The dial and discharge face -Y.
    low = get_lod() in ("lod1", "web_ant")
    red, steel, black = "gear_accent", "gear_steel", "gear_dark"
    parts: List[MeshPart] = []

    def body(name, mat, profile, segments=16, caps=False):
        part = lathe(profile, segments, caps, caps, axis="z", name="ext_" + name, material=mat)
        parts.append(part)

    body("tank", red, [(0, -0.254), (0.084, -0.254), (0.087, -0.250),
                       (0.084, -0.242), (0.084, 0.112)], 24)
    shoulder = [(0.084, 0.112), (0.081, 0.128), (0.070, 0.141), (0.052, 0.149), (0.03, 0.152)]
    body("dome", red, shoulder[::2] if low else shoulder, 24)
    body("neck", red, [(0.032, 0.15), (0.032, 0.172)], 16)
    body("valve", steel, [(0.029, 0.170), (0.029, 0.226)], 16, True)
    body("strap", black, [(0.087, -0.049), (0.087, -0.030)], 24)

    def pipe(name, mat, points, radius, smooth=0):
        parts.append(swept_tube(points, radius, radial_segs=10, smooth_subdiv=smooth,
                                cap_start=False, cap_end=False, name="ext_" + name, material=mat))

    pipe("squeeze_lever", steel, [(0, 0, 0.218), (-0.145, 0, 0.254)], (0.011, 0.016))
    pipe("carry_handle", steel, [(0, 0, 0.203), (-0.054, 0, 0.189),
                                 (-0.139, 0, 0.119)], 0.013, 2)
    pipe("pull_tab", steel, [(0, 0, 0.219), (-0.027, -0.034, 0.238)], 0.005)
    ring = (lathe([(0.012, 0), (0.020, 0)], 24, False, False, name="ext_pin_ring", material=steel)
            if low else torus_arc(0.016, 0.0035, u_segs=14, v_segs=6, plane="xz",
                                  name="ext_pin_ring", material=steel))
    parts.append(ring.translate(-0.038, -0.034, 0.249))

    def front(name, mat, x, y, z, r, length, end=None):
        if low and length <= 0.005:
            parts.append(lathe([(0, 0), (r, 0)], 18, False, False, name="ext_" + name,
                               material=mat).translate(x, y - length / 2, z))
            return
        parts.append(cylinder(r, r if end is None else end, length, radial_segs=18,
                              cap_bottom=True, cap_top=False, name="ext_" + name,
                              material=mat).translate(x, y, z))

    front("gauge_bezel", red, 0, -0.035, 0.195, 0.033, 0.032)
    front("dial", "eye_white", 0, -0.052, 0.195, 0.026, 0.004)
    front("safe_zone", "gear_yellow_plastic", 0.011, -0.055, 0.209, 0.006, 0.002)
    pipe("needle", "eye_pupil", [(0, -0.057, 0.195), (0.010, -0.057, 0.208)], 0.002)
    front("dial_pin", "eye_pupil", 0, -0.057, 0.195, 0.004, 0.003)

    # Open cylindrical patches, with the print slightly raised from the paper.
    def patch(name, mat, a, b, bottom, top, radius, steps):
        theta = np.linspace(a, b, steps + 1)
        normals = np.column_stack((np.sin(theta), -np.cos(theta), np.zeros_like(theta)))
        pts = np.vstack([radius * normals + (0, 0, h) for h in (bottom, top)])
        k = steps + 1
        faces = [[i, i+1, i+k, i+k, i+1, i+k+1] for i in range(steps)]
        parts.append(MeshPart("ext_" + name, mat, pts, np.tile(normals, (2, 1)), faces))

    steps = 6 if low else 16
    patch("label", "eye_white", -1.24, 1.24, -0.018, 0.101, 0.087, steps)
    patch("header", black, -1.04, 1.04, 0.077, 0.096, 0.089, steps)
    for sign in (-1, 1):
        patch(f"stripe_{sign}", "gear_yellow_plastic", sign * 1.14 - 0.09,
              sign * 1.14 + 0.09, -0.018, 0.101, 0.090, 1)
    for i in range(3):
        z = 0.012 + i * 0.023
        patch(f"symbol_{i}", black, -0.88, -0.61, z - 0.006, z + 0.007, 0.090, 1)
        patch(f"line_{i}", black, -0.42, 0.81 - 0.12 * i, z, z + 0.005, 0.090, 2 if low else steps // 2)
    for name, mat, size, y in (("diamond", "eye_white", 0.033, -0.085),
                               ("emblem", red, 0.018, -0.086)):
        pts = [(0, y, -0.18 - size/2), (size, y, -0.18), (0, y, -0.18 + size/2), (-size, y, -0.18)]
        parts.append(MeshPart("ext_" + name, mat, pts, [(0, -1, 0)] * 4, [0, 1, 2, 0, 2, 3]))

    pipe("upper_ferrule", steel, [(0.019, 0, 0.202), (0.062, 0, 0.202)], 0.020)
    pipe("hose", black, [(0.059, 0, 0.202), (0.105, 0, 0.198), (0.139, 0, 0.165),
                         (0.147, 0, 0.110), (0.144, 0, -0.037), (0.144, -0.012, -0.064),
                         (0.144, -0.048, -0.076)], 0.014, 3)
    pipe("hose_clip", black, [(0.078, 0, -0.04), (0.143, 0, -0.04)], 0.018)
    front("retainer", black, 0.144, 0, -0.04, 0.022, 0.036)
    front("lower_ferrule", steel, 0.144, -0.060, -0.076, 0.019, 0.032)
    front("nozzle", black, 0.144, -0.128, -0.076, 0.036, 0.108, 0.017)
    front("outlet", "eye_pupil", 0.144, -0.183, -0.076, 0.030, 0.002)
    for part in parts:
        if part.material == red:
            part.colors[:] = (1.0, 0.49, 0.46)
    scene.add("fire_extinguisher", parts, parent="upper_body")
    scene.set_node_transform("fire_extinguisher", translation=(0, -0.047, 0.178),
                             rotation=quat_from_euler_xyz(rx=-math.pi / 2), scale=_HIDE_SCALE)

    # Local +Z along the jet. Parenting to the tank keeps the nozzle sealed through recoil.
    foam_specs = (
        (0.000, 0.000, +0.058, 0.044, 0.042, 0.058, "eye_white"),
        (+0.032, +0.018, +0.145, 0.064, 0.058, 0.072, "fuse_white"),
        (-0.036, -0.012, +0.165, 0.062, 0.056, 0.070, "eye_white"),
        (+0.014, -0.020, +0.245, 0.088, 0.078, 0.096, "eye_white"),
        (-0.048, +0.024, +0.265, 0.078, 0.072, 0.082, "fuse_white"),
        (+0.056, +0.008, +0.325, 0.084, 0.076, 0.088, "eye_white"),
        (-0.018, -0.015, +0.355, 0.096, 0.082, 0.102, "fuse_white"),
    )
    if low:
        foam_specs = [(0, 0, 0.18, 0.10, 0.08, 0.18, "eye_white")]
    elif get_lod() == "lod0":
        foam_specs = foam_specs[::2]
    foam_parts: List[MeshPart] = [
        ellipsoid(rx, ry, rz, u_segs=8, v_segs=6, name=f"ext_foam_{idx}", material=mat).translate(cx, cy, cz)
        for idx, (cx, cy, cz, rx, ry, rz, mat) in enumerate(foam_specs)
    ]
    scene.add("fire_foam", foam_parts, parent="fire_extinguisher")
    scene.set_node_transform("fire_foam", translation=(0.144, -0.184, -0.076),
                             rotation=quat_from_euler_xyz(rx=math.pi / 2), scale=_HIDE_SCALE)
    return "fire_extinguisher", "fire_foam"


def _add_start_fire(scene: SceneBuilder, hand_local: Vec3) -> AnimationClip:
    """Authentic `afsf` 1.76 s (22f): draw glass from belt -> focus golden sunbeam -> roar flame -> re-holster."""
    # (t, dy, dz, ub_rx, ub_ry, head_rx, head_ry, gaster_rx, r_arm_rx, r_arm_ry, r_arm_rz, r_fore_rx, l_arm_rx, l_arm_rz, squint, belt_s, mag_s, beam_s, spark_s, spark_ry)
    is_game_lod = get_lod() != "showcase"
    rows = [
        (0.00, +0.000, +0.000, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, 0.00, 1.00, 1e-4, 1e-4, 1e-4, 0.00),
        (0.14, -0.010, +0.006, +0.18, -0.34, +0.10, -0.22, +0.06, +1.10, +0.04, +0.13, -0.14, -0.06, +0.18, 0.08, 1.00, 1e-4, 1e-4, 1e-4, 0.00),  # f1: reach right hand to hip belt
        (0.22, -0.014, +0.012, +0.20, -0.28, +0.08, -0.16, +0.06, +1.24, +0.00, +0.10, -0.14, -0.08, +0.22, 0.10, 1e-4, 0.47, 1e-4, 1e-4, 0.00),  # f2: unclip glass from belt!
        (0.34, -0.010, +0.026, +0.16, -0.04, +0.06, -0.02, +0.05, -0.86, -0.14, -0.34, -0.14, -0.16, +0.30, 0.18, 1e-4, 0.90, 1e-4, 1e-4, 0.00),  # f3: flourish swing high & forward!
        # Lock the shoulder and wrist through focus. Track the spot with the eyes and chin.
        *[(t, -0.024, 0.054, 0.36, 0.14, pitch, -0.10, 0.13,
           -0.75, 0.46, -0.15, -0.25, 0.38, 0.18, squint, 1e-4, 1.0, beam, spark, spin)
          for t, pitch, squint, beam, spark, spin in (
              (0.42, 0.19, 0.30, 1e-4, 1e-4, 0.0),
              (0.48, 0.22, 0.42, 1.0, 1e-4, 0.0),
              (0.68, 0.24, 0.50, 1.0, 1e-4, 0.0),
              (0.92, 0.25, 0.58, 1.0, 1e-4, 0.4),
              (1.16, 0.26, 0.64, 1.0, 1e-4, 1.2),
              (1.28, 0.24, 0.61, 1.0, 0.22, 2.2),
              (1.365, 0.18, 0.40, 1e-4, 0.38, 2.8),
          )],
        (1.38, +0.016, -0.016, -0.24, -0.18, -0.16, -0.10, -0.12, -1.20, -0.34, -0.56, -0.36, -0.38, +0.60, 0.00, 1e-4, 0.96, 1e-4, 0.52 if is_game_lod else 1.16, 3.30),  # f18: WHOOSH! whip glass HIGH & BACK!
        (1.50, +0.008, -0.010, -0.06, -0.36, -0.04, -0.22, -0.02, -0.42, -0.62, -0.32, -0.42, -0.20, +0.34, 0.00, 1e-4, 0.58, 1e-4, 0.24 if is_game_lod else 1.12, 4.30),  # f19: swing glass cleanly to hip
        (1.58, +0.004, -0.004, +0.06, -0.26, +0.02, -0.14, +0.02, +1.24, +0.00, +0.10, -0.14, -0.10, +0.18, 0.00, 1.00, 1e-4, 1e-4, 1e-4 if is_game_lod else 1.08, 5.15),  # f20: glass clipped back on belt!
        (1.70, +0.002, -0.002, -0.02, -0.04, -0.02, -0.02, +0.00, +0.06, -0.06, +0.04, -0.06, -0.04, +0.06, 0.00, 1.00, 1e-4, 1e-4, 1e-4 if is_game_lod else 0.82, 5.95),  # f21: admire burning fire
        (1.76, +0.000, +0.000, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, 0.00, 1.00, 1e-4, 1e-4, 1e-4, 6.2832),
    ]
    times = [round(r[0], 4) for r in rows]
    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")
    r_gs0 = _rest_r(scene, "gaster_group")
    r_ar0 = _rest_r(scene, "arm_right")
    r_fr0 = _rest_r(scene, "forearm_right")
    r_al0 = _rest_r(scene, "arm_left")
    r_fl0 = _rest_r(scene, "forearm_left")

    # Ground anchor shared with the preview cone and the ignition burst.
    spot_pos: Vec3 = (0.012, 0.002, 0.648)

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx, by + r[1], bz + r[2]) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats([quat_mul(r_ub0, quat_from_euler_xyz(rx=r[3], ry=r[4])) for r in rows])),
        AnimationChannel("head_group", "rotation", list(times), _align_quats([quat_mul(r_hd0, quat_from_euler_xyz(rx=r[5], ry=r[6])) for r in rows])),
        AnimationChannel("gaster_group", "rotation", list(times), _align_quats([quat_mul(r_gs0, quat_from_euler_xyz(rx=r[7])) for r in rows])),
        AnimationChannel("arm_right", "rotation", list(times), _align_quats([quat_mul(r_ar0, quat_from_euler_xyz(rx=r[8], ry=r[9], rz=r[10])) for r in rows])),
        AnimationChannel("forearm_right", "rotation", list(times), _align_quats([quat_mul(r_fr0, quat_from_euler_xyz(rx=r[11])) for r in rows])),
        AnimationChannel("arm_left", "rotation", list(times), _align_quats([quat_mul(r_al0, quat_from_euler_xyz(rx=r[12], rz=r[13])) for r in rows])),
        AnimationChannel("forearm_left", "rotation", list(times), _align_quats([quat_mul(r_fl0, quat_from_euler_xyz(rx=-0.18 * (r[13] > 0.2))) for r in rows])),
        AnimationChannel("fire_mag_glass", "scale", list(times), [(r[16],) * 3 for r in rows], interpolation="STEP"),
        AnimationChannel("fire_sunbeam", "translation", list(times), [spot_pos for _ in rows]),
        AnimationChannel("fire_sunbeam", "scale", list(times), [(r[17],) * 3 for r in rows]),
        AnimationChannel("fire_spark", "translation", list(times), [spot_pos for _ in rows]),
        AnimationChannel("fire_spark", "rotation", list(times), _align_quats([quat_from_euler_xyz(ry=r[19]) for r in rows])),
        AnimationChannel("fire_spark", "scale", list(times), [(r[18], r[18], r[18]) for r in rows]),
    ]
    # Solve the wrist in model space at peak focus. The handle runs horizontally
    # from the palm to the spot, with the lens rolled 39 degrees about that line.
    peak = times.index(0.92)
    pose = {(ch.target_node, ch.path): ch.values[peak] for ch in channels}
    wrist = np.eye(4)
    for node in ("upper_body", "arms", "arm_right", "forearm_right"):
        wrist = wrist @ NodeTransform(pose.get((node, "translation"), _rest_t(scene, node)),
                                      pose.get((node, "rotation"), _rest_r(scene, node))).to_matrix()
    palm = (wrist @ (*hand_local, 1.0))[:3]
    dx, dz = spot_pos[0] - palm[0], spot_pos[2] - palm[2]
    frame = quat_mul(quat_from_euler_xyz(ry=math.atan2(dx, dz)),
                     quat_from_euler_xyz(rx=90, rz=39, degrees=True))
    lens_frame = NodeTransform(rotation=frame).to_matrix()
    offset = math.hypot(dx, dz) - 0.284 * 1.18
    scene.nodes["fire_mag_glass"] = [p.translate(0, offset, 0) for p in scene.nodes["fire_mag_glass"]]

    # Pivot around the palm. Lift the glass upright along the belt loop, sweep
    # outside the cheek and roll into focus. Reverse that path after the flash.
    holster = quat_mul(quat_from_euler_xyz(rx=-32, rz=-6, degrees=True),
                       quat_from_euler_xyz(ry=84, degrees=True))
    swing = quat_from_euler_xyz(rx=56, ry=-40, rz=30, degrees=True)
    recoil = quat_from_euler_xyz(rx=46, ry=-54, rz=38, degrees=True)
    wrist_keys = []
    for row in rows:
        t = row[0]
        if t in (0.0, 1.76):
            wrist_keys.append(_rest_r(scene, "fire_mag_glass"))
            continue
        orientation = holster
        if 0.42 <= t <= 1.365:
            orientation = quat_mul(_quat_conj(pose["upper_body", "rotation"]), frame)
        elif t == 0.34:
            orientation = swing
        elif 1.38 <= t <= 1.50:
            orientation = recoil
        upper = quat_mul(r_ar0, quat_from_euler_xyz(*row[8:11]))
        fore = quat_mul(r_fr0, quat_from_euler_xyz(rx=row[11]))
        wrist_keys.append(quat_mul(_quat_conj(quat_mul(upper, fore)), orientation))
    channels.append(AnimationChannel("fire_mag_glass", "rotation", list(times), _align_quats(wrist_keys)))
    _attach_fire_sunbeam(scene, float(palm[1] - spot_pos[1]), lens_frame)
    if "fire_belt_mag_glass" in scene.nodes:
        channels.append(
            AnimationChannel("fire_belt_mag_glass", "scale", list(times), [(r[15],) * 3 for r in rows], interpolation="STEP")
        )
    channels.extend(_eyelid_channels(scene, times, [r[14] for r in rows]))
    clip = scene.add_animation("StartFire", channels, replace=True)
    sync_leg_flex_to_clip(scene, "StartFire", swivel=0.0)
    return clip


def _add_extinguish(scene: SceneBuilder) -> AnimationClip:
    """Authentic `afxf` 1.20 s (12f [100x12]ms) extinguisher draw -> billowing white foam blast -> stow."""
    # Exact 12f [100x12]ms = 1.20s matching `afxf301`/`afxf901`: bend/grab f0-f2 -> foam blast f3-f7 -> stow f8-f11.
    # (t, dy, dz, ub_rx, head_rx, gaster_rx, arm_rx, arm_ry, arm_rz, fore_rx, squint, ext_s, foam_s_xz, foam_s_z, foam_ry)
    rows = [
        (0.00, +0.000, +0.000, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, 0.00, 1e-4, 1e-4, 1e-4, 0.00),
        (0.12, -0.022, +0.022, +0.44, +0.16, +0.14, +0.22, -0.06, +0.34, -0.22, 0.15, 1e-4, 1e-4, 1e-4, 0.00),  # f1: bend to grab nozzle
        (0.24, -0.024, +0.026, +0.42, +0.14, +0.14, +0.06, -0.14, +0.32, -0.26, 0.25, 0.88, 1e-4, 1e-4, 0.00),  # f2: lift extinguisher
        (0.36, -0.004, -0.012, -0.06, -0.04, -0.06, -0.32, -0.14, +0.32, -0.20, 0.35, 1.00, 0.72, 0.65, +0.08),  # f3-f4: PSHHH start!
        (0.48, +0.012, -0.026, -0.18, -0.08, -0.12, -0.38, -0.15, +0.36, -0.22, 0.48, 1.02, 1.15, 1.22, -0.10),  # f5: peak heroic foam blast!
        (0.60, +0.006, -0.020, -0.12, -0.06, -0.08, -0.35, -0.14, +0.34, -0.20, 0.42, 1.00, 0.96, 1.04, +0.12),  # f6: sweeping foam jet
        (0.72, +0.014, -0.028, -0.20, -0.10, -0.14, -0.40, -0.15, +0.38, -0.22, 0.45, 1.02, 1.12, 1.18, -0.08),  # f7: second blast pulse!
        (0.84, -0.014, +0.014, +0.26, +0.10, +0.08, -0.10, -0.10, +0.30, -0.18, 0.18, 0.78, 0.48, 0.45, +0.04),  # f8: foam fading
        (0.98, -0.020, +0.020, +0.36, +0.14, +0.12, +0.14, -0.06, +0.22, -0.16, 0.08, 1e-4, 1e-4, 1e-4, 0.00),  # f9-f10: stow extinguisher
        (1.10, -0.006, +0.006, +0.10, +0.04, +0.04, +0.04, -0.03, +0.08, -0.06, 0.00, 1e-4, 1e-4, 1e-4, 0.00),  # f11: rising
        (1.20, +0.000, +0.000, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, +0.00, 0.00, 1e-4, 1e-4, 1e-4, 0.00),
    ]
    times = [round(r[0], 4) for r in rows]
    bx, by, bz = _rest_t(scene, "upper_body")
    r_ub0 = _rest_r(scene, "upper_body")
    r_hd0 = _rest_r(scene, "head_group")
    r_gs0 = _rest_r(scene, "gaster_group")

    channels: List[AnimationChannel] = [
        AnimationChannel("upper_body", "translation", list(times), [(bx, by + r[1], bz + r[2]) for r in rows]),
        AnimationChannel("upper_body", "rotation", list(times), _align_quats([quat_mul(r_ub0, quat_from_euler_xyz(rx=r[3])) for r in rows])),
        AnimationChannel("head_group", "rotation", list(times), _align_quats([quat_mul(r_hd0, quat_from_euler_xyz(rx=r[4])) for r in rows])),
        AnimationChannel("gaster_group", "rotation", list(times), _align_quats([quat_mul(r_gs0, quat_from_euler_xyz(rx=r[5])) for r in rows])),
        # Counter the backward lean at the wrists to keep the jet pointed ahead.
        AnimationChannel("fire_extinguisher", "rotation", list(times), _align_quats([
            quat_from_euler_xyz(rx=-math.pi / 2 - r[3] + (0.12 if r[12] > 0.1 else 0), ry=r[14] * 0.35)
            for r in rows])),
        AnimationChannel("fire_extinguisher", "scale", list(times), [(r[11], r[11], r[11]) for r in rows]),
        AnimationChannel("fire_foam", "scale", list(times), [(r[12], r[12], r[13]) for r in rows]),
    ]
    # Grip the carry handle high on the right and steady the hose low on the left.
    for side, sign in (("left", 1.0), ("right", -1.0)):
        arm, fore = "arm_" + side, "forearm_" + side
        upper_keys, lower_keys = [], []
        for row in rows:
            bracing = side == "left" and row[11] >= 1.0
            upper = quat_from_euler_xyz(rx=0.32 if bracing else row[6],
                                        ry=sign * row[7], rz=sign * row[8] * 0.70)
            lower = quat_from_euler_xyz(rx=-0.10 if bracing else row[9])
            upper_keys.append(quat_mul(_rest_r(scene, arm), upper))
            lower_keys.append(quat_mul(_rest_r(scene, fore), lower))
        channels.append(AnimationChannel(arm, "rotation", list(times), _align_quats(upper_keys)))
        channels.append(AnimationChannel(fore, "rotation", list(times), _align_quats(lower_keys)))
    channels.extend(_eyelid_channels(scene, times, [r[10] for r in rows]))
    clip = scene.add_animation("Extinguish", channels, replace=True)
    sync_leg_flex_to_clip(scene, "Extinguish", swivel=0.0)
    return clip


def add_fire_abilities(
    scene: SceneBuilder,
    anchors: Dict[str, Tuple[float, ...]],
    mag_builder: Callable[..., None],
) -> List[AnimationClip]:
    """Attach hidden Fire Ant ability props & both authentic 1998 clips (`StartFire`, `Extinguish`)."""
    _, hand_local = _attach_fire_mag_glass(scene, anchors, mag_builder)
    _attach_fire_spark(scene)
    _attach_fire_extinguisher_and_foam(scene)
    clips = [
        _add_start_fire(scene, hand_local),
        _add_extinguish(scene),
    ]
    add_gameplay_clips(scene, "fire")
    return clips


__all__ = ["add_fire_abilities"]
