"""Build the reimagined 3D `ants!` title logo using our real procedural 3D game ant.

Dual-mode deterministic generator:
  1. Run under standard Python (`python3 -m tools.ant_models.build_ants_logo`):
     - Builds our genuine showcase 3D Worker Ant from `tools.ant_models.ant_worker`,
       poses it playfully inside the `'n'` arch, and exports a temporary `.glb`.
     - Invokes Blender Cycles (transparent film, fixed seed) running this same
       module's `--blender-render` stage to sculpt the 3D beveled lowercase `ants!`
       wordmark, import our real 3D ant, and render studio-lit RGBA at >4x SSAA.
     - Post-processes the render with a crisp grounded drop shadow, tight alpha
       crop, and writes `assets/ui_3d/ants_logo.png` (~1000x375 px, <= 200 KB).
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
DEFAULT_OUT = REPO_ROOT / "assets" / "ui_3d" / "ants_logo.png"
DEFAULT_BLENDER = Path("/Applications/Blender.app/Contents/MacOS/Blender")


# ---------------------------------------------------------------------------
# Stage 1 (standard Python): build & pose our real procedural 3D game ant
# ---------------------------------------------------------------------------

def _export_posed_game_ant(glb_path: Path) -> Dict[str, Tuple[float, float, float]]:
    """Build showcase Worker Ant, apply expressive logo pose, and export GLB."""
    from tools.ant_models.ant_worker import build_worker
    from tools.ant_models.gltf_writer import write_glb
    from tools.ant_models.mesh_core import quat_from_euler_xyz
    from tools.ant_models.textures import bake_scene_ao

    scene = build_worker(blink=0.0, lod="showcase")

    # Strip combat/hazard VFX nodes that sit hidden in-game.
    for vfx_node in ("stun_stars", "drown_splash"):
        scene.nodes.pop(vfx_node, None)
        scene.node_transforms.pop(vfx_node, None)
        scene.node_parents.pop(vfx_node, None)

    def _set_rot(node: str, rx: float = 0.0, ry: float = 0.0, rz: float = 0.0) -> None:
        xf = scene.get_node_transform(node)
        if xf is None:
            return
        q = quat_from_euler_xyz(rx=rx, ry=ry, rz=rz, degrees=True)
        scene.set_node_transform(node, translation=xf.translation, rotation=q, scale=xf.scale)

    # Eager playful torso lean facing right out of the `'n'` arch.
    _set_rot("upper_body", rx=5.0, ry=-2.0, rz=1.5)
    # Curious expressive head tilt looking straight toward the viewer.
    _set_rot("head_group", rx=-7.0, ry=-2.0, rz=4.5)
    # Proud, playful curved antennae tilted forward (+X rot -> +Z front) so the
    # entire stalk and clubbed tips stay cleanly in front of the `'n'` arch!
    _set_rot("antenna_left", rx=26.0, ry=10.0, rz=-15.0)
    _set_rot("antenna_right", rx=32.0, ry=-12.0, rz=10.0)

    # Flared "hands-up / gripping the arch" articulated arms with cute pincer claws
    # raised cheerfully beside the cheeks right inside the `'n'` opening!
    _set_rot("arm_left", rx=-12.0, ry=6.0, rz=27.0)
    _set_rot("forearm_left", rx=-76.0, ry=10.0, rz=-56.0)
    _set_rot("arm_right", rx=-12.0, ry=-6.0, rz=-23.0)
    _set_rot("forearm_right", rx=-73.0, ry=-10.0, rz=53.0)

    # Lively, grounded slightly splayed stance on the mid & rear legs.
    _set_rot("leg_mid_left", rx=0.0, ry=-18.0, rz=-6.0)
    _set_rot("leg_mid_right", rx=0.0, ry=18.0, rz=6.0)
    _set_rot("leg_rear_left", rx=0.0, ry=-10.0, rz=-4.0)
    _set_rot("leg_rear_right", rx=0.0, ry=10.0, rz=4.0)

    bake_scene_ao(scene, grid_res=48)
    bmin, bmax = scene.bounds()
    write_glb(scene, glb_path, embed_textures=True)
    return {
        "bmin": (float(bmin[0]), float(bmin[1]), float(bmin[2])),
        "bmax": (float(bmax[0]), float(bmax[1]), float(bmax[2])),
    }


# ---------------------------------------------------------------------------
# Stage 2 (Blender Cycles): bespoke 3D beveled `ants!` + real imported ant
# ---------------------------------------------------------------------------

PointSpec = Tuple[float, float, str]  # (x, z, handle_type: "AUTO" or "VECTOR")


def _letter_splines() -> Dict[str, List[List[PointSpec]]]:
    """Return bespoke closed 2D Bezier contours in local (x, z) space.

    Uses 'VECTOR' on crisp architectural/typographic corners (softened cleanly
    by Blender's 3D bevel) and 'AUTO' on lush sweeping organic curves.
    Tall, chunky ~2.65:1 display proportions built for bold Start Menu readability.
    """
    # Lowercase 'a': bold double-story with plump top-left ball curl,
    # sturdy right stem with jaunty foot, and clean open teardrop counter.
    a_outer: List[PointSpec] = [
        (-0.46, 0.78, "AUTO"), (-0.37, 0.99, "AUTO"), (-0.14, 1.08, "AUTO"), (0.14, 1.06, "AUTO"),
        (0.35, 0.91, "AUTO"), (0.41, 0.62, "AUTO"), (0.41, 0.24, "AUTO"), (0.47, 0.04, "VECTOR"),
        (0.22, 0.00, "VECTOR"), (0.16, 0.11, "AUTO"), (0.02, -0.02, "AUTO"), (-0.24, -0.02, "AUTO"),
        (-0.44, 0.14, "AUTO"), (-0.46, 0.39, "AUTO"), (-0.31, 0.55, "AUTO"), (-0.04, 0.59, "AUTO"),
        (0.14, 0.57, "AUTO"), (0.14, 0.77, "AUTO"), (0.02, 0.86, "AUTO"), (-0.12, 0.84, "AUTO"),
        (-0.16, 0.72, "AUTO"), (-0.28, 0.61, "AUTO"), (-0.43, 0.65, "AUTO"),
    ]
    a_hole: List[PointSpec] = [
        (0.12, 0.17, "AUTO"), (0.12, 0.41, "AUTO"), (-0.04, 0.43, "AUTO"),
        (-0.20, 0.35, "AUTO"), (-0.20, 0.21, "AUTO"), (-0.04, 0.14, "AUTO"),
    ]

    # Lowercase 'n': grand wide architectural arch tailored for our real 3D ant,
    # with flat-footed solid pillars, gentle smooth top-left lowercase 'n' spur,
    # and high inner headroom (`z = 0.86`) so the ant's face & antennae breathe!
    n_outer: List[PointSpec] = [
        (-0.62, 0.00, "VECTOR"), (-0.62, 1.04, "VECTOR"), (-0.37, 1.06, "AUTO"), (-0.29, 0.96, "AUTO"),
        (-0.14, 1.07, "AUTO"), (0.12, 1.12, "AUTO"), (0.40, 1.06, "AUTO"), (0.58, 0.86, "AUTO"),
        (0.62, 0.52, "AUTO"), (0.62, 0.00, "VECTOR"), (0.34, 0.00, "VECTOR"), (0.34, 0.55, "AUTO"),
        (0.28, 0.77, "AUTO"), (0.12, 0.87, "AUTO"), (-0.12, 0.87, "AUTO"), (-0.28, 0.77, "AUTO"),
        (-0.34, 0.55, "AUTO"), (-0.34, 0.00, "VECTOR"),
    ]

    # Lowercase 't': crisp sturdy ascender, smooth filleted crossbar junctions
    # (prevents any concave 2D-curve self-intersection!), and bold curved foot.
    t_outer: List[PointSpec] = [
        (-0.14, 1.26, "VECTOR"), (0.14, 1.26, "VECTOR"), (0.14, 1.01, "AUTO"), (0.18, 0.97, "AUTO"),
        (0.37, 0.97, "VECTOR"), (0.37, 0.75, "VECTOR"), (0.18, 0.75, "AUTO"), (0.14, 0.71, "AUTO"),
        (0.14, 0.28, "AUTO"), (0.21, 0.21, "AUTO"), (0.36, 0.22, "VECTOR"), (0.37, 0.03, "VECTOR"),
        (0.16, -0.02, "AUTO"), (-0.04, 0.00, "AUTO"), (-0.14, 0.15, "AUTO"), (-0.14, 0.71, "AUTO"),
        (-0.18, 0.75, "AUTO"), (-0.35, 0.75, "VECTOR"), (-0.35, 0.97, "VECTOR"), (-0.18, 0.97, "AUTO"),
        (-0.14, 1.01, "AUTO"),
    ]

    # Lowercase 's': bold, energetic, curvaceous S with crisp angled terminal cuts
    # and clean open upper/lower counters.
    s_outer: List[PointSpec] = [
        (0.36, 0.87, "VECTOR"), (0.22, 1.04, "AUTO"), (-0.04, 1.08, "AUTO"), (-0.30, 1.00, "AUTO"),
        (-0.42, 0.80, "AUTO"), (-0.38, 0.58, "AUTO"), (-0.18, 0.46, "AUTO"), (0.06, 0.39, "AUTO"),
        (0.16, 0.30, "AUTO"), (0.12, 0.20, "AUTO"), (-0.04, 0.17, "AUTO"), (-0.22, 0.21, "AUTO"),
        (-0.34, 0.29, "VECTOR"), (-0.44, 0.11, "VECTOR"), (-0.24, -0.02, "AUTO"), (0.06, -0.03, "AUTO"),
        (0.32, 0.07, "AUTO"), (0.43, 0.26, "AUTO"), (0.40, 0.49, "AUTO"), (0.22, 0.62, "AUTO"),
        (-0.04, 0.68, "AUTO"), (-0.15, 0.75, "AUTO"), (-0.13, 0.85, "AUTO"), (0.02, 0.87, "AUTO"),
        (0.18, 0.82, "AUTO"), (0.26, 0.72, "VECTOR"),
    ]

    # Exclamation '!': tall sculpted teardrop stem + clearly separated plump dot.
    bang_stem: List[PointSpec] = [
        (0.00, 0.47, "AUTO"), (0.09, 0.66, "AUTO"), (0.21, 0.96, "AUTO"), (0.27, 1.21, "AUTO"),
        (0.19, 1.39, "AUTO"), (0.00, 1.46, "AUTO"), (-0.19, 1.39, "AUTO"), (-0.27, 1.21, "AUTO"),
        (-0.21, 0.96, "AUTO"), (-0.09, 0.66, "AUTO"),
    ]
    bang_dot: List[PointSpec] = [
        (0.00, -0.02, "AUTO"), (0.15, 0.01, "AUTO"), (0.21, 0.12, "AUTO"), (0.19, 0.25, "AUTO"),
        (0.09, 0.33, "AUTO"), (-0.09, 0.33, "AUTO"), (-0.19, 0.25, "AUTO"), (-0.21, 0.12, "AUTO"),
        (-0.15, 0.01, "AUTO"),
    ]

    return {
        "a": [a_outer, a_hole],
        "n": [n_outer],
        "t": [t_outer],
        "s": [s_outer],
        "bang_stem": [bang_stem],
        "bang_dot": [bang_dot],
    }


def _blender_build_letter_material(
    bpy_mod,
    name: str,
    face_top: Tuple[float, float, float],
    face_bot: Tuple[float, float, float],
    rim_col: Tuple[float, float, float],
    side_col: Tuple[float, float, float],
):
    """Build luminous royal-cobalt/cerulean enamel + Fresnel rim + burnished bronze sides."""
    mat = bpy_mod.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    # Object coordinates for vertical jewel sheen across each letter height.
    tex_coord = nt.nodes.new("ShaderNodeTexCoord")
    sep_obj = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(tex_coord.outputs["Object"], sep_obj.inputs["Vector"])

    y_map = nt.nodes.new("ShaderNodeMapRange")
    y_map.inputs["From Min"].default_value = -0.05
    y_map.inputs["From Max"].default_value = 1.20
    y_map.clamp = True
    nt.links.new(sep_obj.outputs["Y"], y_map.inputs["Value"])

    face_mix = nt.nodes.new("ShaderNodeMix")
    face_mix.data_type = "RGBA"
    face_mix.inputs["A"].default_value = (*face_bot, 1.0)
    face_mix.inputs["B"].default_value = (*face_top, 1.0)
    nt.links.new(y_map.outputs["Result"], face_mix.inputs["Factor"])

    # Object-space normal separates front enamel (local +Z), bevel rim, and bronze sides.
    geom = nt.nodes.new("ShaderNodeNewGeometry")
    vec_xform = nt.nodes.new("ShaderNodeVectorTransform")
    vec_xform.vector_type = "NORMAL"
    vec_xform.convert_from = "WORLD"
    vec_xform.convert_to = "OBJECT"
    nt.links.new(geom.outputs["Normal"], vec_xform.inputs["Vector"])

    sep_nrm = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(vec_xform.outputs["Vector"], sep_nrm.inputs["Vector"])

    front_ramp = nt.nodes.new("ShaderNodeValToRGB")
    front_ramp.color_ramp.elements[0].position = 0.28
    front_ramp.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    front_ramp.color_ramp.elements[1].position = 0.46
    front_ramp.color_ramp.elements[1].color = (1.0, 1.0, 1.0, 1.0)
    nt.links.new(sep_nrm.outputs["Z"], front_ramp.inputs["Fac"])

    bevel_ramp = nt.nodes.new("ShaderNodeValToRGB")
    bevel_ramp.color_ramp.elements[0].position = 0.40
    bevel_ramp.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    e_mid = bevel_ramp.color_ramp.elements.new(0.66)
    e_mid.color = (1.0, 1.0, 1.0, 1.0)
    bevel_ramp.color_ramp.elements[2].position = 0.90
    bevel_ramp.color_ramp.elements[2].color = (0.0, 0.0, 0.0, 1.0)
    nt.links.new(sep_nrm.outputs["Z"], bevel_ramp.inputs["Fac"])

    # Subtle grazing Fresnel rim glow so dark-glass contrast stays razor crisp all around!
    lw = nt.nodes.new("ShaderNodeLayerWeight")
    lw.inputs["Blend"].default_value = 0.28
    rim_boost = nt.nodes.new("ShaderNodeMath")
    rim_boost.operation = "MAXIMUM"
    nt.links.new(bevel_ramp.outputs["Color"], rim_boost.inputs[0])
    nt.links.new(lw.outputs["Facing"], rim_boost.inputs[1])

    front_bevel = nt.nodes.new("ShaderNodeMix")
    front_bevel.data_type = "RGBA"
    front_bevel.inputs["B"].default_value = (*rim_col, 1.0)
    nt.links.new(rim_boost.outputs["Value"], front_bevel.inputs["Factor"])
    nt.links.new(face_mix.outputs["Result"], front_bevel.inputs["A"])

    col_mix = nt.nodes.new("ShaderNodeMix")
    col_mix.data_type = "RGBA"
    col_mix.inputs["A"].default_value = (*side_col, 1.0)
    nt.links.new(front_ramp.outputs["Color"], col_mix.inputs["Factor"])
    nt.links.new(front_bevel.outputs["Result"], col_mix.inputs["B"])

    # Fast Cycles Ambient Occlusion for rich crevice & ant-contact grounding.
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples = 6
    ao.inputs["Distance"].default_value = 0.36
    nt.links.new(col_mix.outputs["Result"], ao.inputs["Color"])

    ao_mix = nt.nodes.new("ShaderNodeMix")
    ao_mix.data_type = "RGBA"
    ao_mix.blend_type = "MULTIPLY"
    ao_mix.inputs["Factor"].default_value = 0.54
    nt.links.new(col_mix.outputs["Result"], ao_mix.inputs["A"])
    nt.links.new(ao.outputs["AO"], ao_mix.inputs["B"])
    nt.links.new(ao_mix.outputs["Result"], bsdf.inputs["Base Color"])

    # Metallic: burnished satin bronze on sides (0.65), enameled cobalt front (0.14).
    metal_map = nt.nodes.new("ShaderNodeMapRange")
    metal_map.inputs["From Min"].default_value = 0.0
    metal_map.inputs["From Max"].default_value = 1.0
    metal_map.inputs["To Min"].default_value = 0.65
    metal_map.inputs["To Max"].default_value = 0.14
    nt.links.new(front_ramp.outputs["Color"], metal_map.inputs["Value"])
    nt.links.new(metal_map.outputs["Result"], bsdf.inputs["Metallic"])

    # Roughness: burnished bronze sides (0.26), lush glossy enamel front (0.14).
    rough_map = nt.nodes.new("ShaderNodeMapRange")
    rough_map.inputs["From Min"].default_value = 0.0
    rough_map.inputs["From Max"].default_value = 1.0
    rough_map.inputs["To Min"].default_value = 0.26
    rough_map.inputs["To Max"].default_value = 0.14
    nt.links.new(front_ramp.outputs["Color"], rough_map.inputs["Value"])
    nt.links.new(rough_map.outputs["Result"], bsdf.inputs["Roughness"])

    bsdf.inputs["IOR"].default_value = 1.54
    bsdf.inputs["Coat Weight"].default_value = 0.96
    bsdf.inputs["Coat Roughness"].default_value = 0.06
    return mat


def _blender_create_letter_obj(
    bpy_mod,
    name: str,
    loops: Sequence[Sequence[PointSpec]],
    *,
    extrude: float = 0.21,
    bevel_depth: float = 0.038,
    bevel_res: int = 10,
    location: Tuple[float, float, float] = (0.0, 0.0, 0.0),
    rot_deg: Tuple[float, float, float] = (0.0, 0.0, 0.0),
    scale: Tuple[float, float, float] = (1.0, 1.0, 1.0),
    material=None,
):
    """Create a smooth 3D extruded & beveled Bezier letter facing -Y."""
    curve_data = bpy_mod.data.curves.new(name=f"{name}_curve", type="CURVE")
    curve_data.dimensions = "2D"
    curve_data.fill_mode = "BOTH"
    curve_data.resolution_u = 30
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


def _blender_enhance_ant_materials(bpy_mod) -> None:
    """Tune imported game ant shaders for cohesive studio Cycles chitin & sparkling eyes."""
    for mat in bpy_mod.data.materials:
        if not mat.use_nodes:
            continue
        nt = mat.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if bsdf is None:
            continue
        mname = mat.name.lower()
        if "chitin_team" in mname:
            bsdf.inputs["Roughness"].default_value = 0.25
            bsdf.inputs["Coat Weight"].default_value = 0.80
            bsdf.inputs["Coat Roughness"].default_value = 0.12
            if "Subsurface Weight" in bsdf.inputs:
                bsdf.inputs["Subsurface Weight"].default_value = 0.05
            bc_in = bsdf.inputs["Base Color"]
            if bc_in.is_linked:
                src = bc_in.links[0].from_socket
                hsv = nt.nodes.new("ShaderNodeHueSaturation")
                hsv.inputs["Hue"].default_value = 0.50
                hsv.inputs["Saturation"].default_value = 1.32
                hsv.inputs["Value"].default_value = 1.22
                nt.links.new(src, hsv.inputs["Color"])
                nt.links.new(hsv.outputs["Color"], bc_in)
            else:
                bc_in.default_value = (0.045, 0.38, 0.12, 1.0)
        elif "chitin_dark" in mname:
            bsdf.inputs["Roughness"].default_value = 0.27
            bsdf.inputs["Coat Weight"].default_value = 0.74
            bsdf.inputs["Coat Roughness"].default_value = 0.14
            bc_in = bsdf.inputs["Base Color"]
            if bc_in.is_linked:
                src = bc_in.links[0].from_socket
                hsv = nt.nodes.new("ShaderNodeHueSaturation")
                hsv.inputs["Saturation"].default_value = 1.25
                hsv.inputs["Value"].default_value = 1.20
                nt.links.new(src, hsv.inputs["Color"])
                nt.links.new(hsv.outputs["Color"], bc_in)
        elif "eye_white" in mname:
            bsdf.inputs["Base Color"].default_value = (0.98, 0.98, 0.96, 1.0)
            bsdf.inputs["Roughness"].default_value = 0.06
            bsdf.inputs["Coat Weight"].default_value = 1.0
            bsdf.inputs["Coat Roughness"].default_value = 0.03
        elif "eye_pupil" in mname or "eye_iris" in mname or "eye_limbal" in mname:
            bsdf.inputs["Base Color"].default_value = (0.005, 0.007, 0.010, 1.0)
            bsdf.inputs["Roughness"].default_value = 0.03
            bsdf.inputs["Coat Weight"].default_value = 1.0
            bsdf.inputs["Coat Roughness"].default_value = 0.02
        elif "eye_catchlight" in mname:
            bsdf.inputs["Base Color"].default_value = (1.0, 1.0, 1.0, 1.0)
            bsdf.inputs["Roughness"].default_value = 0.02
            if "Emission Color" in bsdf.inputs:
                bsdf.inputs["Emission Color"].default_value = (1.0, 1.0, 1.0, 1.0)
                bsdf.inputs["Emission Strength"].default_value = 3.4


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
    """Create an aimed studio Area light pointing cleanly at `target`."""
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


def _blender_render_scene(glb_path: Path, raw_png_path: Path, width: int, height: int, samples: int) -> None:
    """Build the full 3D `ants!` studio scene inside Blender and render Cycles RGBA."""
    import bpy
    from mathutils import Vector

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
        gpu_ok = any(d.type == "METAL" for d in prefs.devices)
        if gpu_ok:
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
    scene.view_settings.exposure = -0.04

    # Subtle studio sky dome for glossy clearcoat reflections (background stays transparent).
    world = bpy.data.worlds.new("StudioWorld")
    scene.world = world
    world.use_nodes = True
    wnt = world.node_tree
    wnt.nodes.clear()
    w_out = wnt.nodes.new("ShaderNodeOutputWorld")
    w_bg = wnt.nodes.new("ShaderNodeBackground")
    w_bg.inputs["Strength"].default_value = 0.30
    w_tc = wnt.nodes.new("ShaderNodeTexCoord")
    w_sep = wnt.nodes.new("ShaderNodeSeparateXYZ")
    w_ramp = wnt.nodes.new("ShaderNodeValToRGB")
    w_ramp.color_ramp.elements[0].position = 0.0
    w_ramp.color_ramp.elements[0].color = (0.14, 0.09, 0.05, 1.0)
    e_mid = w_ramp.color_ramp.elements.new(0.45)
    e_mid.color = (0.20, 0.40, 0.78, 1.0)
    w_ramp.color_ramp.elements[2].position = 0.85
    w_ramp.color_ramp.elements[2].color = (0.86, 0.91, 0.99, 1.0)
    wnt.links.new(w_tc.outputs["Generated"], w_sep.inputs["Vector"])
    wnt.links.new(w_sep.outputs["Z"], w_ramp.inputs["Fac"])
    wnt.links.new(w_ramp.outputs["Color"], w_bg.inputs["Color"])
    wnt.links.new(w_bg.outputs["Background"], w_out.inputs["Surface"])

    # Deep rich royal-cobalt / electric-cerulean / emerald-teal + warm burnished bronze sides.
    side_bronze = (0.22, 0.095, 0.028)
    mat_outer = _blender_build_letter_material(
        bpy, "LetterRoyalCobalt",
        face_top=(0.018, 0.135, 0.68),
        face_bot=(0.008, 0.042, 0.34),
        rim_col=(0.11, 0.44, 0.98),
        side_col=side_bronze,
    )
    mat_arch = _blender_build_letter_material(
        bpy, "LetterCeruleanTeal",
        face_top=(0.010, 0.25, 0.60),
        face_bot=(0.006, 0.11, 0.34),
        rim_col=(0.09, 0.62, 0.92),
        side_col=side_bronze,
    )
    mat_t = _blender_build_letter_material(
        bpy, "LetterElectricBlue",
        face_top=(0.014, 0.185, 0.70),
        face_bot=(0.007, 0.062, 0.36),
        rim_col=(0.10, 0.50, 0.98),
        side_col=side_bronze,
    )

    splines = _letter_splines()
    # Punchy, well-spaced ~2.65:1 3D `a n t s !` composition with subtle lively stagger!
    _blender_create_letter_obj(
        bpy, "Letter_a", splines["a"],
        extrude=0.21, bevel_depth=0.036,
        location=(-1.92, 0.06, 0.00), rot_deg=(0.0, 2.5, 4.0),
        scale=(1.02, 1.0, 1.02), material=mat_outer,
    )
    _blender_create_letter_obj(
        bpy, "Letter_n", splines["n"],
        extrude=0.22, bevel_depth=0.038,
        location=(-0.66, 0.12, 0.00), rot_deg=(0.0, 0.0, 0.0),
        scale=(1.03, 1.0, 1.03), material=mat_arch,
    )
    _blender_create_letter_obj(
        bpy, "Letter_t", splines["t"],
        extrude=0.21, bevel_depth=0.035,
        location=(0.50, 0.06, 0.00), rot_deg=(0.0, -3.0, -3.0),
        scale=(1.01, 1.0, 1.01), material=mat_t,
    )
    _blender_create_letter_obj(
        bpy, "Letter_s", splines["s"],
        extrude=0.21, bevel_depth=0.036,
        location=(1.39, 0.04, 0.00), rot_deg=(0.0, 2.0, -4.0),
        scale=(1.02, 1.0, 1.01), material=mat_outer,
    )

    # Dynamic leaning exclamation mark `!` towering with energy on the right.
    bang_parent = bpy.data.objects.new("BangGroup", None)
    bpy.context.collection.objects.link(bang_parent)
    bang_parent.location = (2.29, -0.02, 0.00)
    bang_parent.rotation_euler = (0.0, math.radians(-10.0), math.radians(-5.0))
    for part_name in ("bang_stem", "bang_dot"):
        b_obj = _blender_create_letter_obj(
            bpy, f"Letter_{part_name}", splines[part_name],
            extrude=0.21, bevel_depth=0.040,
            location=(0.0, 0.0, 0.0), rot_deg=(0.0, 0.0, 0.0),
            material=mat_outer,
        )
        b_obj.parent = bang_parent

    # Import our REAL procedural 3D game ant right inside the `'n'` arch!
    before_objs = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=str(glb_path))
    ant_objs = [o for o in bpy.data.objects if o not in before_objs]
    ant_roots = [o for o in ant_objs if o.parent is None]
    ant_holder = bpy.data.objects.new("HeroAntHolder", None)
    bpy.context.collection.objects.link(ant_holder)
    for r in ant_roots:
        r.parent = ant_holder

    # Position ant cleanly forward of `'n'`'s front face (`y = -0.14`) so head,
    # raised hands, AND the entire length of both curved antennae stay 100% unclipped
    # while casting soft grounded shadows onto the glossy `'n'` arch behind them!
    ant_holder.scale = (1.14, 1.14, 1.14)
    ant_holder.location = (-0.66, -0.22, -0.02)
    ant_holder.rotation_euler = (math.radians(-3.0), 0.0, math.radians(3.0))
    _blender_enhance_ant_materials(bpy)

    # Studio lighting matched to our live 3D game engine:
    # 1. 40 deg warm-golden sun key light (upper-left-front)
    _blender_add_area_light(
        bpy, "KeySun40", location=(-3.9, -4.6, 5.2), target=(0.0, 0.0, 0.56),
        energy=960.0, color=(1.0, 0.90, 0.72), size=1.9,
    )
    # 2. Cool sky-blue fill light (upper-right-front)
    _blender_add_area_light(
        bpy, "FillSkyBlue", location=(4.8, -3.6, 3.2), target=(0.0, 0.0, 0.52),
        energy=390.0, color=(0.54, 0.80, 1.0), size=3.4,
    )
    # 3. Crisp warm-gold rim backlight (pops silhouette & bronze sides over dark glass)
    _blender_add_area_light(
        bpy, "RimBackGold", location=(0.5, 3.6, 3.7), target=(0.0, 0.0, 0.62),
        energy=1350.0, color=(1.0, 0.86, 0.60), size=5.2, size_y=1.6,
    )
    # 4. Warm sunlit sand ground-bounce fill from below-front
    _blender_add_area_light(
        bpy, "BounceSand", location=(-0.2, -3.6, -2.2), target=(0.0, 0.0, 0.42),
        energy=210.0, color=(1.0, 0.78, 0.52), size=4.6,
    )
    # 5. Hero catchlight on our 3D ant's glossy eyes, cheeks & curved antennae
    _blender_add_area_light(
        bpy, "AntFaceAccent", location=(-1.12, -2.5, 1.32), target=(-0.66, -0.20, 0.66),
        energy=80.0, color=(1.0, 0.96, 0.88), size=0.85,
    )

    # Slightly angled 50 mm studio camera revealing rich bronze 3D depth with full margins.
    cam_data = bpy.data.cameras.new("LogoCamera")
    cam_data.lens = 50.0
    cam_data.sensor_width = 36.0
    cam_obj = bpy.data.objects.new("LogoCamera", cam_data)
    bpy.context.collection.objects.link(cam_obj)
    cam_pos = Vector((-0.42, -8.80, 1.24))
    cam_target = Vector((0.14, 0.02, 0.62))
    cam_obj.location = cam_pos
    cam_obj.rotation_euler = (cam_target - cam_pos).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam_obj

    scene.render.filepath = str(raw_png_path)
    bpy.ops.render.render(write_still=True)


# ---------------------------------------------------------------------------
# Stage 3 (standard Python): 4x-SSAA downsample, tight drop shadow, crop & save
# ---------------------------------------------------------------------------

def _postprocess_logo(raw_png_path: Path, out_path: Path, target_width: int = 960) -> Tuple[int, int, int]:
    """Crop, 4x-SSAA downsample, add tight grounded drop shadow, and save crisp RGBA PNG."""
    import numpy as np
    from PIL import Image, ImageFilter

    raw = Image.open(raw_png_path).convert("RGBA")
    arr = np.asarray(raw, dtype=np.uint8)
    alpha = arr[:, :, 3]
    ys, xs = np.nonzero(alpha > 4)
    if len(xs) == 0:
        raise RuntimeError("Rendered logo is completely transparent")

    h_raw, w_raw = alpha.shape
    pad_raw = 30
    x0 = max(0, int(xs.min()) - pad_raw)
    y0 = max(0, int(ys.min()) - pad_raw)
    x1 = min(w_raw, int(xs.max()) + 1 + pad_raw)
    y1 = min(h_raw, int(ys.max()) + 1 + pad_raw)
    cropped = raw.crop((x0, y0, x1, y1))

    # Downsample >= 2x linear (>= 4x area supersampling) in premultiplied alpha space.
    cw, ch = cropped.size
    inner_w = target_width - 22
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

    # Tight grounded dark-espresso drop shadow so the logo lifts cleanly off dark glass & terrain.
    margin_l, margin_t, margin_r, margin_b = 10, 8, 16, 18
    canvas_w = inner_w + margin_l + margin_r
    canvas_h = inner_h + margin_t + margin_b

    alpha_canvas = Image.new("L", (canvas_w, canvas_h), 0)
    fg_alpha_img = Image.fromarray(np.clip(a_sm[:, :, 0] * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="L")
    alpha_canvas.paste(fg_alpha_img, (margin_l + 5, margin_t + 7))
    shad_soft = np.asarray(alpha_canvas.filter(ImageFilter.GaussianBlur(radius=5.0)), dtype=np.float32) / 255.0
    shad_tight = np.asarray(alpha_canvas.filter(ImageFilter.GaussianBlur(radius=1.8)), dtype=np.float32) / 255.0
    shad_a = np.clip(0.56 * shad_soft + 0.30 * shad_tight, 0.0, 0.78)

    out_pm = np.zeros((canvas_h, canvas_w, 4), dtype=np.float32)
    out_pm[:, :, 0] = 0.045 * shad_a
    out_pm[:, :, 1] = 0.025 * shad_a
    out_pm[:, :, 2] = 0.020 * shad_a
    out_pm[:, :, 3] = shad_a

    fg_pm = np.zeros((canvas_h, canvas_w, 4), dtype=np.float32)
    fg_pm[margin_t:margin_t + inner_h, margin_l:margin_l + inner_w, :3] = fg[:, :, :3] * fg[:, :, 3:4]
    fg_pm[margin_t:margin_t + inner_h, margin_l:margin_l + inner_w, 3] = fg[:, :, 3]

    inv_a = 1.0 - fg_pm[:, :, 3:4]
    comp_pm = fg_pm + out_pm * inv_a
    comp_a = np.clip(comp_pm[:, :, 3:4], 0.0, 1.0)
    comp_rgb = np.where(comp_a > 1e-4, np.clip(comp_pm[:, :, :3] / np.maximum(comp_a, 1e-4), 0.0, 1.0), 0.0)
    final_u8 = np.clip(np.concatenate([comp_rgb, comp_a], axis=2) * 255.0 + 0.5, 0, 255).astype(np.uint8)

    # Zero ultra-faint shadow tails & zero RGB where alpha==0 for crisp corners + compact PNG.
    final_u8[:, :, 3] = np.where(final_u8[:, :, 3] <= 4, 0, final_u8[:, :, 3])
    final_u8[final_u8[:, :, 3] == 0, :3] = 0
    f_ys, f_xs = np.nonzero(final_u8[:, :, 3] > 0)
    fx0 = max(0, int(f_xs.min()) - 6)
    fy0 = max(0, int(f_ys.min()) - 6)
    fx1 = min(canvas_w, int(f_xs.max()) + 7)
    fy1 = min(canvas_h, int(f_ys.max()) + 7)
    cropped_u8 = final_u8[fy0:fy1, fx0:fx1]

    out_path.parent.mkdir(parents=True, exist_ok=True)
    max_bytes = 200_000
    best_img = Image.fromarray(cropped_u8, mode="RGBA")
    best_img.save(out_path, format="PNG", optimize=True, compress_level=9)
    # If Cycles micro-dither pushes the 32-bit RGBA PNG past 200 KB, gently snap
    # imperceptible LSBs (<= 1.5/255) to stay cleanly under budget with full 32-bit RGBA.
    for rgb_step, alpha_step in ((2, 1), (2, 2), (3, 2), (4, 2)):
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
    target_width: int = 960,
) -> Tuple[int, int, int]:
    """Run the full deterministic 3D `ants!` logo build pipeline."""
    if not blender_bin.is_file():
        found = shutil.which("blender")
        if not found:
            raise FileNotFoundError(f"Blender executable not found at {blender_bin} or on PATH")
        blender_bin = Path(found)

    with tempfile.TemporaryDirectory(prefix="ants_logo_") as tmp_dir:
        tmp = Path(tmp_dir)
        ant_glb = tmp / "hero_worker_ant.glb"
        raw_png = tmp / "logo_raw.png"

        _export_posed_game_ant(ant_glb)
        cmd = [
            str(blender_bin),
            "--background",
            "--factory-startup",
            "--python",
            str(Path(__file__).resolve()),
            "--",
            "--blender-render",
            "--glb",
            str(ant_glb),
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
    p = argparse.ArgumentParser(description="Build the reimagined 3D ants! logo PNG.")
    p.add_argument("--out", type=Path, default=DEFAULT_OUT)
    p.add_argument("--blender", type=Path, default=DEFAULT_BLENDER)
    p.add_argument("--render-width", type=int, default=2300)
    p.add_argument("--render-height", type=int, default=960)
    p.add_argument("--samples", type=int, default=112)
    p.add_argument("--target-width", type=int, default=960)
    p.add_argument("--blender-render", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--glb", type=Path, default=None, help=argparse.SUPPRESS)
    p.add_argument("--raw-out", type=Path, default=None, help=argparse.SUPPRESS)
    return p.parse_args(list(argv))


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    if args.blender_render:
        assert args.glb is not None and args.raw_out is not None
        _blender_render_scene(args.glb, args.raw_out, args.render_width, args.render_height, args.samples)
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
