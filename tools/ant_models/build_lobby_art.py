#!/usr/bin/env python3
"""Render crisp 384x384 transparent RGBA 3D lobby & sidebar ant artwork.

Dual-mode deterministic Blender Cycles renderer (100% original procedural 3D
ant models from `tools/ant_models/`, zero 1998 sprite reuse, zero random props):

  1. Standard Python (`python3 -m tools.ant_models.build_lobby_art`):
     - Builds 12 showcase-LOD procedural 3D ant models spanning all 6 ant classes
       and all 4 colony colors (Green, Red, Blue, Black/Obsidian-Gold) posed from
       authentic animation keyframes, prunes hidden VFX helper nodes, bakes posed
       crevice AO, and exports temporary GLBs into `/tmp/ants_lobby_glb/`
       (cleaned up automatically on exit).
     - Invokes `/Applications/Blender.app/Contents/MacOS/Blender --background`
       once to Cycles-render all requested models (Metal GPU, 2x SSAA 768x768,
       `film_transparent = True`, AgX Punchy, facing-aware 5-light studio rig,
       and exact perspective auto-framing).
     - Post-processes each render with premultiplied-alpha LANCZOS downscaling
       into crisp 384x384 RGBA PNGs under `assets/ui_3d/lobby_art/`.

  2. Inside Blender (`--blender-render`):
     - Imports each `.glb`, applies authentic colony carapace palettes & subtle
       studio clearcoat, solves exact perspective camera framing, places facing-
       aware studio lights, and writes raw 16-bit RGBA PNGs.

Usage:
  python3 -m tools.ant_models.build_lobby_art
  python3 -m tools.ant_models.build_lobby_art --only ant_worker_green_l,ant_combat_red_r
  python3 -m tools.ant_models.build_lobby_art --contact-sheet /tmp/lobby_art_sheet.png
"""
from __future__ import annotations

import argparse
import bisect
import json
import math
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

DEFAULT_OUT_DIR = REPO_ROOT / "assets" / "ui_3d" / "lobby_art"
DEFAULT_BLENDER = Path("/Applications/Blender.app/Contents/MacOS/Blender")
DEFAULT_TMP_ROOT = Path("/tmp/ants_lobby_glb")

RGB = Tuple[float, float, float]


@dataclass(frozen=True)
class LobbyArtSpec:
    """Declarative specification for one 3D ant lobby/sidebar PNG render."""

    out_name: str
    model_id: str
    team: str
    yaw_deg: float  # >0 = ant faces viewer-left; <0 = ant faces viewer-right
    pitch_deg: float = 14.0
    fill_ratio: float = 0.84
    lens_mm: float = 58.0
    exposure_bias: float = 0.0
    rim_boost: float = 1.0
    pose_clip: Optional[str] = None
    pose_time: float = 0.0
    builder_kwargs: Tuple[Tuple[str, Any], ...] = ()


# Authentic colony chitin palettes (sRGB) synced to tools/ant_models/materials.py TEAM_COLORS
# so lobby renders match live 3D colony chitin_team and team-tinted chitin_dark limbs/mandibles.
TEAM_PALETTES_SRGB: Dict[str, Dict[str, RGB]] = {
    "green": {
        "chitin_team": (0.30, 0.62, 0.42),
        "chitin_dark": (0.19, 0.44, 0.29),
    },
    "red": {
        "chitin_team": (0.68, 0.18, 0.20),
        "chitin_dark": (0.48, 0.11, 0.13),
    },
    "blue": {
        "chitin_team": (0.18, 0.44, 0.86),
        "chitin_dark": (0.12, 0.31, 0.66),
    },
    "black": {
        "chitin_team": (0.27, 0.27, 0.28),
        "chitin_dark": (0.18, 0.18, 0.20),
    },
}


# 12 crisp all-ant 3D renders: all 6 ant classes x all 4 colony colors x genuinely
# varied left/right facing directions, elevations, lenses, and dynamic poses.
LOBBY_ART_SPECS: Tuple[LobbyArtSpec, ...] = (
    LobbyArtSpec(
        out_name="ant_worker_green_l.png",
        model_id="worker",
        team="green",
        yaw_deg=32.0,
        pitch_deg=15.0,
        fill_ratio=0.85,
        lens_mm=60.0,
        pose_clip="Walk",
        pose_time=0.14,
    ),
    LobbyArtSpec(
        out_name="ant_worker_blue_r.png",
        model_id="worker",
        team="blue",
        yaw_deg=-34.0,
        pitch_deg=11.0,
        fill_ratio=0.85,
        lens_mm=58.0,
        pose_clip="Idle",
        pose_time=0.41,
    ),
    LobbyArtSpec(
        out_name="ant_combat_red_r.png",
        model_id="combat",
        team="red",
        yaw_deg=-34.0,
        pitch_deg=10.0,
        fill_ratio=0.84,
        lens_mm=56.0,
        pose_clip="Attack",
        pose_time=0.28,
    ),
    LobbyArtSpec(
        out_name="ant_combat_black_l.png",
        model_id="combat",
        team="black",
        yaw_deg=26.0,
        pitch_deg=4.0,
        fill_ratio=0.84,
        lens_mm=50.0,
        exposure_bias=0.14,
        rim_boost=1.55,
        pose_clip="Idle",
        pose_time=6.48,
    ),
    LobbyArtSpec(
        out_name="ant_thief_blue_l.png",
        model_id="thief",
        team="blue",
        yaw_deg=34.0,
        pitch_deg=15.0,
        fill_ratio=0.84,
        lens_mm=58.0,
        pose_clip="Steal",
        pose_time=0.22,
        builder_kwargs=(("gaze", 0.65),),
    ),
    LobbyArtSpec(
        out_name="ant_thief_green_r.png",
        model_id="thief",
        team="green",
        yaw_deg=-36.0,
        pitch_deg=14.0,
        fill_ratio=0.84,
        lens_mm=56.0,
        pose_clip="Steal",
        pose_time=1.40,
        builder_kwargs=(("gaze", -0.75),),
    ),
    LobbyArtSpec(
        out_name="ant_bomber_black_r.png",
        model_id="bomber",
        team="black",
        yaw_deg=-38.0,
        pitch_deg=16.0,
        fill_ratio=0.84,
        lens_mm=58.0,
        exposure_bias=0.14,
        rim_boost=1.55,
        pose_clip="PlantBomb",
        pose_time=0.36,
    ),
    LobbyArtSpec(
        out_name="ant_bomber_red_l.png",
        model_id="bomber",
        team="red",
        yaw_deg=34.0,
        pitch_deg=4.0,
        fill_ratio=0.84,
        lens_mm=52.0,
        pose_clip="Walk",
        pose_time=0.14,
    ),
    LobbyArtSpec(
        out_name="ant_swimmer_blue_r.png",
        model_id="swimmer",
        team="blue",
        yaw_deg=-32.0,
        pitch_deg=16.0,
        fill_ratio=0.86,
        lens_mm=60.0,
        pose_clip="Walk",
        pose_time=0.15,
    ),
    LobbyArtSpec(
        out_name="ant_swimmer_green_l.png",
        model_id="swimmer",
        team="green",
        yaw_deg=46.0,
        pitch_deg=12.0,
        fill_ratio=0.86,
        lens_mm=56.0,
        pose_clip="Swim",
        pose_time=0.16,
    ),
    LobbyArtSpec(
        out_name="ant_fire_red_l.png",
        model_id="fire",
        team="red",
        yaw_deg=26.0,
        pitch_deg=13.0,
        fill_ratio=0.85,
        lens_mm=58.0,
        pose_clip="Idle",
        pose_time=0.25,
        builder_kwargs=(("hold_magnifying_glass", True),),
    ),
    LobbyArtSpec(
        out_name="ant_fire_black_r.png",
        model_id="fire",
        team="black",
        yaw_deg=-32.0,
        pitch_deg=8.0,
        fill_ratio=0.85,
        lens_mm=54.0,
        exposure_bias=0.14,
        rim_boost=1.55,
        pose_clip="StartFire",
        pose_time=0.36,
        builder_kwargs=(("hold_magnifying_glass", False),),
    ),
)

SPECS_BY_STEM: Dict[str, LobbyArtSpec] = {
    Path(s.out_name).stem: s for s in LOBBY_ART_SPECS
}


def _srgb_to_linear(c: float) -> float:
    v = max(0.0, min(1.0, float(c)))
    return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4


# ---------------------------------------------------------------------------
# Stage 1 (standard Python): pose showcase 3D ant models & export temp GLBs
# ---------------------------------------------------------------------------

def _quat_slerp(
    q0: Tuple[float, ...],
    q1: Tuple[float, ...],
    alpha: float,
) -> Tuple[float, float, float, float]:
    """Shortest-arc SLERP between two glTF [x, y, z, w] quaternions."""
    x0, y0, z0, w0 = (float(q0[0]), float(q0[1]), float(q0[2]), float(q0[3]))
    x1, y1, z1, w1 = (float(q1[0]), float(q1[1]), float(q1[2]), float(q1[3]))
    dot = x0 * x1 + y0 * y1 + z0 * z1 + w0 * w1
    if dot < 0.0:
        dot = -dot
        x1, y1, z1, w1 = -x1, -y1, -z1, -w1
    if dot > 0.9995:
        x = x0 + alpha * (x1 - x0)
        y = y0 + alpha * (y1 - y0)
        z = z0 + alpha * (z1 - z0)
        w = w0 + alpha * (w1 - w0)
    else:
        theta_0 = math.acos(max(-1.0, min(1.0, dot)))
        sin_0 = math.sin(theta_0)
        s0 = math.sin((1.0 - alpha) * theta_0) / sin_0
        s1 = math.sin(alpha * theta_0) / sin_0
        x = s0 * x0 + s1 * x1
        y = s0 * y0 + s1 * y1
        z = s0 * z0 + s1 * z1
        w = s0 * w0 + s1 * w1
    norm = math.sqrt(x * x + y * y + z * z + w * w)
    if norm <= 1e-12:
        return (0.0, 0.0, 0.0, 1.0)
    return (x / norm, y / norm, z / norm, w / norm)


def _sample_channel(ch: Any, t: float) -> Tuple[float, ...]:
    """Evaluate an AnimationChannel at timestamp `t`."""
    times = ch.times
    values = ch.values
    if not times or not values:
        raise ValueError(f"Empty animation channel on {ch.target_node}.{ch.path}")
    if t <= times[0] or len(times) == 1:
        return tuple(float(v) for v in values[0])
    if t >= times[-1]:
        return tuple(float(v) for v in values[-1])

    idx = bisect.bisect_right(times, t) - 1
    idx = max(0, min(idx, len(times) - 2))
    if getattr(ch, "interpolation", "LINEAR") == "STEP":
        return tuple(float(v) for v in values[idx])

    t0, t1 = float(times[idx]), float(times[idx + 1])
    alpha = 0.0 if t1 <= t0 else (t - t0) / (t1 - t0)
    v0, v1 = values[idx], values[idx + 1]
    if ch.path == "rotation":
        return _quat_slerp(v0, v1, alpha)
    return tuple(float(a) + alpha * (float(b) - float(a)) for a, b in zip(v0, v1))


def _apply_pose_clip(scene: Any, clip_name: str, clip_time: float) -> None:
    """Bake a single timestamp from a named AnimationClip onto scene.node_transforms."""
    from tools.ant_models.mesh_core import NodeTransform

    clip = next((a for a in getattr(scene, "animations", []) if a.name == clip_name), None)
    if clip is None:
        avail = ", ".join(a.name for a in getattr(scene, "animations", []))
        raise RuntimeError(f"Pose clip {clip_name!r} not found (available: {avail})")

    for ch in clip.channels:
        val = _sample_channel(ch, float(clip_time))
        cur = scene.node_transforms.get(ch.target_node)
        if cur is None:
            cur = NodeTransform()
        else:
            cur = NodeTransform(
                translation=tuple(cur.translation),
                rotation=tuple(cur.rotation),
                scale=tuple(cur.scale),
            )
        if ch.path == "translation":
            cur.translation = (val[0], val[1], val[2])
        elif ch.path == "rotation":
            cur.rotation = (val[0], val[1], val[2], val[3])
        elif ch.path == "scale":
            cur.scale = (val[0], val[1], val[2])
        scene.node_transforms[ch.target_node] = cur


def _prune_hidden_scene_nodes(scene: Any) -> None:
    """Drop zero-scale helper/stashed nodes and runtime-conditional weather_* gear before AO bake & GLB export."""
    import numpy as np

    hidden: List[str] = []
    for node_name in list(scene.nodes.keys()):
        if node_name.startswith("weather_"):
            hidden.append(node_name)
            continue
        mat = scene.get_world_matrix(node_name)
        if mat is None:
            continue
        col_scales = np.linalg.norm(mat[:3, :3], axis=0)
        if float(col_scales.min()) < 0.005:
            hidden.append(node_name)
    for node_name in hidden:
        scene.nodes.pop(node_name, None)


def _build_scene_for_spec(spec: LobbyArtSpec):
    from tools.ant_models.build_all import _load_ant_builder
    from tools.ant_models.mesh_core import bake_scene_ao, lod_profile

    builder = _load_ant_builder(spec.model_id)
    if builder is None:
        raise RuntimeError(f"Ant builder not found for {spec.model_id!r}")

    kwargs = dict(spec.builder_kwargs)
    with lod_profile("showcase"):
        result = builder(**kwargs)
    scene = result[0] if isinstance(result, tuple) else result

    if spec.pose_clip is not None:
        _apply_pose_clip(scene, spec.pose_clip, spec.pose_time)

    _prune_hidden_scene_nodes(scene)
    bake_scene_ao(scene)

    # Strip animations so Blender renders the exact baked static hero pose.
    if hasattr(scene, "animations"):
        scene.animations.clear()
    return scene


def _export_temp_glbs(specs: Sequence[LobbyArtSpec], work_dir: Path) -> Path:
    from tools.ant_models.gltf_writer import write_glb

    work_dir.mkdir(parents=True, exist_ok=True)
    jobs: List[Dict[str, Any]] = []
    for spec in specs:
        stem = Path(spec.out_name).stem
        scene = _build_scene_for_spec(spec)
        glb_path = work_dir / f"{stem}.glb"
        raw_png = work_dir / f"{stem}_raw.png"
        write_glb(scene, str(glb_path))
        jobs.append({
            "out_name": spec.out_name,
            "stem": stem,
            "model_id": spec.model_id,
            "team": spec.team,
            "yaw_deg": spec.yaw_deg,
            "pitch_deg": spec.pitch_deg,
            "fill_ratio": spec.fill_ratio,
            "lens_mm": spec.lens_mm,
            "exposure_bias": spec.exposure_bias,
            "rim_boost": spec.rim_boost,
            "pose_clip": spec.pose_clip,
            "pose_time": spec.pose_time,
            "glb_path": str(glb_path),
            "raw_png": str(raw_png),
        })

    manifest_path = work_dir / "render_jobs.json"
    manifest_path.write_text(json.dumps({"jobs": jobs}, indent=2), encoding="utf-8")
    return manifest_path


# ---------------------------------------------------------------------------
# Stage 2 (inside Blender Cycles): import GLB, team-tint, frame, light, render
# ---------------------------------------------------------------------------

def _blender_configure_cycles(bpy_mod, render_size: int, samples: int) -> None:
    sc = bpy_mod.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples = int(samples)
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.015
    sc.cycles.use_denoising = True
    sc.cycles.seed = 20260401
    sc.cycles.max_bounces = 8
    sc.cycles.diffuse_bounces = 4
    sc.cycles.glossy_bounces = 4
    sc.cycles.transmission_bounces = 6
    sc.cycles.transparent_max_bounces = 8

    try:
        prefs = bpy_mod.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        has_metal = any(d.type == "METAL" for d in prefs.devices)
        for d in prefs.devices:
            d.use = d.type == "METAL"
        sc.cycles.device = "GPU" if has_metal else "CPU"
    except Exception:
        sc.cycles.device = "CPU"

    sc.render.resolution_x = int(render_size)
    sc.render.resolution_y = int(render_size)
    sc.render.resolution_percentage = 100
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    sc.render.image_settings.color_depth = "16"

    try:
        sc.view_settings.view_transform = "AgX"
        sc.view_settings.look = "AgX - Punchy"
    except Exception:
        sc.view_settings.view_transform = "Filmic"
        sc.view_settings.look = "Medium High Contrast"


def _blender_setup_studio_world(bpy_mod) -> None:
    sc = bpy_mod.context.scene
    world = bpy_mod.data.worlds.new("LobbyArtStudioWorld")
    sc.world = world
    world.use_nodes = True
    nt = world.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputWorld")
    bg = nt.nodes.new("ShaderNodeBackground")
    bg.inputs["Strength"].default_value = 0.28
    tc = nt.nodes.new("ShaderNodeTexCoord")
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    elems = ramp.color_ramp.elements
    elems[0].position, elems[0].color = 0.0, (0.14, 0.12, 0.10, 1.0)
    elems.new(0.46).color = (0.36, 0.42, 0.50, 1.0)
    elems[2].position, elems[2].color = 0.88, (0.86, 0.90, 0.96, 1.0)
    nt.links.new(tc.outputs["Generated"], sep.inputs["Vector"])
    nt.links.new(sep.outputs["Z"], ramp.inputs["Fac"])
    nt.links.new(ramp.outputs["Color"], bg.inputs["Color"])
    nt.links.new(bg.outputs["Background"], out.inputs["Surface"])


def _blender_set_material_base_factor(mat, linear_rgb: RGB) -> None:
    if not mat.use_nodes or mat.node_tree is None:
        return
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return
    bc_in = bsdf.inputs.get("Base Color")
    if bc_in is None:
        return
    rgba = (linear_rgb[0], linear_rgb[1], linear_rgb[2], 1.0)
    if not bc_in.is_linked:
        bc_in.default_value = rgba
        return
    src_node = bc_in.links[0].from_node
    if src_node.type == "MIX":
        for inp in src_node.inputs:
            if inp.type == "RGBA" and not inp.is_linked:
                inp.default_value = rgba
                return
        mul = nt.nodes.new("ShaderNodeMix")
        mul.data_type = "RGBA"
        mul.blend_type = "MULTIPLY"
        mul.inputs["Factor"].default_value = 1.0
        nt.links.new(bc_in.links[0].from_socket, mul.inputs[6])
        mul.inputs[7].default_value = rgba
        nt.links.new(mul.outputs[2], bc_in)


def _blender_polish_materials(bpy_mod, team: Optional[str]) -> None:
    palette = TEAM_PALETTES_SRGB.get(team) if team else None

    for mat in bpy_mod.data.materials:
        if not mat.use_nodes or mat.node_tree is None:
            continue
        nt = mat.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        out = next((n for n in nt.nodes if n.type == "OUTPUT_MATERIAL"), None)
        if bsdf is None or out is None:
            continue

        base_name = mat.name.split(".")[0]

        if palette is not None and base_name in palette:
            srgb = palette[base_name]
            lin = (_srgb_to_linear(srgb[0]), _srgb_to_linear(srgb[1]), _srgb_to_linear(srgb[2]))
            _blender_set_material_base_factor(mat, lin)

        if base_name in ("chitin_team", "chitin_dark"):
            # Glossy carapace clearcoat gives obsidian-black and vibrant colonies crisp studio pop.
            if "Coat Weight" in bsdf.inputs:
                bsdf.inputs["Coat Weight"].default_value = 0.44 if team == "black" else 0.28
            if "Coat Roughness" in bsdf.inputs:
                bsdf.inputs["Coat Roughness"].default_value = 0.14 if team == "black" else 0.21
            if "Specular IOR Level" in bsdf.inputs:
                bsdf.inputs["Specular IOR Level"].default_value = 0.68 if team == "black" else 0.55

        elif base_name in ("gear_gold_metal", "gear_brass_trim"):
            if "Coat Weight" in bsdf.inputs:
                bsdf.inputs["Coat Weight"].default_value = 0.24
            if "Coat Roughness" in bsdf.inputs:
                bsdf.inputs["Coat Roughness"].default_value = 0.12

        elif base_name == "eye_catchlight":
            if "Emission Color" in bsdf.inputs:
                bsdf.inputs["Emission Color"].default_value = (1.0, 0.99, 0.97, 1.0)
            if "Emission Strength" in bsdf.inputs:
                bsdf.inputs["Emission Strength"].default_value = 2.0

        elif base_name in ("glass_clear", "glass_tinted"):
            # Let shadow rays pass cleanly through goggles, scuba masks, and magnifying lenses
            # so eyes behind the lens remain bright and expressive.
            if base_name == "glass_tinted":
                alpha_in = bsdf.inputs.get("Alpha")
                if alpha_in is not None:
                    if alpha_in.is_linked and alpha_in.links[0].from_node.type == "MATH":
                        mnode = alpha_in.links[0].from_node
                        for inp in mnode.inputs:
                            if not inp.is_linked:
                                inp.default_value = 0.34
                                break
                    elif not alpha_in.is_linked:
                        alpha_in.default_value = 0.34
            if "Coat Weight" in bsdf.inputs:
                bsdf.inputs["Coat Weight"].default_value = 0.55
            if "Coat Roughness" in bsdf.inputs:
                bsdf.inputs["Coat Roughness"].default_value = 0.04
            lp = nt.nodes.new("ShaderNodeLightPath")
            transp = nt.nodes.new("ShaderNodeBsdfTransparent")
            mix_sh = nt.nodes.new("ShaderNodeMixShader")
            nt.links.new(lp.outputs["Is Shadow Ray"], mix_sh.inputs["Fac"])
            nt.links.new(bsdf.outputs["BSDF"], mix_sh.inputs[1])
            nt.links.new(transp.outputs["BSDF"], mix_sh.inputs[2])
            nt.links.new(mix_sh.outputs["Shader"], out.inputs["Surface"])


def _blender_is_weather_obj(obj) -> bool:
    cur = obj
    while cur is not None:
        if cur.name.lower().startswith("weather_"):
            return True
        cur = cur.parent
    return False


def _blender_prune_hidden_nodes(bpy_mod) -> None:
    """Remove any residual hidden helper meshes (scale < 0.005) or runtime weather_* gear."""
    bpy_mod.context.view_layer.update()
    to_remove = []
    for obj in list(bpy_mod.data.objects):
        s = obj.matrix_world.to_scale()
        if _blender_is_weather_obj(obj) or min(abs(s.x), abs(s.y), abs(s.z)) < 0.005:
            to_remove.append(obj)
    for obj in to_remove:
        bpy_mod.data.objects.remove(obj, do_unlink=True)
    bpy_mod.context.view_layer.update()


def _blender_collect_world_vertices(bpy_mod):
    """Collect all visible evaluated mesh vertices in Blender world space as (N, 3) float64."""
    import numpy as np

    depsgraph = bpy_mod.context.evaluated_depsgraph_get()
    chunks = []
    for obj in bpy_mod.data.objects:
        if obj.type != "MESH" or obj.hide_render:
            continue
        eval_obj = obj.evaluated_get(depsgraph)
        mesh = eval_obj.to_mesh()
        try:
            n_verts = len(mesh.vertices)
            if n_verts == 0:
                continue
            co = np.empty(n_verts * 3, dtype=np.float64)
            mesh.vertices.foreach_get("co", co)
            pts = co.reshape(n_verts, 3)
            mat = np.array(eval_obj.matrix_world, dtype=np.float64)
            world_pts = pts @ mat[:3, :3].T + mat[:3, 3]
            chunks.append(world_pts)
        finally:
            eval_obj.to_mesh_clear()

    if not chunks:
        raise RuntimeError("No visible mesh geometry found after GLB import")
    return np.concatenate(chunks, axis=0)


def _blender_solve_camera_frame(
    verts_world,
    *,
    yaw_deg: float,
    pitch_deg: float,
    lens_mm: float,
    fill_ratio: float,
):
    """Solve perspective camera position & look target for exact screen-space framing."""
    import numpy as np

    yaw = math.radians(yaw_deg)
    pitch = math.radians(pitch_deg)
    # glTF +Z front maps to Blender -Y front:
    #   yaw_deg > 0 places camera on +X (ant's left)  -> ant faces viewer-left
    #   yaw_deg < 0 places camera on -X (ant's right) -> ant faces viewer-right
    cam_dir = np.array([
        math.sin(yaw) * math.cos(pitch),
        -math.cos(yaw) * math.cos(pitch),
        math.sin(pitch),
    ], dtype=np.float64)
    cam_dir /= np.linalg.norm(cam_dir)

    fwd = -cam_dir
    world_up = np.array([0.0, 0.0, 1.0], dtype=np.float64)
    right = np.cross(fwd, world_up)
    if np.linalg.norm(right) < 1e-6:
        right = np.array([1.0, 0.0, 0.0], dtype=np.float64)
    else:
        right /= np.linalg.norm(right)
    up = np.cross(right, fwd)
    up /= np.linalg.norm(up)

    tan_half = 18.0 / float(lens_mm)  # 36mm square sensor
    vmin = verts_world.min(axis=0)
    vmax = verts_world.max(axis=0)
    target = 0.5 * (vmin + vmax)
    radius = max(0.05, 0.5 * float(np.linalg.norm(vmax - vmin)))
    dist = radius / max(0.08, math.sin(math.atan(tan_half))) * 1.35

    for _ in range(10):
        cam_pos = target + cam_dir * dist
        rel = verts_world - cam_pos
        z = rel @ fwd
        min_z = float(z.min())
        if min_z <= 0.05:
            dist += (0.25 - min_z)
            continue
        x_ndc = (rel @ right) / (z * tan_half)
        y_ndc = (rel @ up) / (z * tan_half)
        x_min, x_max = float(x_ndc.min()), float(x_ndc.max())
        y_min, y_max = float(y_ndc.min()), float(y_ndc.max())
        cx = 0.5 * (x_min + x_max)
        cy = 0.5 * (y_min + y_max)
        span = max(x_max - x_min, y_max - y_min, 1e-4)

        eff_z = max(0.1, float(np.median(z)))
        target = target + (cx * right + cy * up) * (eff_z * tan_half)
        dist *= span / (2.0 * float(fill_ratio))

    cam_pos = target + cam_dir * dist
    return cam_pos, target, right, up, cam_dir, dist, radius


def _blender_add_area_light(
    bpy_mod,
    name: str,
    location: Sequence[float],
    target: Sequence[float],
    *,
    energy: float,
    color: RGB,
    size: float,
    size_y: Optional[float] = None,
) -> None:
    from mathutils import Vector

    ldata = bpy_mod.data.lights.new(name=name, type="AREA")
    ldata.energy = float(energy)
    ldata.color = color
    if size_y is not None:
        ldata.shape = "RECTANGLE"
        ldata.size = float(size)
        ldata.size_y = float(size_y)
    else:
        ldata.shape = "DISK"
        ldata.size = float(size)
    lobj = bpy_mod.data.objects.new(name=name, object_data=ldata)
    bpy_mod.context.collection.objects.link(lobj)
    loc = Vector(location)
    tgt = Vector(target)
    lobj.location = loc
    lobj.rotation_euler = (tgt - loc).to_track_quat("-Z", "Y").to_euler()


def _blender_setup_studio_lights(
    bpy_mod,
    target,
    right,
    up,
    cam_dir,
    radius: float,
    *,
    yaw_deg: float = 0.0,
    team: Optional[str] = None,
    rim_boost: float = 1.0,
) -> None:
    """Place a facing-aware, scale-invariant 5-light sculptural studio rig."""
    s = max(0.35, float(radius) * 5.2)
    e_scale = (s / 2.6) ** 2
    # Key on the side the ant faces (-1 = viewer-left when yaw>=0; +1 = viewer-right when yaw<0)
    face_side = -1.0 if float(yaw_deg) >= 0.0 else 1.0
    is_obsidian = team == "black"

    def _pt(rx: float, dy: float, uz: float):
        p = target + (rx * right + dy * cam_dir + uz * up) * s
        return (float(p[0]), float(p[1]), float(p[2]))

    tgt = (float(target[0]), float(target[1]), float(target[2]))

    # 1. Warm Hero Key (facing side) — illuminates face, eyes, and front armor cleanly
    _blender_add_area_light(
        bpy_mod,
        "StudioKey",
        _pt(face_side * 0.74, 0.72, 0.80),
        tgt,
        energy=435.0 * e_scale,
        color=(1.0, 0.95, 0.87),
        size=0.44 * s,
    )
    # 2. Cool Sky Fill (opposite side) — soft cool lift on shadow side
    _blender_add_area_light(
        bpy_mod,
        "StudioCoolFill",
        _pt(-face_side * 0.88, 0.62, 0.30),
        tgt,
        energy=145.0 * e_scale,
        color=(0.74, 0.87, 1.0),
        size=0.84 * s,
    )
    # 3. Warm Crown Rim (upper back, opposite face side) — golden edge separation
    _blender_add_area_light(
        bpy_mod,
        "StudioWarmRim",
        _pt(-face_side * 0.68, -0.78, 0.72),
        tgt,
        energy=420.0 * e_scale * rim_boost,
        color=(1.0, 0.91, 0.72) if is_obsidian else (1.0, 0.96, 0.86),
        size=0.95 * s,
        size_y=0.38 * s,
    )
    # 4. Crisp Cool Edge Rim (back, face side) — counter-rim defining front silhouette
    _blender_add_area_light(
        bpy_mod,
        "StudioCoolRim",
        _pt(face_side * 0.82, -0.68, 0.36),
        tgt,
        energy=260.0 * e_scale * rim_boost,
        color=(0.82, 0.92, 1.0),
        size=0.82 * s,
        size_y=0.36 * s,
    )
    # 5. Soft Warm Ground Bounce (lower front) — keeps undersides sculptural
    _blender_add_area_light(
        bpy_mod,
        "StudioBounce",
        _pt(face_side * 0.08, 0.64, -0.88),
        tgt,
        energy=115.0 * e_scale,
        color=(1.0, 0.90, 0.76),
        size=0.95 * s,
    )


def _blender_render_all_jobs(manifest_path: Path, render_size: int, samples: int) -> None:
    import bpy
    from mathutils import Vector

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    jobs = manifest["jobs"]

    for idx, job in enumerate(jobs, start=1):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        _blender_configure_cycles(bpy, render_size=render_size, samples=samples)
        _blender_setup_studio_world(bpy)
        bpy.context.scene.view_settings.exposure = 0.08 + float(job.get("exposure_bias", 0.0))

        bpy.ops.import_scene.gltf(filepath=str(job["glb_path"]))
        _blender_prune_hidden_nodes(bpy)
        _blender_polish_materials(bpy, job.get("team"))

        verts = _blender_collect_world_vertices(bpy)
        cam_pos, target, right, up, cam_dir, dist, radius = _blender_solve_camera_frame(
            verts,
            yaw_deg=float(job["yaw_deg"]),
            pitch_deg=float(job["pitch_deg"]),
            lens_mm=float(job["lens_mm"]),
            fill_ratio=float(job["fill_ratio"]),
        )

        _blender_setup_studio_lights(
            bpy,
            target,
            right,
            up,
            cam_dir,
            radius,
            yaw_deg=float(job["yaw_deg"]),
            team=job.get("team"),
            rim_boost=float(job.get("rim_boost", 1.0)),
        )

        cam_data = bpy.data.cameras.new("HeroCam")
        cam_data.lens = float(job["lens_mm"])
        cam_data.sensor_width = 36.0
        cam_data.sensor_fit = "HORIZONTAL"
        cam_data.clip_start = max(0.01, dist * 0.02)
        cam_data.clip_end = max(100.0, dist * 20.0)
        cam_obj = bpy.data.objects.new("HeroCam", cam_data)
        bpy.context.collection.objects.link(cam_obj)
        cpos = Vector((float(cam_pos[0]), float(cam_pos[1]), float(cam_pos[2])))
        ctgt = Vector((float(target[0]), float(target[1]), float(target[2])))
        cam_obj.location = cpos
        cam_obj.rotation_euler = (ctgt - cpos).to_track_quat("-Z", "Y").to_euler()
        bpy.context.scene.camera = cam_obj

        bpy.context.scene.render.filepath = str(job["raw_png"])
        print(
            f"[blender {idx}/{len(jobs)}] Rendering {job['out_name']} "
            f"(model={job['model_id']}, team={job.get('team')}, "
            f"pose={job.get('pose_clip') or 'rest'}, "
            f"yaw={job['yaw_deg']}, pitch={job['pitch_deg']}, dist={dist:.3f})",
            flush=True,
        )
        bpy.ops.render.render(write_still=True)


# ---------------------------------------------------------------------------
# Stage 3 (standard Python): premultiplied SSAA -> optimized 384x384 RGBA PNG
# ---------------------------------------------------------------------------

def _premul_resize_u8(img, size: Tuple[int, int]):
    """Resize RGBA image with premultiplied-alpha LANCZOS (zero edge haloing)."""
    import numpy as np
    from PIL import Image

    arr = np.asarray(img.convert("RGBA"), dtype=np.float32) / 255.0
    pm = np.concatenate([arr[:, :, :3] * arr[:, :, 3:4], arr[:, :, 3:4]], axis=2)
    pm_img = Image.fromarray(np.clip(pm * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="RGBA")
    sm = np.asarray(pm_img.resize(size, Image.Resampling.LANCZOS), dtype=np.float32) / 255.0
    a = sm[:, :, 3:4]
    rgb = np.where(a > 1e-4, np.clip(sm[:, :, :3] / np.maximum(a, 1e-4), 0.0, 1.0), 0.0)
    u8 = np.clip(np.concatenate([rgb, a], axis=2) * 255.0 + 0.5, 0, 255).astype(np.uint8)
    u8[:, :, 3] = np.where(u8[:, :, 3] <= 2, 0, u8[:, :, 3])
    u8[u8[:, :, 3] == 0, :3] = 0
    return u8


def _postprocess_render(
    raw_png: Path,
    out_png: Path,
    *,
    output_size: int = 384,
    max_bytes: int = 148_000,
) -> Dict[str, Any]:
    import numpy as np
    from PIL import Image

    master = Image.open(raw_png).convert("RGBA")
    u8 = _premul_resize_u8(master, (output_size, output_size))

    alpha = u8[:, :, 3]
    ys, xs = np.nonzero(alpha > 8)
    if len(xs) == 0 or len(ys) == 0:
        raise RuntimeError(f"Rendered image is completely transparent: {raw_png}")

    fill_w = float(xs.max() - xs.min() + 1) / float(output_size)
    fill_h = float(ys.max() - ys.min() + 1) / float(output_size)

    out_png.parent.mkdir(parents=True, exist_ok=True)
    img_out = Image.fromarray(u8, mode="RGBA")
    img_out.save(out_png, format="PNG", optimize=True, compress_level=9)

    for rgb_step, a_step in ((2, 1), (3, 1), (4, 2)):
        if out_png.stat().st_size <= max_bytes:
            break
        q = u8.copy()
        q[:, :, :3] = np.clip(np.round(q[:, :, :3] / rgb_step) * rgb_step, 0, 255).astype(np.uint8)
        if a_step > 1:
            q[:, :, 3] = np.clip(np.round(q[:, :, 3] / a_step) * a_step, 0, 255).astype(np.uint8)
        q[q[:, :, 3] == 0, :3] = 0
        img_out = Image.fromarray(q, mode="RGBA")
        img_out.save(out_png, format="PNG", optimize=True, compress_level=9)

    return {
        "path": out_png,
        "width": output_size,
        "height": output_size,
        "bytes": out_png.stat().st_size,
        "fill_w": fill_w,
        "fill_h": fill_h,
        "max_fill": max(fill_w, fill_h),
    }


def _write_contact_sheet(png_paths: Sequence[Path], sheet_path: Path) -> None:
    """Write dark & light theme 4-column contact sheet for visual verification."""
    from PIL import Image, ImageDraw

    if not png_paths:
        return
    tile = 240
    pad = 14
    cols = 4 if len(png_paths) >= 4 else len(png_paths)
    rows_per_theme = (len(png_paths) + cols - 1) // cols
    sheet_w = cols * (tile + pad) + pad
    half_h = rows_per_theme * (tile + pad + 22) + pad + 28
    sheet = Image.new("RGB", (sheet_w, half_h * 2), (24, 27, 34))
    draw = ImageDraw.Draw(sheet)

    themes = (
        ("Dark Lobby Theme (#1A1E28)", (26, 30, 40), (36, 42, 56), (225, 232, 245), 0),
        ("Light Lobby Theme (#EAE6DC)", (234, 230, 220), (246, 243, 236), (34, 38, 46), half_h),
    )
    for title, bg_rgb, card_rgb, text_rgb, y_off in themes:
        draw.rectangle((0, y_off, sheet_w - 1, y_off + half_h - 1), fill=bg_rgb)
        draw.text((pad, y_off + 8), title, fill=text_rgb)
        for idx, p in enumerate(png_paths):
            r = idx // cols
            c = idx % cols
            x0 = pad + c * (tile + pad)
            y0 = y_off + 28 + pad + r * (tile + pad + 22)
            draw.rounded_rectangle((x0, y0, x0 + tile, y0 + tile), radius=14, fill=card_rgb)
            im = Image.open(p).convert("RGBA").resize((tile, tile), Image.Resampling.LANCZOS)
            card = Image.new("RGBA", (tile, tile), card_rgb + (255,))
            comp = Image.alpha_composite(card, im).convert("RGB")
            sheet.paste(comp, (x0, y0))
            draw.text((x0 + 6, y0 + tile + 4), p.stem, fill=text_rgb)

    sheet_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(sheet_path, format="PNG", optimize=True)


def build_lobby_art(
    out_dir: Path = DEFAULT_OUT_DIR,
    *,
    only: Optional[Sequence[str]] = None,
    blender_bin: Path = DEFAULT_BLENDER,
    render_size: int = 768,
    output_size: int = 384,
    samples: int = 80,
    keep_tmp: bool = False,
    contact_sheet: Optional[Path] = None,
) -> List[Dict[str, Any]]:
    """Build temporary GLBs, render in Blender Cycles, and write 384x384 RGBA PNGs."""
    if not blender_bin.is_file():
        found = shutil.which("blender")
        if not found:
            raise FileNotFoundError(f"Blender executable not found at {blender_bin} or on PATH")
        blender_bin = Path(found)

    if only:
        specs: List[LobbyArtSpec] = []
        for tok in only:
            for item in str(tok).split(","):
                key = Path(item.strip()).stem
                if not key:
                    continue
                if key not in SPECS_BY_STEM:
                    raise ValueError(
                        f"Unknown lobby art item {key!r}; valid: {', '.join(SPECS_BY_STEM)}"
                    )
                specs.append(SPECS_BY_STEM[key])
    else:
        specs = list(LOBBY_ART_SPECS)

    DEFAULT_TMP_ROOT.mkdir(parents=True, exist_ok=True)
    work_dir = Path(tempfile.mkdtemp(prefix="run_", dir=str(DEFAULT_TMP_ROOT)))
    try:
        manifest_path = _export_temp_glbs(specs, work_dir)
        cmd = [
            str(blender_bin),
            "--background",
            "--factory-startup",
            "--python",
            str(Path(__file__).resolve()),
            "--",
            "--blender-render",
            "--manifest",
            str(manifest_path),
            "--render-size",
            str(render_size),
            "--samples",
            str(samples),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(
                f"Blender render failed (code {res.returncode}):\n"
                f"STDOUT:\n{res.stdout[-2000:]}\nSTDERR:\n{res.stderr[-2000:]}"
            )

        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        results: List[Dict[str, Any]] = []
        for job in manifest["jobs"]:
            raw_png = Path(job["raw_png"])
            if not raw_png.is_file():
                raise RuntimeError(f"Expected rendered PNG missing: {raw_png}")
            out_png = out_dir / str(job["out_name"])
            info = _postprocess_render(raw_png, out_png, output_size=output_size)
            results.append(info)
            print(
                f"  [ok] {out_png.name:24s} {info['width']}x{info['height']} RGBA "
                f"({info['bytes']:7,d} B, fill={info['fill_w']*100:4.1f}%x{info['fill_h']*100:4.1f}%)"
            )

        if not only and out_dir.is_dir():
            expected_names = {s.out_name for s in LOBBY_ART_SPECS}
            for stale in sorted(out_dir.glob("*.png")):
                if stale.name not in expected_names:
                    stale.unlink()
                    print(f"  [rm] removed stale asset {stale.name}")

        if contact_sheet is not None:
            _write_contact_sheet([r["path"] for r in results], contact_sheet)
            print(f"  [ok] contact sheet -> {contact_sheet}")

        return results
    finally:
        if not keep_tmp:
            shutil.rmtree(work_dir, ignore_errors=True)
            try:
                if DEFAULT_TMP_ROOT.is_dir() and not any(DEFAULT_TMP_ROOT.iterdir()):
                    DEFAULT_TMP_ROOT.rmdir()
            except OSError:
                pass


def _parse_args(argv: Sequence[str]) -> argparse.Namespace:
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    p = argparse.ArgumentParser(
        description="Render 384x384 transparent RGBA 3D lobby & sidebar ant art PNGs."
    )
    p.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    p.add_argument("--only", nargs="*", default=None, help="Subset of stems to render (comma-separated)")
    p.add_argument("--blender", type=Path, default=DEFAULT_BLENDER)
    p.add_argument("--render-size", type=int, default=768)
    p.add_argument("--output-size", type=int, default=384)
    p.add_argument("--samples", type=int, default=80)
    p.add_argument("--keep-tmp", action="store_true")
    p.add_argument("--contact-sheet", type=Path, default=None)
    p.add_argument("--blender-render", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--manifest", type=Path, default=None, help=argparse.SUPPRESS)
    return p.parse_args(list(argv))


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    if args.blender_render:
        assert args.manifest is not None
        _blender_render_all_jobs(args.manifest, args.render_size, args.samples)
        return 0

    results = build_lobby_art(
        out_dir=args.out_dir,
        only=args.only,
        blender_bin=args.blender,
        render_size=args.render_size,
        output_size=args.output_size,
        samples=args.samples,
        keep_tmp=args.keep_tmp,
        contact_sheet=args.contact_sheet,
    )
    print(f"Rendered {len(results)} 3D all-ant lobby art PNG(s) into {args.out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
