"""Build the grungy, dirt-rolled 3D `ants!` title logo with a pure cookie-cutter ant `'n'`.

Dual-mode deterministic generator (100% original 3D assets, zero 1998 sprite reuse):
  1. Run under standard Python (`python3 -m tools.ant_models.build_ants_logo`):
     - Invokes Blender Cycles (transparent film, fixed seed) running this same
       module's `--blender-render` stage to sculpt voxel-distressed, chipped,
       rolled-in-the-dirt 3D `ants!` letters, Boolean-carve a pure cookie-cutter
       ant stencil (segmented body, curved clubbed antennae, twin inward-hooking
       mandible pincers, 6 articulated bent insect legs, pinched waist, plump
       abdomen, and carved dirty-letter eye rings with punched-through pupil
       holes) straight through the chunky `'n'` block, and scatter
       sculpted 3D soil crumbs & grit specks.
     - Post-processes the render with >=4x SSAA, tight grounded drop shadow, alpha
       crop, and writes `assets/ui_3d/ants_logo.png` (~960 px wide, <= 240 KB).
  2. Run inside Blender (`blender --background --factory-startup --python ... --
     --blender-render ...`): builds the 3D scene and renders the raw RGBA PNG.
"""
from __future__ import annotations

import argparse
import math
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

DEFAULT_OUT = REPO_ROOT / "assets" / "ui_3d" / "ants_logo.png"
DEFAULT_BLENDER = Path("/Applications/Blender.app/Contents/MacOS/Blender")

LETTER_N_LOC = (-0.68, 0.05, 0.00)
LETTER_N_EXTRUDE = 0.25
LETTER_N_BEVEL = 0.034
CAM_POS = (-0.34, -8.95, 1.25)
CAM_TARGET = (0.14, 0.02, 0.65)

PointSpec = Tuple[float, float, str]  # (x, z, handle_type: "AUTO" or "VECTOR")


def _letter_splines() -> Dict[str, List[List[PointSpec]]]:
    """Return bold, chunky closed 2D Bezier contours in local (x, z) space.

    `'n'` starts as a SOLID chunky lowercase `'n'` slab so our real 3D Boolean
    DIFFERENCE cookie-cutter punches the entire 6-legged ant silhouette (with
    curved mandible pincers, carved eye rings, and punched pupils) straight
    through the weathered dirty block!
    """
    # Lowercase 'a': bold double-story block letter with wide open upper-left throat.
    a_outer: List[PointSpec] = [
        (-0.44, 0.90, "AUTO"), (-0.31, 1.07, "AUTO"), (-0.08, 1.14, "AUTO"), (0.18, 1.11, "AUTO"),
        (0.39, 0.95, "AUTO"), (0.44, 0.65, "AUTO"), (0.44, 0.24, "AUTO"), (0.50, 0.03, "VECTOR"),
        (0.22, -0.01, "VECTOR"), (0.16, 0.11, "AUTO"), (0.01, -0.02, "AUTO"), (-0.27, -0.02, "AUTO"),
        (-0.47, 0.14, "AUTO"), (-0.48, 0.39, "AUTO"), (-0.34, 0.54, "AUTO"), (-0.06, 0.59, "AUTO"),
        (0.15, 0.58, "AUTO"), (0.15, 0.81, "AUTO"), (0.02, 0.90, "AUTO"), (-0.14, 0.88, "AUTO"),
        (-0.26, 0.80, "VECTOR"), (-0.42, 0.78, "VECTOR"),
    ]
    a_hole: List[PointSpec] = [
        (0.13, 0.18, "AUTO"), (0.13, 0.40, "AUTO"), (-0.04, 0.42, "AUTO"),
        (-0.20, 0.35, "AUTO"), (-0.20, 0.22, "AUTO"), (-0.04, 0.15, "AUTO"),
    ]

    # Lowercase 'n': SOLID chunky block slab (`X: -0.70..+0.70`, `Z: 0..1.28`) with sturdy
    # top-left stem spur and tall thick crown bridging solidly above both carved antennae!
    n_solid_outer: List[PointSpec] = [
        (-0.70, 0.00, "VECTOR"), (-0.70, 1.21, "VECTOR"), (-0.42, 1.23, "VECTOR"),
        (-0.33, 1.18, "AUTO"), (-0.13, 1.25, "AUTO"), (0.16, 1.29, "AUTO"),
        (0.47, 1.22, "AUTO"), (0.66, 0.98, "AUTO"), (0.70, 0.58, "AUTO"),
        (0.70, 0.00, "VECTOR"),
    ]

    # Lowercase 't': chunky sturdy ascender, smooth filleted crossbar junctions, bold foot.
    t_outer: List[PointSpec] = [
        (-0.16, 1.35, "VECTOR"), (0.16, 1.35, "VECTOR"), (0.16, 1.08, "AUTO"), (0.20, 1.04, "AUTO"),
        (0.39, 1.04, "VECTOR"), (0.39, 0.80, "VECTOR"), (0.20, 0.80, "AUTO"), (0.16, 0.76, "AUTO"),
        (0.16, 0.29, "AUTO"), (0.23, 0.22, "AUTO"), (0.38, 0.23, "VECTOR"), (0.39, 0.02, "VECTOR"),
        (0.18, -0.02, "AUTO"), (-0.05, 0.00, "AUTO"), (-0.16, 0.16, "AUTO"), (-0.16, 0.76, "AUTO"),
        (-0.20, 0.80, "AUTO"), (-0.37, 0.80, "VECTOR"), (-0.37, 1.04, "VECTOR"), (-0.20, 1.04, "AUTO"),
        (-0.16, 1.08, "AUTO"),
    ]

    # Lowercase 's': chunky energetic S with bold stroke weight and clean open counters.
    s_outer: List[PointSpec] = [
        (0.38, 0.92, "VECTOR"), (0.23, 1.10, "AUTO"), (-0.04, 1.15, "AUTO"), (-0.31, 1.06, "AUTO"),
        (-0.44, 0.85, "AUTO"), (-0.40, 0.61, "AUTO"), (-0.18, 0.48, "AUTO"), (0.06, 0.41, "AUTO"),
        (0.16, 0.32, "AUTO"), (0.12, 0.21, "AUTO"), (-0.04, 0.18, "AUTO"), (-0.23, 0.22, "AUTO"),
        (-0.35, 0.31, "VECTOR"), (-0.46, 0.12, "VECTOR"), (-0.25, -0.02, "AUTO"), (0.07, -0.03, "AUTO"),
        (0.34, 0.08, "AUTO"), (0.45, 0.28, "AUTO"), (0.42, 0.52, "AUTO"), (0.23, 0.66, "AUTO"),
        (-0.04, 0.72, "AUTO"), (-0.15, 0.80, "AUTO"), (-0.13, 0.90, "AUTO"), (0.02, 0.92, "AUTO"),
        (0.18, 0.87, "AUTO"), (0.27, 0.77, "VECTOR"),
    ]

    # Exclamation '!': chunky rough teardrop stem with clean air gap above plump dot.
    bang_stem: List[PointSpec] = [
        (0.00, 0.55, "AUTO"), (0.09, 0.74, "AUTO"), (0.22, 1.04, "AUTO"), (0.28, 1.29, "AUTO"),
        (0.19, 1.47, "AUTO"), (0.00, 1.54, "AUTO"), (-0.19, 1.47, "AUTO"), (-0.28, 1.29, "AUTO"),
        (-0.22, 1.04, "AUTO"), (-0.09, 0.74, "AUTO"),
    ]
    bang_dot: List[PointSpec] = [
        (0.00, -0.02, "AUTO"), (0.15, 0.01, "AUTO"), (0.21, 0.12, "AUTO"), (0.19, 0.25, "AUTO"),
        (0.09, 0.33, "AUTO"), (-0.09, 0.33, "AUTO"), (-0.19, 0.25, "AUTO"), (-0.21, 0.12, "AUTO"),
        (-0.15, 0.01, "AUTO"),
    ]

    return {
        "a": [a_outer, a_hole],
        "n": [n_solid_outer],
        "t": [t_outer],
        "s": [s_outer],
        "bang_stem": [bang_stem],
        "bang_dot": [bang_dot],
    }


def _blender_create_letter_obj(
    bpy_mod,
    name: str,
    loops: Sequence[Sequence[PointSpec]],
    *,
    extrude: float = 0.22,
    bevel_depth: float = 0.032,
    bevel_res: int = 12,
    location: Tuple[float, float, float] = (0.0, 0.0, 0.0),
    rot_deg: Tuple[float, float, float] = (0.0, 0.0, 0.0),
    scale: Tuple[float, float, float] = (1.0, 1.0, 1.0),
    material=None,
):
    """Create a smooth 3D extruded & beveled Bezier letter mesh facing -Y."""
    curve_data = bpy_mod.data.curves.new(name=f"{name}_curve", type="CURVE")
    curve_data.dimensions = "2D"
    curve_data.fill_mode = "BOTH"
    curve_data.resolution_u = 36
    curve_data.extrude = extrude
    curve_data.bevel_depth = bevel_depth
    curve_data.bevel_resolution = bevel_res

    for pts in loops:
        sp = curve_data.splines.new(type="BEZIER")
        sp.use_cyclic_u = True
        sp.bezier_points.add(len(pts) - 1)
        for i, (px, pz, htype) in enumerate(pts):
            bp = sp.bezier_points[i]
            bp.co = (float(px), float(pz), 0.0)
            bp.handle_left_type = htype
            bp.handle_right_type = htype

    obj = bpy_mod.data.objects.new(name, curve_data)
    bpy_mod.context.collection.objects.link(obj)
    rx, ry, rz = rot_deg
    obj.location = location
    obj.rotation_euler = (
        math.radians(90.0 + rx),
        math.radians(ry),
        math.radians(rz),
    )
    obj.scale = scale

    bpy_mod.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy_mod.ops.object.convert(target="MESH")
    obj.select_set(False)

    mesh = obj.data
    for poly in mesh.polygons:
        poly.use_smooth = True
    if material is not None:
        mesh.materials.append(material)
    return obj


def _blender_add_area_light(
    bpy_mod,
    name: str,
    location: Tuple[float, float, float],
    target: Tuple[float, float, float],
    *,
    energy: float,
    color: Tuple[float, float, float],
    size: float,
    size_y: Optional[float] = None,
):
    """Create an aimed Area light pointing cleanly at `target`."""
    from mathutils import Vector

    ldata = bpy_mod.data.lights.new(name=name, type="AREA")
    ldata.energy = energy
    ldata.color = color
    ldata.shape = "RECTANGLE" if size_y is not None else "DISK"
    ldata.size = size
    if size_y is not None:
        ldata.size_y = size_y
    lobj = bpy_mod.data.objects.new(name, ldata)
    bpy_mod.context.collection.objects.link(lobj)
    lobj.location = location
    direction = Vector(target) - Vector(location)
    lobj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    return lobj


def _blender_render_scene(
    raw_png_path: Path,
    width: int,
    height: int,
    samples: int,
) -> None:
    """Build the grungy dirt-rolled 3D `ants!` scene with pure cookie-cutter `'n'` and render RGBA."""
    import bpy
    from mathutils import Vector
    from tools.ant_models.logo_grunge_fx import (
        blender_carve_cookie_cutter_ant_in_n,
        blender_distress_letter_mesh,
        blender_scatter_dirt_crumbs,
    )
    from tools.ant_models.logo_grunge_shaders import (
        blender_build_carved_cavity_material,
        blender_build_grungy_letter_material,
    )

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = samples
    scene.cycles.seed = 42
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = 0.012
    scene.cycles.max_bounces = 8
    scene.cycles.diffuse_bounces = 4
    scene.cycles.glossy_bounces = 4
    scene.cycles.use_denoising = True
    try:
        scene.cycles.denoiser = "OPENIMAGEDENOISE"
    except Exception:
        pass

    try:
        prefs = bpy.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        if any(d.type == "METAL" for d in prefs.devices):
            for d in prefs.devices:
                d.use = d.type == "METAL"
            scene.cycles.device = "GPU"
        else:
            scene.cycles.device = "CPU"
    except Exception:
        scene.cycles.device = "CPU"

    scene.render.resolution_x = width
    scene.render.resolution_y = height
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.image_settings.color_depth = "16"

    try:
        scene.view_settings.view_transform = "AgX"
        scene.view_settings.look = "AgX - Punchy"
    except Exception:
        scene.view_settings.view_transform = "Filmic"
        scene.view_settings.look = "Medium High Contrast"
    scene.view_settings.exposure = -0.06

    # Grounded earthy outdoor ambient dome (rich shadows, zero studio plastic glare).
    world = bpy.data.worlds.new("EarthyOutdoorWorld")
    scene.world = world
    world.use_nodes = True
    wnt = world.node_tree
    wnt.nodes.clear()
    w_out = wnt.nodes.new("ShaderNodeOutputWorld")
    w_bg = wnt.nodes.new("ShaderNodeBackground")
    w_bg.inputs["Strength"].default_value = 0.18
    w_tc = wnt.nodes.new("ShaderNodeTexCoord")
    w_sep = wnt.nodes.new("ShaderNodeSeparateXYZ")
    w_ramp = wnt.nodes.new("ShaderNodeValToRGB")
    w_ramp.color_ramp.elements[0].position = 0.0
    w_ramp.color_ramp.elements[0].color = (0.14, 0.08, 0.04, 1.0)
    e_mid = w_ramp.color_ramp.elements.new(0.48)
    e_mid.color = (0.28, 0.34, 0.42, 1.0)
    w_ramp.color_ramp.elements[2].position = 0.88
    w_ramp.color_ramp.elements[2].color = (0.68, 0.72, 0.76, 1.0)
    wnt.links.new(w_tc.outputs["Generated"], w_sep.inputs["Vector"])
    wnt.links.new(w_sep.outputs["Z"], w_ramp.inputs["Fac"])
    wnt.links.new(w_ramp.outputs["Color"], w_bg.inputs["Color"])
    wnt.links.new(w_bg.outputs["Background"], w_out.inputs["Surface"])

    # Rich, deep weathered dusty cobalt-indigo & slate-cerulean mineral paint (NOT pastel!).
    mat_a = blender_build_grungy_letter_material(
        bpy, "GrungyCobalt_a",
        paint_top=(0.022, 0.095, 0.34),
        paint_bot=(0.010, 0.042, 0.175),
        paint_fade=(0.055, 0.165, 0.42),
        seed_offset=1.1,
    )
    mat_n = blender_build_grungy_letter_material(
        bpy, "GrungyCerulean_n",
        paint_top=(0.018, 0.135, 0.33),
        paint_bot=(0.009, 0.060, 0.175),
        paint_fade=(0.052, 0.215, 0.40),
        seed_offset=3.7,
    )
    mat_t = blender_build_grungy_letter_material(
        bpy, "GrungyIndigo_t",
        paint_top=(0.019, 0.108, 0.35),
        paint_bot=(0.009, 0.048, 0.180),
        paint_fade=(0.052, 0.175, 0.43),
        seed_offset=6.3,
    )
    mat_s = blender_build_grungy_letter_material(
        bpy, "GrungyCobalt_s",
        paint_top=(0.021, 0.092, 0.33),
        paint_bot=(0.010, 0.040, 0.170),
        paint_fade=(0.055, 0.162, 0.41),
        seed_offset=9.2,
    )
    mat_bang = blender_build_grungy_letter_material(
        bpy, "GrungyCobalt_bang",
        paint_top=(0.025, 0.105, 0.36),
        paint_bot=(0.011, 0.046, 0.185),
        paint_fade=(0.060, 0.180, 0.44),
        seed_offset=12.4,
    )
    mat_cavity = blender_build_carved_cavity_material(bpy)

    splines = _letter_splines()

    obj_a = _blender_create_letter_obj(
        bpy, "Letter_a", splines["a"],
        extrude=0.22, bevel_depth=0.032,
        location=(-2.02, 0.04, 0.00), rot_deg=(0.0, 2.5, 3.6),
        scale=(1.00, 1.0, 1.00), material=mat_a,
    )
    blender_distress_letter_mesh(bpy, obj_a, voxel_size=0.0098, seed=1.3, edge_chip=0.021)

    # Chunky solid `'n'` -> Voxel-distress -> PURE 3D COOKIE-CUTTER ANT CARVE!
    obj_n = _blender_create_letter_obj(
        bpy, "Letter_n", splines["n"],
        extrude=LETTER_N_EXTRUDE, bevel_depth=LETTER_N_BEVEL,
        location=LETTER_N_LOC, rot_deg=(0.0, 0.0, 0.0),
        scale=(1.0, 1.0, 1.0), material=mat_n,
    )
    blender_distress_letter_mesh(bpy, obj_n, voxel_size=0.0094, seed=4.7, edge_chip=0.021)
    blender_carve_cookie_cutter_ant_in_n(
        bpy, obj_n, mat_cavity,
        letter_n_mat=mat_n,
        extrude=LETTER_N_EXTRUDE,
    )

    obj_t = _blender_create_letter_obj(
        bpy, "Letter_t", splines["t"],
        extrude=0.22, bevel_depth=0.032,
        location=(0.58, 0.04, 0.00), rot_deg=(0.0, -3.0, -2.6),
        scale=(1.00, 1.0, 1.00), material=mat_t,
    )
    blender_distress_letter_mesh(bpy, obj_t, voxel_size=0.0098, seed=7.9, edge_chip=0.021)

    obj_s = _blender_create_letter_obj(
        bpy, "Letter_s", splines["s"],
        extrude=0.22, bevel_depth=0.032,
        location=(1.48, 0.03, 0.00), rot_deg=(0.0, 2.0, -3.4),
        scale=(1.00, 1.0, 1.00), material=mat_s,
    )
    blender_distress_letter_mesh(bpy, obj_s, voxel_size=0.0098, seed=11.1, edge_chip=0.021)

    bang_parent = bpy.data.objects.new("BangGroup", None)
    bpy.context.collection.objects.link(bang_parent)
    bang_parent.location = (2.40, -0.02, 0.00)
    bang_parent.rotation_euler = (0.0, math.radians(-10.0), math.radians(-4.5))
    for idx, part_name in enumerate(("bang_stem", "bang_dot")):
        b_obj = _blender_create_letter_obj(
            bpy, f"Letter_{part_name}", splines[part_name],
            extrude=0.22, bevel_depth=0.034,
            location=(0.0, 0.0, 0.0), rot_deg=(0.0, 0.0, 0.0),
            material=mat_bang,
        )
        blender_distress_letter_mesh(bpy, b_obj, voxel_size=0.0095, seed=14.3 + idx * 3.1, edge_chip=0.021)
        b_obj.parent = bang_parent

    # Sculpt ~60 faceted 3D dirt crumbs, soil clods & chipped paint flecks around the edges.
    blender_scatter_dirt_crumbs(bpy)

    # Raking golden-hour outdoor lighting (carves gritty bump & cookie-cutter depth with zero glare):
    _blender_add_area_light(
        bpy, "RakingSunKey", location=(-5.4, -3.8, 4.7), target=(0.0, 0.0, 0.56),
        energy=1340.0, color=(1.0, 0.88, 0.68), size=1.25,
    )
    _blender_add_area_light(
        bpy, "CoolSkyFill", location=(5.2, -4.1, 3.5), target=(0.0, 0.0, 0.56),
        energy=380.0, color=(0.64, 0.82, 1.0), size=3.6,
    )
    _blender_add_area_light(
        bpy, "WarmEdgeRim", location=(0.6, 3.9, 4.0), target=(0.0, 0.0, 0.66),
        energy=1380.0, color=(1.0, 0.83, 0.55), size=5.6, size_y=1.4,
    )
    _blender_add_area_light(
        bpy, "SandBounce", location=(-0.1, -3.4, -2.5), target=(0.0, 0.0, 0.40),
        energy=260.0, color=(1.0, 0.76, 0.48), size=4.8,
    )

    cam_data = bpy.data.cameras.new("LogoCamera")
    cam_data.lens = 50.0
    cam_data.sensor_width = 36.0
    cam_obj = bpy.data.objects.new("LogoCamera", cam_data)
    bpy.context.collection.objects.link(cam_obj)
    cam_pos = Vector(CAM_POS)
    cam_target = Vector(CAM_TARGET)
    cam_obj.location = cam_pos
    cam_obj.rotation_euler = (cam_target - cam_pos).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam_obj

    scene.render.filepath = str(raw_png_path)
    bpy.ops.render.render(write_still=True)


# ---------------------------------------------------------------------------
# Stage 3 (standard Python): >=4x SSAA downsample, grounded shadow, crop & save
# ---------------------------------------------------------------------------

def _postprocess_logo(raw_png_path: Path, out_path: Path, target_width: int = 980) -> Tuple[int, int, int]:
    """Crop, >=4x SSAA downsample, add tight grounded drop shadow, and save crisp RGBA PNG."""
    import numpy as np
    from PIL import Image, ImageFilter

    raw = Image.open(raw_png_path).convert("RGBA")
    arr = np.asarray(raw, dtype=np.uint8)
    alpha = arr[:, :, 3]
    ys, xs = np.nonzero(alpha > 4)
    if len(xs) == 0:
        raise RuntimeError("Rendered logo is completely transparent")

    h_raw, w_raw = alpha.shape
    pad_raw = 28
    x0 = max(0, int(xs.min()) - pad_raw)
    y0 = max(0, int(ys.min()) - pad_raw)
    x1 = min(w_raw, int(xs.max()) + 1 + pad_raw)
    y1 = min(h_raw, int(ys.max()) + 1 + pad_raw)
    cropped = raw.crop((x0, y0, x1, y1))

    cw, ch = cropped.size
    inner_w = target_width - 20
    inner_h = max(1, int(round(ch * (inner_w / cw))))

    c_arr = np.asarray(cropped, dtype=np.float32) / 255.0
    pm = np.empty_like(c_arr)
    pm[:, :, :3] = c_arr[:, :, :3] * c_arr[:, :, 3:4]
    pm[:, :, 3] = c_arr[:, :, 3]
    pm_img = Image.fromarray(np.clip(pm * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="RGBA")
    pm_small = pm_img.resize((inner_w, inner_h), Image.Resampling.LANCZOS)

    sm = np.asarray(pm_small, dtype=np.float32) / 255.0
    a_sm = sm[:, :, 3:4]
    rgb_sm = np.where(a_sm > 1e-4, sm[:, :, :3] / np.maximum(a_sm, 1e-4), 0.0)
    fg = np.clip(np.concatenate([rgb_sm, a_sm], axis=2), 0.0, 1.0)

    # Tight earthy espresso-umber drop shadow for crisp lift without filling tiny cutouts.
    margin_l, margin_t, margin_r, margin_b = 9, 7, 14, 15
    canvas_w = inner_w + margin_l + margin_r
    canvas_h = inner_h + margin_t + margin_b

    alpha_canvas = Image.new("L", (canvas_w, canvas_h), 0)
    fg_alpha_img = Image.fromarray(np.clip(a_sm[:, :, 0] * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="L")
    alpha_canvas.paste(fg_alpha_img, (margin_l + 4, margin_t + 5))
    shad_soft = np.asarray(alpha_canvas.filter(ImageFilter.GaussianBlur(radius=3.6)), dtype=np.float32) / 255.0
    shad_tight = np.asarray(alpha_canvas.filter(ImageFilter.GaussianBlur(radius=1.3)), dtype=np.float32) / 255.0
    shad_a = np.clip(0.50 * shad_soft + 0.32 * shad_tight, 0.0, 0.76)

    out_pm = np.zeros((canvas_h, canvas_w, 4), dtype=np.float32)
    out_pm[:, :, 0] = 0.040 * shad_a
    out_pm[:, :, 1] = 0.022 * shad_a
    out_pm[:, :, 2] = 0.012 * shad_a
    out_pm[:, :, 3] = shad_a

    fg_pm = np.zeros((canvas_h, canvas_w, 4), dtype=np.float32)
    fg_pm[margin_t:margin_t + inner_h, margin_l:margin_l + inner_w, :3] = fg[:, :, :3] * fg[:, :, 3:4]
    fg_pm[margin_t:margin_t + inner_h, margin_l:margin_l + inner_w, 3] = fg[:, :, 3]

    inv_a = 1.0 - fg_pm[:, :, 3:4]
    comp_pm = fg_pm + out_pm * inv_a
    comp_a = np.clip(comp_pm[:, :, 3:4], 0.0, 1.0)
    comp_rgb = np.where(comp_a > 1e-4, np.clip(comp_pm[:, :, :3] / np.maximum(comp_a, 1e-4), 0.0, 1.0), 0.0)
    final_u8 = np.clip(np.concatenate([comp_rgb, comp_a], axis=2) * 255.0 + 0.5, 0, 255).astype(np.uint8)

    final_u8[:, :, 3] = np.where(final_u8[:, :, 3] <= 4, 0, final_u8[:, :, 3])
    final_u8[final_u8[:, :, 3] == 0, :3] = 0
    f_ys, f_xs = np.nonzero(final_u8[:, :, 3] > 0)
    fx0 = max(0, int(f_xs.min()) - 6)
    fy0 = max(0, int(f_ys.min()) - 6)
    fx1 = min(canvas_w, int(f_xs.max()) + 7)
    fy1 = min(canvas_h, int(f_ys.max()) + 7)
    cropped_u8 = final_u8[fy0:fy1, fx0:fx1]

    out_path.parent.mkdir(parents=True, exist_ok=True)
    max_bytes = 235_000
    best_img = Image.fromarray(cropped_u8, mode="RGBA")
    best_img.save(out_path, format="PNG", optimize=True, compress_level=9)
    for rgb_step, alpha_step in ((2, 1), (3, 1), (4, 2), (5, 2), (6, 2), (8, 2), (10, 3)):
        if out_path.stat().st_size <= max_bytes:
            break
        q = cropped_u8.copy()
        if rgb_step > 1:
            q[:, :, :3] = np.clip(np.round(q[:, :, :3] / rgb_step) * rgb_step, 0, 255).astype(np.uint8)
        if alpha_step > 1:
            q[:, :, 3] = np.clip(np.round(q[:, :, 3] / alpha_step) * alpha_step, 0, 255).astype(np.uint8)
            q[q[:, :, 3] == 0, :3] = 0
        best_img = Image.fromarray(q, mode="RGBA")
        best_img.save(out_path, format="PNG", optimize=True, compress_level=9)
    return best_img.size[0], best_img.size[1], out_path.stat().st_size


def build_ants_logo(
    out_path: Path = DEFAULT_OUT,
    *,
    blender_bin: Path = DEFAULT_BLENDER,
    render_width: int = 2300,
    render_height: int = 960,
    samples: int = 112,
    target_width: int = 980,
) -> Tuple[int, int, int]:
    """Run the full deterministic grungy cookie-cutter 3D `ants!` logo build pipeline."""
    if not blender_bin.is_file():
        found = shutil.which("blender")
        if not found:
            raise FileNotFoundError(f"Blender executable not found at {blender_bin} or on PATH")
        blender_bin = Path(found)

    with tempfile.TemporaryDirectory(prefix="ants_logo_") as tmp_dir:
        raw_png = Path(tmp_dir) / "logo_raw.png"
        cmd = [
            str(blender_bin),
            "--background",
            "--factory-startup",
            "--python",
            str(Path(__file__).resolve()),
            "--",
            "--blender-render",
            "--raw-out",
            str(raw_png),
            "--render-width",
            str(render_width),
            "--render-height",
            str(render_height),
            "--samples",
            str(samples),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0 or not raw_png.is_file():
            raise RuntimeError(
                f"Blender render failed (code {res.returncode}):\n{res.stdout[-1500:]}\n{res.stderr[-1500:]}"
            )
        return _postprocess_logo(raw_png, out_path, target_width=target_width)


def _parse_args(argv: Sequence[str]) -> argparse.Namespace:
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    p = argparse.ArgumentParser(description="Build the grungy cookie-cutter 3D ants! logo PNG.")
    p.add_argument("--out", type=Path, default=DEFAULT_OUT)
    p.add_argument("--blender", type=Path, default=DEFAULT_BLENDER)
    p.add_argument("--render-width", type=int, default=2300)
    p.add_argument("--render-height", type=int, default=960)
    p.add_argument("--samples", type=int, default=112)
    p.add_argument("--target-width", type=int, default=980)
    p.add_argument("--blender-render", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--raw-out", type=Path, default=None, help=argparse.SUPPRESS)
    return p.parse_args(list(argv))


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    if args.blender_render:
        assert args.raw_out is not None
        _blender_render_scene(args.raw_out, args.render_width, args.render_height, args.samples)
        return 0
    w, h, nbytes = build_ants_logo(
        out_path=args.out,
        blender_bin=args.blender,
        render_width=args.render_width,
        render_height=args.render_height,
        samples=args.samples,
        target_width=args.target_width,
    )
    print(f"Wrote {args.out} ({w}x{h} RGBA, {nbytes:,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
