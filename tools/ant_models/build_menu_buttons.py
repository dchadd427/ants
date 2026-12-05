"""Build tactile, matte, dirt-dusted 3D Start Menu button plaques and carved icons.

Dual-mode deterministic Blender 4.3.2 Cycles generator (100% original 3D assets,
zero 1998 sprite reuse, zero plastic gloss):
  1. Standard Python (`python3 -m tools.ant_models.build_menu_buttons`):
     - Launches Blender Cycles once (`--blender-render`) to render all 5
       hand-chiseled 3D colony button plaques (3x SSAA) and 6 carved bone-ivory
       relief icons (4x SSAA) with fixed seeds and transparent film.
     - Post-processes with premultiplied Lanczos SSAA, grounded earthy drop
       shadow, strict 4-corner `alpha == 0`, and tight PNG byte budgets into
       `assets/ui_3d/`:
         * `btn_primary_idle.png`    (540x104 RGBA, <= 60 KB)
         * `btn_primary_hover.png`   (540x104 RGBA, <= 60 KB)
         * `btn_secondary_idle.png`  (540x86  RGBA, <= 55 KB)
         * `btn_secondary_hover.png` (540x86  RGBA, <= 55 KB)
         * `btn_rejoin_idle.png`     (540x80  RGBA, <= 50 KB)
         * `btn_icons.png`           (384x64  RGBA, <= 35 KB, 6x 64x64 slots)
  2. Inside Blender (`--blender-render`): builds & renders raw 16-bit RGBA PNGs.
"""
from __future__ import annotations

import argparse
import math
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

DEFAULT_OUT_DIR = REPO_ROOT / "assets" / "ui_3d"
DEFAULT_BLENDER = Path("/Applications/Blender.app/Contents/MacOS/Blender")

RGB = Tuple[float, float, float]
PointSpec = Tuple[float, float, str]


@dataclass(frozen=True)
class PlateSpec:
    name: str
    filename: str
    width: int
    height: int
    max_bytes: int
    half_h: float
    rim_w: float
    rim_h: float
    slab_extrude: float
    seed: float
    paint_top: RGB
    paint_bot: RGB
    paint_fade: RGB
    bevel_tint: RGB
    bevel_strength: float
    rivet_rgb: RGB
    half_w: float = 2.58
    side_mud_a: RGB = (0.066, 0.036, 0.016)
    side_mud_b: RGB = (0.188, 0.110, 0.050)
    rough_min: float = 0.78
    rough_max: float = 0.94
    is_hover: bool = False
    has_left_accent: bool = False
    accent_rgb: RGB = (0.96, 0.44, 0.03)
    key_energy: float = 1160.0
    rim_energy: float = 1040.0
    shadow_offset: Tuple[int, int] = (3, 4)
    shadow_alpha: float = 0.66
    shadow_blur: float = 2.9
    hover_warm_halo: Optional[RGB] = None


PLATE_SPECS: Tuple[PlateSpec, ...] = (
    PlateSpec(
        "primary_idle", "btn_primary_idle.png", 540, 104, 59_500,
        0.415, 0.115, 0.072, 0.22, 11.3,
        (0.036, 0.228, 0.088), (0.013, 0.104, 0.040), (0.068, 0.275, 0.110),
        (0.30, 0.36, 0.12), 0.38, (0.36, 0.27, 0.11),
        rough_min=0.74, rough_max=0.90, key_energy=1180.0, rim_energy=1080.0,
    ),
    PlateSpec(
        "primary_hover", "btn_primary_hover.png", 540, 104, 59_500,
        0.415, 0.115, 0.072, 0.22, 11.3,
        (0.044, 0.340, 0.102), (0.016, 0.165, 0.048), (0.095, 0.400, 0.122),
        (0.94, 0.64, 0.10), 0.84, (0.76, 0.52, 0.10),
        side_mud_a=(0.086, 0.048, 0.020), side_mud_b=(0.235, 0.140, 0.060),
        rough_min=0.72, rough_max=0.87, is_hover=True, key_energy=1420.0, rim_energy=1460.0,
        shadow_offset=(4, 5), shadow_alpha=0.74, shadow_blur=3.8, hover_warm_halo=(0.48, 0.64, 0.18),
    ),
    PlateSpec(
        "secondary_idle", "btn_secondary_idle.png", 540, 86, 54_500,
        0.330, 0.105, 0.064, 0.20, 23.7,
        (0.024, 0.048, 0.082), (0.011, 0.022, 0.040), (0.045, 0.078, 0.124),
        (0.24, 0.17, 0.11), 0.28, (0.24, 0.19, 0.13),
        rough_min=0.79, rough_max=0.94, key_energy=1140.0, rim_energy=980.0,
    ),
    PlateSpec(
        "secondary_hover", "btn_secondary_hover.png", 540, 86, 54_500,
        0.330, 0.105, 0.064, 0.20, 23.7,
        (0.042, 0.095, 0.168), (0.018, 0.042, 0.082), (0.075, 0.145, 0.235),
        (0.96, 0.50, 0.05), 0.88, (0.82, 0.44, 0.07),
        side_mud_a=(0.084, 0.046, 0.019), side_mud_b=(0.235, 0.138, 0.058),
        rough_min=0.76, rough_max=0.91, is_hover=True, has_left_accent=True,
        accent_rgb=(0.96, 0.44, 0.03), key_energy=1380.0, rim_energy=1460.0,
        shadow_offset=(4, 5), shadow_alpha=0.74, shadow_blur=3.6, hover_warm_halo=(0.74, 0.44, 0.10),
    ),
    PlateSpec(
        "rejoin_idle", "btn_rejoin_idle.png", 540, 80, 49_500,
        0.302, 0.102, 0.060, 0.19, 37.1,
        (0.275, 0.132, 0.026), (0.135, 0.058, 0.012), (0.365, 0.190, 0.044),
        (0.86, 0.54, 0.10), 0.58, (0.66, 0.40, 0.10),
        side_mud_a=(0.080, 0.038, 0.014), side_mud_b=(0.215, 0.110, 0.042),
        rough_min=0.76, rough_max=0.92, key_energy=1220.0, rim_energy=1140.0,
    ),
)

ICON_NAMES: Tuple[str, ...] = ("single_player", "host_online", "join_code", "options", "quit", "rejoin")


# ---------------------------------------------------------------------------
# 2D Bezier contour helpers (local XZ plane)
# ---------------------------------------------------------------------------

def _chamfer_rect(hw: float, hh: float, chamfer: float, bow: float = 0.008) -> List[PointSpec]:
    c = min(chamfer, hw * 0.35, hh * 0.42)
    return [
        (-hw + c, -hh, "VECTOR"), (0.0, -hh - bow, "AUTO"), (hw - c, -hh, "VECTOR"),
        (hw, -hh + c, "VECTOR"), (hw + bow * 0.5, 0.0, "AUTO"), (hw, hh - c, "VECTOR"),
        (hw - c, hh, "VECTOR"), (0.0, hh + bow, "AUTO"), (-hw + c, hh, "VECTOR"),
        (-hw, hh - c, "VECTOR"), (-hw - bow * 0.5, 0.0, "AUTO"), (-hw, -hh + c, "VECTOR"),
    ]


def _ellipse(cx: float, cz: float, rx: float, rz: float, n: int = 18, rev: bool = False) -> List[PointSpec]:
    pts = [(cx + rx * math.cos(2 * math.pi * i / n), cz + rz * math.sin(2 * math.pi * i / n), "AUTO") for i in range(n)]
    return list(reversed(pts)) if rev else pts


def _capsule(p0: Tuple[float, float], p1: Tuple[float, float], r0: float, r1: Optional[float] = None) -> List[PointSpec]:
    r1 = r0 if r1 is None else r1
    ang = math.atan2(p1[1] - p0[1], p1[0] - p0[0])
    top = [(p1[0] + r1 * math.cos(ang - math.pi * 0.5 + math.pi * i / 6), p1[1] + r1 * math.sin(ang - math.pi * 0.5 + math.pi * i / 6), "AUTO") for i in range(7)]
    bot = [(p0[0] + r0 * math.cos(ang + math.pi * 0.5 + math.pi * i / 6), p0[1] + r0 * math.sin(ang + math.pi * 0.5 + math.pi * i / 6), "AUTO") for i in range(7)]
    return top + bot


def _arc_strip(cx: float, cz: float, r_in: float, r_out: float, d0: float, d1: float, steps: int = 22) -> List[PointSpec]:
    ang = lambda i: math.radians(d0 + (d1 - d0) * (i / steps))
    out_p = [(cx + r_out * math.cos(ang(i)), cz + r_out * math.sin(ang(i)), "VECTOR" if i in (0, steps) else "AUTO") for i in range(steps + 1)]
    in_p = [(cx + r_in * math.cos(ang(i)), cz + r_in * math.sin(ang(i)), "VECTOR" if i in (0, steps) else "AUTO") for i in range(steps, -1, -1)]
    return out_p + in_p


def _rot_loop(loop: Sequence[PointSpec], deg: float, dx: float = 0.0, dz: float = 0.0) -> List[PointSpec]:
    ca, sa = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    return [(x * ca - z * sa + dx, x * sa + z * ca + dz, h) for (x, z, h) in loop]


# ---------------------------------------------------------------------------
# Compact Blender Cycles node & scene helpers
# ---------------------------------------------------------------------------

def _map_range(nt, val_out, fmin: float, fmax: float, tmin: float = 0.0, tmax: float = 1.0):
    n = nt.nodes.new("ShaderNodeMapRange")
    n.inputs["From Min"].default_value, n.inputs["From Max"].default_value = fmin, fmax
    n.inputs["To Min"].default_value, n.inputs["To Max"].default_value = tmin, tmax
    n.clamp = True
    nt.links.new(val_out, n.inputs["Value"])
    return n.outputs["Result"]


def _mix_rgba(nt, fac_out, a, b):
    n = nt.nodes.new("ShaderNodeMix")
    n.data_type = "RGBA"
    nt.links.new(fac_out, n.inputs["Factor"])
    for key, src in (("A", a), ("B", b)):
        if isinstance(src, tuple):
            n.inputs[key].default_value = (*src, 1.0) if len(src) == 3 else src
        else:
            nt.links.new(src, n.inputs[key])
    return n.outputs["Result"]


def _math(nt, op: str, a, b=None):
    n = nt.nodes.new("ShaderNodeMath")
    n.operation = op
    nt.links.new(a, n.inputs[0])
    if b is not None:
        nt.links.new(b, n.inputs[1])
    return n.outputs["Value"]


def _noise(nt, vec_out, scale: float, detail: float = 8.0, rough: float = 0.76, dist: float = 0.0):
    n = nt.nodes.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value, n.inputs["Detail"].default_value = scale, detail
    n.inputs["Roughness"].default_value = rough
    if dist > 0.0:
        n.inputs["Distortion"].default_value = dist
    nt.links.new(vec_out, n.inputs["Vector"])
    return n.outputs["Fac"]


def _blender_setup_cycles(bpy_mod, samples: int) -> None:
    sc = bpy_mod.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples, sc.cycles.seed = samples, 42
    sc.cycles.use_adaptive_sampling, sc.cycles.adaptive_threshold = True, 0.015
    sc.cycles.max_bounces, sc.cycles.diffuse_bounces, sc.cycles.glossy_bounces = 6, 3, 3
    sc.cycles.use_denoising = True
    try:
        sc.cycles.denoiser = "OPENIMAGEDENOISE"
    except Exception:
        pass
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

    sc.render.resolution_percentage, sc.render.film_transparent = 100, True
    img_s = sc.render.image_settings
    img_s.file_format, img_s.color_mode, img_s.color_depth = "PNG", "RGBA", "16"
    try:
        sc.view_settings.view_transform, sc.view_settings.look = "AgX", "AgX - Punchy"
    except Exception:
        sc.view_settings.view_transform, sc.view_settings.look = "Filmic", "Medium High Contrast"
    sc.view_settings.exposure = -0.05


def _blender_setup_world(bpy_mod) -> None:
    world = bpy_mod.data.worlds.new("EarthyPlaqueWorld")
    bpy_mod.context.scene.world = world
    world.use_nodes = True
    wnt = world.node_tree
    wnt.nodes.clear()
    w_out, w_bg = wnt.nodes.new("ShaderNodeOutputWorld"), wnt.nodes.new("ShaderNodeBackground")
    w_bg.inputs["Strength"].default_value = 0.20
    w_tc, w_sep = wnt.nodes.new("ShaderNodeTexCoord"), wnt.nodes.new("ShaderNodeSeparateXYZ")
    w_ramp = wnt.nodes.new("ShaderNodeValToRGB")
    elems = w_ramp.color_ramp.elements
    elems[0].position, elems[0].color = 0.0, (0.14, 0.08, 0.04, 1.0)
    elems.new(0.48).color = (0.28, 0.34, 0.42, 1.0)
    elems[2].position, elems[2].color = 0.88, (0.70, 0.74, 0.78, 1.0)
    wnt.links.new(w_tc.outputs["Generated"], w_sep.inputs["Vector"])
    wnt.links.new(w_sep.outputs["Z"], w_ramp.inputs["Fac"])
    wnt.links.new(w_ramp.outputs["Color"], w_bg.inputs["Color"])
    wnt.links.new(w_bg.outputs["Background"], w_out.inputs["Surface"])


def _blender_add_light(
    bpy_mod, name: str, loc: RGB, target: RGB, *, energy: float, color: RGB, size: float, size_y: Optional[float] = None,
) -> None:
    from mathutils import Vector

    ld = bpy_mod.data.lights.new(name=name, type="AREA")
    ld.energy, ld.color, ld.size = energy, color, size
    ld.shape = "RECTANGLE" if size_y is not None else "DISK"
    if size_y is not None:
        ld.size_y = size_y
    lo = bpy_mod.data.objects.new(name, ld)
    bpy_mod.context.collection.objects.link(lo)
    lo.location = loc
    lo.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()


def _blender_set_level_ortho_camera(bpy_mod, *, loc: RGB, target: RGB, ortho_scale: float) -> None:
    """Orthographic camera whose horizontal axis stays 100% level with world +X."""
    from mathutils import Matrix, Vector

    cd = bpy_mod.data.cameras.new("PlaqueOrthoCam")
    cd.type, cd.ortho_scale = "ORTHO", ortho_scale
    co = bpy_mod.data.objects.new("PlaqueOrthoCam", cd)
    bpy_mod.context.collection.objects.link(co)
    co.location = Vector(loc)
    fwd = (Vector(target) - Vector(loc)).normalized()
    up = Vector((1.0, 0.0, 0.0)).cross(fwd).normalized()
    right = fwd.cross(up).normalized()
    co.rotation_euler = Matrix(((right.x, up.x, -fwd.x), (right.y, up.y, -fwd.y), (right.z, up.z, -fwd.z))).to_euler()
    bpy_mod.context.scene.camera = co


def _blender_curve_mesh(
    bpy_mod, name: str, loops: Sequence[Sequence[PointSpec]], *,
    extrude: float, bevel_depth: float, bevel_res: int = 6, y_offset: float = 0.0, res_u: int = 28,
):
    cd = bpy_mod.data.curves.new(name=f"{name}_c", type="CURVE")
    cd.dimensions, cd.fill_mode, cd.resolution_u = "2D", "BOTH", res_u
    cd.extrude, cd.bevel_depth, cd.bevel_resolution = extrude, bevel_depth, bevel_res
    for pts in loops:
        sp = cd.splines.new(type="BEZIER")
        sp.use_cyclic_u = True
        sp.bezier_points.add(len(pts) - 1)
        for i, (px, pz, ht) in enumerate(pts):
            bp = sp.bezier_points[i]
            bp.co = (float(px), float(pz), 0.0)
            bp.handle_left_type = bp.handle_right_type = ht
    obj = bpy_mod.data.objects.new(name, cd)
    bpy_mod.context.collection.objects.link(obj)
    obj.location, obj.rotation_euler = (0.0, y_offset, 0.0), (math.radians(90.0), 0.0, 0.0)
    bpy_mod.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy_mod.ops.object.convert(target="MESH")
    bpy_mod.ops.object.transform_apply(location=True, rotation=True, scale=True)
    obj.select_set(False)
    for p in obj.data.polygons:
        p.use_smooth = True
    return obj


# ---------------------------------------------------------------------------
# Plaque Cycles shaders & hand-chiseled 3D geometry
# ---------------------------------------------------------------------------

def _build_plaque_material(bpy_mod, spec: PlateSpec):
    """Matte weathered mineral/clay plaque shader: zero plastic, calm readable center,
    mud-dusted outer rim & lower corners, chipped terracotta edges, dark-earth sides.
    """
    mat = bpy_mod.data.materials.new(name=f"Mat_{spec.name}")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out, bsdf = nt.nodes.new("ShaderNodeOutputMaterial"), nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    geom = nt.nodes.new("ShaderNodeNewGeometry")
    w_map = nt.nodes.new("ShaderNodeMapping")
    w_map.inputs["Location"].default_value = (spec.seed * 1.7, spec.seed * 0.8, spec.seed * 1.3)
    nt.links.new(geom.outputs["Position"], w_map.inputs["Vector"])
    wvec = w_map.outputs["Vector"]

    sep_pos, sep_nrm = nt.nodes.new("ShaderNodeSeparateXYZ"), nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(geom.outputs["Position"], sep_pos.inputs["Vector"])
    nt.links.new(geom.outputs["Normal"], sep_nrm.inputs["Vector"])

    front_mask = _map_range(nt, sep_nrm.outputs["Y"], -0.32, -0.68)
    base_grad = _mix_rgba(nt, _map_range(nt, sep_pos.outputs["Z"], -spec.half_h, spec.half_h), spec.paint_bot, spec.paint_top)
    face_col = _mix_rgba(nt, _map_range(nt, _noise(nt, wvec, 3.2, 7.0, 0.68), 0.42, 0.78, 0.0, 0.30), base_grad, spec.paint_fade)

    n_side = _noise(nt, wvec, 9.5, 10.0, 0.78)
    front_vs_side = _mix_rgba(nt, front_mask, _mix_rgba(nt, n_side, spec.side_mud_a, spec.side_mud_b), face_col)

    # Perimeter mask keeps center clean for white text while packing mud/chips on outer rim & corners.
    edge_x = _map_range(nt, _math(nt, "ABSOLUTE", sep_pos.outputs["X"]), spec.half_w - 0.62, spec.half_w - 0.06)
    edge_z = _map_range(nt, _math(nt, "ABSOLUTE", sep_pos.outputs["Z"]), spec.half_h - 0.145, spec.half_h - 0.02)
    perim = _math(nt, "MAXIMUM", edge_x, edge_z)

    # Chipped terracotta-clay edge wear along high-pointiness chiseled rims.
    pt_ramp = nt.nodes.new("ShaderNodeValToRGB")
    pt_ramp.color_ramp.elements[0].position, pt_ramp.color_ramp.elements[0].color = 0.506, (0, 0, 0, 1)
    pt_ramp.color_ramp.elements[1].position, pt_ramp.color_ramp.elements[1].color = 0.560, (1, 1, 1, 1)
    nt.links.new(geom.outputs["Pointiness"], pt_ramp.inputs["Fac"])
    chip_mask = _map_range(nt, _math(nt, "MULTIPLY", pt_ramp.outputs["Color"], _noise(nt, wvec, 11.5, 9.0, 0.74)), 0.28, 0.54, 0.0, 0.78)
    after_chip = _mix_rgba(nt, chip_mask, front_vs_side, _mix_rgba(nt, n_side, (0.19, 0.105, 0.048), (0.34, 0.215, 0.102)))

    # Dried mud dust tucked specifically into lower corners & bottom frame edge.
    bot_bias = _map_range(nt, sep_pos.outputs["Z"], -spec.half_h, -spec.half_h * 0.08, 0.92, 0.08)
    n_mud = _noise(nt, wvec, 5.8, 10.0, 0.78, dist=0.65)
    mud_mask = _map_range(nt, _math(nt, "MULTIPLY", _math(nt, "MULTIPLY", bot_bias, perim), n_mud), 0.12, 0.42, 0.0, 0.86)
    after_mud = _mix_rgba(nt, mud_mask, after_chip, (0.145, 0.082, 0.036))

    # Sunlit chiseled top/left bevel highlight (vivid golden-moss or burnished amber-gold on Hover).
    up_hl = _map_range(nt, sep_nrm.outputs["Z"], 0.18 if spec.is_hover else 0.22, 0.76, 0.0, spec.bevel_strength)
    left_hl = _map_range(nt, sep_nrm.outputs["X"], -0.24, -0.78, 0.0, spec.bevel_strength * 0.74)
    after_bevel = _mix_rgba(nt, _math(nt, "MAXIMUM", up_hl, left_hl), after_mud, spec.bevel_tint)

    # Cycles AO grime packed into recessed inner frame channel & crevices.
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples, ao.inputs["Distance"].default_value = 12, 0.24
    nt.links.new(after_bevel, ao.inputs["Color"])
    nt.links.new(_mix_rgba(nt, _map_range(nt, ao.outputs["AO"], 0.28, 0.88, 0.74, 0.0), after_bevel, (0.024, 0.014, 0.007)), bsdf.inputs["Base Color"])

    # Strictly zero plastic gloss: high matte mineral roughness, Coat = 0.0, Metallic = 0.0.
    nt.links.new(_map_range(nt, _math(nt, "MAXIMUM", mud_mask, chip_mask), 0.0, 1.0, spec.rough_min, spec.rough_max), bsdf.inputs["Roughness"])
    bsdf.inputs["Metallic"].default_value, bsdf.inputs["Coat Weight"].default_value = 0.0, 0.0
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.15

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Distance"].default_value = 0.018
    nt.links.new(_map_range(nt, perim, 0.0, 1.0, 0.32, 0.76), bump.inputs["Strength"])
    nt.links.new(_math(nt, "ADD", _noise(nt, wvec, 26.0, 8.0, 0.76), _noise(nt, wvec, 88.0, 8.0, 0.80)), bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _build_inlay_material(bpy_mod, name: str, base_rgb: RGB, *, rough: float = 0.62, emit: float = 0.0):
    """Matte burnished amber-ochre / weathered bronze-clay detail shader (zero plastic)."""
    mat = bpy_mod.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out, bsdf = nt.nodes.new("ShaderNodeOutputMaterial"), nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    n_tex = _noise(nt, nt.nodes.new("ShaderNodeNewGeometry").outputs["Position"], 22.0, 7.0, 0.75)
    nt.links.new(_mix_rgba(nt, n_tex, tuple(c * 0.65 for c in base_rgb), tuple(min(1.0, c * 1.18) for c in base_rgb)), bsdf.inputs["Base Color"])
    bsdf.inputs["Roughness"].default_value, bsdf.inputs["Metallic"].default_value, bsdf.inputs["Coat Weight"].default_value = rough, 0.0, 0.0
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.20
    if emit > 0.0 and "Emission Color" in bsdf.inputs:
        bsdf.inputs["Emission Color"].default_value, bsdf.inputs["Emission Strength"].default_value = (*base_rgb, 1.0), emit

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value, bump.inputs["Distance"].default_value = 0.44, 0.010
    nt.links.new(n_tex, bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _add_faceted_pebble(
    bpy_mod, name: str, loc: RGB, radius: float, scale_xyz: RGB, mat, *,
    seed: float, noise_amp: float, smooth: bool, rot: RGB = (0.0, 0.0, 0.0),
) -> None:
    import bmesh
    from tools.ant_models.logo_grunge_fx import _hash_noise3

    mesh = bpy_mod.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=2, radius=radius)
    for v in bm.verts:
        d = 1.0 + noise_amp * _hash_noise3(v.co.x * 45.0, v.co.y * 45.0, v.co.z * 45.0, seed=seed)
        v.co.x, v.co.y, v.co.z = v.co.x * scale_xyz[0] * d, v.co.y * scale_xyz[1] * d, v.co.z * scale_xyz[2] * d
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = smooth
    mesh.materials.append(mat)
    obj = bpy_mod.data.objects.new(name, mesh)
    bpy_mod.context.collection.objects.link(obj)
    obj.location, obj.rotation_euler = loc, rot


def _build_plaque_mesh(bpy_mod, spec: PlateSpec, mat_plaque) -> None:
    import bmesh
    from tools.ant_models.logo_grunge_fx import _hash_noise3
    from tools.ant_models.logo_grunge_shaders import build_crumb_material

    hw, hh = spec.half_w, spec.half_h
    chamf = min(0.115, hh * 0.30)
    outer = _chamfer_rect(hw, hh, chamfer=chamf, bow=0.008)
    inner = list(reversed(_chamfer_rect(hw - spec.rim_w, hh - spec.rim_h, chamfer=max(0.04, chamf * 0.65), bow=0.004)))

    slab = _blender_curve_mesh(bpy_mod, "PlaqueSlab", [outer], extrude=spec.slab_extrude, bevel_depth=0.040, y_offset=0.055)
    frame = _blender_curve_mesh(bpy_mod, "PlaqueFrame", [outer, inner], extrude=0.038, bevel_depth=0.024, y_offset=-spec.slab_extrude + 0.026)
    bpy_mod.context.view_layer.objects.active = slab
    slab.select_set(True)
    frame.select_set(True)
    bpy_mod.ops.object.join()

    # Voxel-remesh into one seamless sculpted stone/clay tablet with real continuous recessed bevel.
    rem = slab.modifiers.new(name="VoxelPlaque", type="REMESH")
    rem.mode, rem.voxel_size, rem.adaptivity, rem.use_smooth_shade = "VOXEL", 0.0115, 0.0, True
    bpy_mod.ops.object.modifier_apply(modifier=rem.name)
    slab.select_set(False)

    bm = bmesh.new()
    bm.from_mesh(slab.data)
    bm.verts.ensure_lookup_table()
    for _ in range(2):
        bmesh.ops.smooth_vert(bm, verts=bm.verts, factor=0.38, use_axis_x=True, use_axis_y=True, use_axis_z=True)
    bm.normal_update()

    for v in bm.verts:
        co, n = v.co, v.normal
        ny_abs = abs(n.y)
        bevel_w = max(0.0, 1.0 - abs(ny_abs - 0.50) / 0.50)
        side_w = max(0.0, 1.0 - ny_abs * 1.45)
        border_w = min(1.0, max(max(0.0, (abs(co.x) - (hw - 0.36)) / 0.36), max(0.0, (abs(co.z) - (hh - 0.12)) / 0.12)))
        bottom_w = max(0.0, (-co.z - hh * 0.45) / (hh * 0.55))
        n_macro = _hash_noise3(co.x * 1.5, co.y * 1.5, co.z * 1.5, seed=spec.seed)
        n_chip = _hash_noise3(co.x * 3.4, co.y * 3.4, co.z * 3.4, seed=spec.seed + 13.7)
        chip = (n_chip - 0.25 * abs(n_chip)) * 0.020
        v.co += n * (
            n_macro * (0.0020 + 0.0044 * border_w)
            + chip * (0.14 * border_w + 1.00 * bevel_w + 0.60 * side_w)
            + _hash_noise3(co.x * 5.0, co.y * 5.0, co.z * 5.0, seed=spec.seed + 29.1) * 0.012 * bottom_w
        )

    bm.normal_update()
    bm.to_mesh(slab.data)
    bm.free()
    slab.data.update()
    for p in slab.data.polygons:
        p.use_smooth = True
    slab.data.materials.append(mat_plaque)

    # Four weathered corner bosses/rivets nestled cleanly on the outer rim corners.
    mat_rivet = _build_inlay_material(bpy_mod, f"Rivet_{spec.name}", spec.rivet_rgb, rough=0.62 if spec.is_hover else 0.74, emit=0.08 if spec.is_hover else 0.0)
    rx, rz, front_y = hw - spec.rim_w * 0.58, hh - spec.rim_h * 0.58, -spec.slab_extrude - 0.026
    for idx, (sx, sz) in enumerate(((-1, 1), (1, 1), (-1, -1), (1, -1))):
        _add_faceted_pebble(bpy_mod, f"Rivet_{idx}", (sx * rx, front_y, sz * rz), 0.036, (1.0, 0.42, 1.0), mat_rivet, seed=spec.seed + idx, noise_amp=0.14, smooth=False)

    # Burnished amber-gold chiseled left accent inlay bar (Secondary Hover).
    if spec.has_left_accent:
        bar_cx = -hw + spec.rim_w + 0.016
        bar_loop = [(x + bar_cx, z, h) for (x, z, h) in _chamfer_rect(0.052, hh - spec.rim_h - 0.004, 0.018, 0.002)]
        bar = _blender_curve_mesh(bpy_mod, "LeftAccentBar", [bar_loop], extrude=0.032, bevel_depth=0.014, bevel_res=4, y_offset=-spec.slab_extrude + 0.008, res_u=16)
        bar.data.materials.append(_build_inlay_material(bpy_mod, f"LeftBar_{spec.name}", spec.accent_rgb, rough=0.58, emit=0.18 if spec.is_hover else 0.08))

    # Subtle 3D soil crumbs kissing only outer lower corners (zero text clutter).
    mat_mud = build_crumb_material(bpy_mod, f"CrumbMud_{spec.name}", (0.095, 0.052, 0.022), rough=0.95)
    mat_clay = build_crumb_material(bpy_mod, f"CrumbClay_{spec.name}", (0.25, 0.15, 0.072), rough=0.93)
    for idx, (cx, cy, cz, rad, cmat) in enumerate((
        (-hw + 0.08, -spec.slab_extrude + 0.02, -hh - 0.024, 0.019, mat_mud),
        (-hw + 0.24, -spec.slab_extrude + 0.03, -hh - 0.030, 0.014, mat_clay),
        (hw - 0.16, -spec.slab_extrude + 0.02, -hh - 0.028, 0.017, mat_clay),
        (hw + 0.03, -spec.slab_extrude + 0.05, -hh + 0.06, 0.014, mat_mud),
    )):
        _add_faceted_pebble(bpy_mod, f"PlaqueCrumb_{idx}", (cx, cy, cz), rad, (1.15, 0.72, 0.85), cmat, seed=spec.seed + idx * 4.1, noise_amp=0.30, smooth=False, rot=(idx * 0.8, idx * 1.3, idx * 1.9))


def _blender_render_plate(bpy_mod, spec: PlateSpec, out_png: Path, samples: int, ssaa: int = 3) -> None:
    bpy_mod.ops.wm.read_factory_settings(use_empty=True)
    _blender_setup_cycles(bpy_mod, samples)
    _blender_setup_world(bpy_mod)
    sc = bpy_mod.context.scene
    sc.render.resolution_x, sc.render.resolution_y = spec.width * ssaa, spec.height * ssaa

    _build_plaque_mesh(bpy_mod, spec, _build_plaque_material(bpy_mod, spec))
    _blender_add_light(bpy_mod, "SunKey", (-4.6, -4.4, 4.2), (0, 0, 0), energy=spec.key_energy, color=(1.0, 0.88, 0.65), size=1.4)
    _blender_add_light(bpy_mod, "SkyFill", (4.8, -4.0, 3.0), (0, 0, 0), energy=410.0 if spec.is_hover else 350.0, color=(0.66, 0.84, 1.0), size=3.4)
    _blender_add_light(bpy_mod, "TopRim", (-0.2, 2.8, 3.8), (0, 0, 0.15), energy=spec.rim_energy, color=(1.0, 0.82, 0.50), size=5.6, size_y=1.2)
    _blender_add_light(bpy_mod, "EarthBounce", (0.4, -3.4, -3.1), (0, 0, -0.15), energy=320.0, color=(1.0, 0.76, 0.46), size=4.8)
    _blender_set_level_ortho_camera(bpy_mod, loc=(1.15, -12.0, -1.65), target=(0.045, 0.0, -0.024), ortho_scale=5.56)

    sc.render.filepath = str(out_png)
    bpy_mod.ops.render.render(write_still=True)


# ---------------------------------------------------------------------------
# Carved bone-ivory / cream-gold 3D icon relief generator
# ---------------------------------------------------------------------------

def _build_icon_material(bpy_mod):
    """Warm matte carved bone-ivory / cream-gold 3D relief with dark roasted-umber sides."""
    mat = bpy_mod.data.materials.new(name="CarvedBoneIvory")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out, bsdf = nt.nodes.new("ShaderNodeOutputMaterial"), nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    geom = nt.nodes.new("ShaderNodeNewGeometry")
    sep_pos, sep_nrm = nt.nodes.new("ShaderNodeSeparateXYZ"), nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(geom.outputs["Position"], sep_pos.inputs["Vector"])
    nt.links.new(geom.outputs["Normal"], sep_nrm.inputs["Vector"])

    ivory_grad = _mix_rgba(nt, _map_range(nt, sep_pos.outputs["Z"], -0.78, 0.78), (0.68, 0.46, 0.18), (1.00, 0.90, 0.58))
    side_mix = _mix_rgba(nt, _map_range(nt, sep_nrm.outputs["Y"], -0.22, -0.62), (0.14, 0.08, 0.032), ivory_grad)

    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples, ao.inputs["Distance"].default_value = 8, 0.28
    nt.links.new(side_mix, ao.inputs["Color"])
    nt.links.new(_mix_rgba(nt, _map_range(nt, ao.outputs["AO"], 0.35, 0.90, 0.44, 0.0), side_mix, (0.09, 0.052, 0.020)), bsdf.inputs["Base Color"])

    bsdf.inputs["Roughness"].default_value, bsdf.inputs["Metallic"].default_value, bsdf.inputs["Coat Weight"].default_value = 0.76, 0.0, 0.0
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.18

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value, bump.inputs["Distance"].default_value = 0.24, 0.012
    nt.links.new(_noise(nt, geom.outputs["Position"], 18.0, 6.0, 0.74), bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _icon_part_loops(icon_name: str) -> List[List[List[PointSpec]]]:
    """Bold, uncluttered 2D Bezier relief silhouettes strictly inside [-0.78, +0.78]."""
    if icon_name == "single_player":
        # Unmistakable 3-segment colony ant (head + L-antennae, thorax with 6 legs, plump gaster).
        parts: List[List[List[PointSpec]]] = [
            [_ellipse(0.0, 0.44, 0.20, 0.17)], [_ellipse(0.0, 0.10, 0.14, 0.16)], [_ellipse(0.0, -0.37, 0.29, 0.36)],
        ]
        limbs = (
            ((0.08, 0.56), (0.16, 0.72), 0.044, 0.044), ((0.16, 0.72), (0.31, 0.76), 0.042, 0.048),
            ((0.11, 0.18), (0.44, 0.29), 0.056, 0.052), ((0.44, 0.29), (0.61, 0.50), 0.052, 0.046),
            ((0.12, 0.08), (0.49, 0.07), 0.056, 0.052), ((0.49, 0.07), (0.71, -0.07), 0.052, 0.046),
            ((0.11, -0.03), (0.46, -0.19), 0.058, 0.052), ((0.46, -0.19), (0.62, -0.58), 0.052, 0.046),
        )
        for s in (-1.0, 1.0):
            for (x0, z0), (x1, z1), r0, r1 in limbs:
                parts.append([_capsule((s * x0, z0), (s * x1, z1), r0, r1)])
        return parts

    if icon_name == "host_online":
        mound = [
            (-0.75, -0.72, "VECTOR"), (0.75, -0.72, "VECTOR"), (0.65, -0.52, "AUTO"),
            (0.42, -0.22, "AUTO"), (0.22, -0.05, "VECTOR"), (0.0, -0.12, "AUTO"),
            (-0.22, -0.05, "VECTOR"), (-0.42, -0.22, "AUTO"), (-0.65, -0.52, "AUTO"),
        ]
        tunnel = list(reversed([(0.22, -0.66, "VECTOR"), (0.20, -0.40, "AUTO"), (0.0, -0.27, "AUTO"), (-0.20, -0.40, "AUTO"), (-0.22, -0.66, "VECTOR")]))
        return [
            [mound, tunnel], [_ellipse(0.0, 0.11, 0.115, 0.115)],
            [_arc_strip(0.0, 0.04, 0.28, 0.42, 42.0, 138.0, 18)], [_arc_strip(0.0, 0.04, 0.55, 0.70, 44.0, 136.0, 22)],
        ]

    if icon_name == "join_code":
        ang = -36.0
        r = lambda loop: _rot_loop(loop, ang, 0.0, 0.04)
        shaft = [(-0.08, -0.115, "VECTOR"), (0.74, -0.115, "VECTOR"), (0.78, 0.0, "AUTO"), (0.74, 0.115, "VECTOR"), (-0.08, 0.115, "VECTOR")]
        t1 = [(0.17, -0.35, "VECTOR"), (0.36, -0.35, "VECTOR"), (0.36, -0.06, "VECTOR"), (0.17, -0.06, "VECTOR")]
        t2 = [(0.51, -0.41, "VECTOR"), (0.71, -0.41, "VECTOR"), (0.71, -0.06, "VECTOR"), (0.51, -0.06, "VECTOR")]
        return [[r(_ellipse(-0.36, 0.0, 0.37, 0.37, 22)), r(_ellipse(-0.36, 0.0, 0.145, 0.145, 16, True))], [r(shaft)], [r(t1)], [r(t2)]]

    if icon_name == "options":
        outer = [
            (rad * math.cos(math.radians(i * 60.0 + off)), rad * math.sin(math.radians(i * 60.0 + off)), "VECTOR")
            for i in range(6) for off, rad in ((-18.0, 0.49), (-11.0, 0.76), (11.0, 0.76), (18.0, 0.49))
        ]
        return [[outer, _ellipse(0.0, 0.0, 0.23, 0.23, 20, True)]]

    if icon_name == "quit":
        frame = [
            (-0.74, -0.68, "VECTOR"), (0.14, -0.68, "VECTOR"), (0.14, -0.45, "VECTOR"), (-0.50, -0.45, "VECTOR"),
            (-0.50, 0.45, "VECTOR"), (0.14, 0.45, "VECTOR"), (0.14, 0.68, "VECTOR"), (-0.74, 0.68, "VECTOR"),
        ]
        arrow = [
            (-0.24, -0.125, "VECTOR"), (0.24, -0.125, "VECTOR"), (0.24, -0.37, "VECTOR"),
            (0.78, 0.0, "VECTOR"), (0.24, 0.37, "VECTOR"), (0.24, 0.125, "VECTOR"), (-0.24, 0.125, "VECTOR"),
        ]
        return [[frame], [arrow]]

    # Slot 5: "rejoin" — crisp circular counter-clockwise return arrow with tangent-aligned head.
    arc = _arc_strip(0.02, -0.02, 0.40, 0.66, -138.0, 128.0, 28)
    tip_a = math.radians(128.0)
    head = _rot_loop([(0.34, 0.0, "VECTOR"), (-0.16, 0.30, "VECTOR"), (-0.16, -0.30, "VECTOR")], 218.0, 0.02 + 0.53 * math.cos(tip_a), -0.02 + 0.53 * math.sin(tip_a))
    return [[arc], [head]]


def _blender_render_icon(bpy_mod, icon_name: str, out_png: Path, samples: int, res: int = 256) -> None:
    bpy_mod.ops.wm.read_factory_settings(use_empty=True)
    _blender_setup_cycles(bpy_mod, samples)
    _blender_setup_world(bpy_mod)
    sc = bpy_mod.context.scene
    sc.render.resolution_x = sc.render.resolution_y = res

    mat = _build_icon_material(bpy_mod)
    objs = []
    for idx, loop_set in enumerate(_icon_part_loops(icon_name)):
        o = _blender_curve_mesh(bpy_mod, f"Icon_{icon_name}_{idx}", loop_set, extrude=0.14, bevel_depth=0.038, res_u=24)
        o.data.materials.append(mat)
        objs.append(o)
    if len(objs) > 1:
        bpy_mod.context.view_layer.objects.active = objs[0]
        for o in objs:
            o.select_set(True)
        bpy_mod.ops.object.join()
        objs[0].select_set(False)

    _blender_add_light(bpy_mod, "IconKey", (-2.8, -3.6, 3.2), (0, 0, 0), energy=1040.0, color=(1.0, 0.91, 0.72), size=1.8)
    _blender_add_light(bpy_mod, "IconFill", (3.2, -3.4, 2.2), (0, 0, 0), energy=400.0, color=(0.86, 0.88, 1.0), size=2.6)
    _blender_add_light(bpy_mod, "IconRim", (0.0, 2.6, 3.2), (0, 0, 0), energy=760.0, color=(1.0, 0.85, 0.56), size=3.2)
    _blender_set_level_ortho_camera(bpy_mod, loc=(0.65, -8.0, -0.85), target=(0.02, 0.0, -0.02), ortho_scale=1.96)
    sc.render.filepath = str(out_png)
    bpy_mod.ops.render.render(write_still=True)


def _blender_render_all(tmp_dir: Path, samples: int, icon_samples: int) -> None:
    import bpy

    for spec in PLATE_SPECS:
        _blender_render_plate(bpy, spec, tmp_dir / f"raw_{spec.name}.png", samples=samples, ssaa=3)
    for icon_name in ICON_NAMES:
        _blender_render_icon(bpy, icon_name, tmp_dir / f"raw_icon_{icon_name}.png", samples=icon_samples, res=256)


# ---------------------------------------------------------------------------
# Post-processing: premultiplied Lanczos SSAA, grounded shadow & PNG budget
# ---------------------------------------------------------------------------

def _premul_resize(img, size: Tuple[int, int]):
    import numpy as np
    from PIL import Image

    arr = np.asarray(img.convert("RGBA"), dtype=np.float32) / 255.0
    pm = np.concatenate([arr[:, :, :3] * arr[:, :, 3:4], arr[:, :, 3:4]], axis=2)
    sm = np.asarray(Image.fromarray(np.clip(pm * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="RGBA").resize(size, Image.Resampling.LANCZOS), dtype=np.float32) / 255.0
    a = sm[:, :, 3:4]
    return np.concatenate([np.where(a > 1e-4, np.clip(sm[:, :, :3] / np.maximum(a, 1e-4), 0.0, 1.0), 0.0), a], axis=2)


def _apply_shadow_u8(
    fg: "np.ndarray", *, shadow_offset: Tuple[int, int], shadow_alpha: float, shadow_blur: float,
    tight_blur: float = 1.1, tight_weight: float = 0.24, warm_halo_rgb: Optional[RGB] = None,
) -> "np.ndarray":
    import numpy as np
    from PIL import Image, ImageFilter

    h, w, _ = fg.shape
    a_img = Image.fromarray(np.clip(fg[:, :, 3] * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="L")
    sh = Image.new("L", (w, h), 0)
    sh.paste(a_img, shadow_offset)
    sh_a = np.clip(
        shadow_alpha * (np.asarray(sh.filter(ImageFilter.GaussianBlur(radius=shadow_blur)), dtype=np.float32) / 255.0)
        + tight_weight * (np.asarray(sh.filter(ImageFilter.GaussianBlur(radius=tight_blur)), dtype=np.float32) / 255.0),
        0.0, 0.88,
    )
    bg_pm = np.stack([0.036 * sh_a, 0.020 * sh_a, 0.011 * sh_a, sh_a], axis=2)
    if warm_halo_rgb is not None:
        ha = np.clip(np.asarray(a_img.filter(ImageFilter.GaussianBlur(radius=2.8)), dtype=np.float32) / 255.0 * 0.24, 0.0, 0.24)
        hl_pm = np.stack([warm_halo_rgb[0] * ha, warm_halo_rgb[1] * ha, warm_halo_rgb[2] * ha, ha], axis=2)
        bg_pm = hl_pm + bg_pm * (1.0 - hl_pm[:, :, 3:4])

    fg_pm = np.concatenate([fg[:, :, :3] * fg[:, :, 3:4], fg[:, :, 3:4]], axis=2)
    comp = fg_pm + bg_pm * (1.0 - fg_pm[:, :, 3:4])
    ca = np.clip(comp[:, :, 3:4], 0.0, 1.0)
    u8 = np.clip(np.concatenate([np.where(ca > 1e-4, np.clip(comp[:, :, :3] / np.maximum(ca, 1e-4), 0.0, 1.0), 0.0), ca], axis=2) * 255.0 + 0.5, 0, 255).astype(np.uint8)
    u8[:, :, 3] = np.where(u8[:, :, 3] <= 5, 0, u8[:, :, 3])
    u8[0, 0] = u8[0, -1] = u8[-1, 0] = u8[-1, -1] = 0
    u8[u8[:, :, 3] == 0, :3] = 0
    return u8


def _save_png_budget(u8: "np.ndarray", out_path: Path, max_bytes: int) -> Tuple[int, int, int]:
    import numpy as np
    from PIL import Image

    out_path.parent.mkdir(parents=True, exist_ok=True)
    img = Image.fromarray(u8, mode="RGBA")
    img.save(out_path, format="PNG", optimize=True, compress_level=9)
    for rgb_step, a_step in ((2, 1), (3, 1), (4, 2), (5, 2), (6, 2), (8, 3), (10, 3), (12, 4)):
        if out_path.stat().st_size <= max_bytes:
            break
        q = u8.copy()
        if rgb_step > 1:
            q[:, :, :3] = np.clip(np.round(q[:, :, :3] / rgb_step) * rgb_step, 0, 255).astype(np.uint8)
        if a_step > 1:
            q[:, :, 3] = np.clip(np.round(q[:, :, 3] / a_step) * a_step, 0, 255).astype(np.uint8)
        q[q[:, :, 3] == 0, :3] = 0
        img = Image.fromarray(q, mode="RGBA")
        img.save(out_path, format="PNG", optimize=True, compress_level=9)
    return img.size[0], img.size[1], out_path.stat().st_size


def _postprocess_icons(tmp_dir: Path, out_path: Path, max_bytes: int = 34_500) -> Tuple[int, int, int]:
    import numpy as np
    from PIL import Image

    tile = 64
    strip = np.zeros((tile, tile * len(ICON_NAMES), 4), dtype=np.uint8)
    for idx, name in enumerate(ICON_NAMES):
        fg = _premul_resize(Image.open(tmp_dir / f"raw_icon_{name}.png"), (tile, tile))
        u8 = _apply_shadow_u8(fg, shadow_offset=(2, 3), shadow_alpha=0.68, shadow_blur=2.2, tight_blur=0.9, tight_weight=0.34)
        u8[0, :, :] = u8[-1, :, :] = u8[:, 0, :] = u8[:, -1, :] = 0
        strip[:, idx * tile:(idx + 1) * tile, :] = u8
    return _save_png_budget(strip, out_path, max_bytes)


def build_menu_buttons(
    out_dir: Path = DEFAULT_OUT_DIR, *, blender_bin: Path = DEFAULT_BLENDER, samples: int = 80, icon_samples: int = 64,
) -> Dict[str, Tuple[int, int, int]]:
    """Run the full deterministic Blender Cycles menu button + icon strip pipeline."""
    if not blender_bin.is_file():
        found = shutil.which("blender")
        if not found:
            raise FileNotFoundError(f"Blender executable not found at {blender_bin} or on PATH")
        blender_bin = Path(found)

    from PIL import Image

    results: Dict[str, Tuple[int, int, int]] = {}
    with tempfile.TemporaryDirectory(prefix="ants_menu_btns_") as tmp:
        tmp_dir = Path(tmp)
        cmd = [
            str(blender_bin), "--background", "--factory-startup", "--python", str(Path(__file__).resolve()), "--",
            "--blender-render", "--tmp-dir", str(tmp_dir), "--samples", str(samples), "--icon-samples", str(icon_samples),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"Blender render failed ({res.returncode}):\n{res.stdout[-1500:]}\n{res.stderr[-1500:]}")

        for spec in PLATE_SPECS:
            raw_path = tmp_dir / f"raw_{spec.name}.png"
            if not raw_path.is_file():
                raise RuntimeError(f"Missing raw Blender plate render: {raw_path}")
            u8 = _apply_shadow_u8(
                _premul_resize(Image.open(raw_path), (spec.width, spec.height)),
                shadow_offset=spec.shadow_offset, shadow_alpha=spec.shadow_alpha,
                shadow_blur=spec.shadow_blur, warm_halo_rgb=spec.hover_warm_halo,
            )
            results[spec.filename] = _save_png_budget(u8, out_dir / spec.filename, spec.max_bytes)
        results["btn_icons.png"] = _postprocess_icons(tmp_dir, out_dir / "btn_icons.png")
    return results


def _parse_args(argv: Sequence[str]) -> argparse.Namespace:
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    p = argparse.ArgumentParser(description="Build sculpted earthy 3D Start Menu buttons & icons.")
    p.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    p.add_argument("--blender", type=Path, default=DEFAULT_BLENDER)
    p.add_argument("--samples", type=int, default=80)
    p.add_argument("--icon-samples", type=int, default=64)
    p.add_argument("--blender-render", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--tmp-dir", type=Path, default=None, help=argparse.SUPPRESS)
    return p.parse_args(list(argv))


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    if args.blender_render:
        assert args.tmp_dir is not None
        _blender_render_all(args.tmp_dir, samples=args.samples, icon_samples=args.icon_samples)
        return 0
    for fname, (w, h, nbytes) in build_menu_buttons(
        out_dir=args.out_dir, blender_bin=args.blender, samples=args.samples, icon_samples=args.icon_samples,
    ).items():
        print(f"Wrote {args.out_dir / fname} ({w}x{h} RGBA, {nbytes:,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
