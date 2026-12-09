"""Build the sculpted 3D desktop app icon from the real in-game Worker Ant head.

Dual-mode deterministic Blender 4.3.2 Cycles generator (100% original 3D assets,
zero 1998 sprite reuse):
  1. Standard Python (`python3 -m tools.ant_models.build_app_icon`):
     - Extracts the real in-game 3D Worker Ant head geometry (`head`, `eyes`,
       `eyelid_left`, `eyelid_right`, `mandibles`, `antenna_left`,
       `antenna_right`, plus subtle `neck_collar` from `body`) directly from
       `tools/ant_models/ant_worker.py` at showcase subdivision.
     - Invokes Blender Cycles (`--blender-render`, transparent film, fixed seed)
       to pose the Worker head in a charismatic 3/4-front hero portrait with
       rich emerald-green satin chitin, conformal warm-yellow eye rims, bold
       glossy pupils + crisp catchlights, deep emerald `chitin_dark` bent
       antennae & sculpted mandibles, mounted directly in front of a bold 3D
       beveled crimson-red spiky starburst backing that catches a soft real
       Cycles contact shadow.
     - Post-processes with 3x premultiplied Lanczos SSAA into:
         * `assets/ui_3d/app_icon_3d.png` (512x512 RGBA PNG, transparent outer)
         * `assets/ui_3d/ants_3d.ico`     (16, 32, 48, 64, 256 RGBA ICO)
       and optionally writes a 4-panel review contact sheet (`--review-out`).
  2. Inside Blender (`--blender-render`): imports the extracted Worker head
     parts, sculpts the 3D beveled red spiky starburst, lights & renders raw
     16-bit RGBA PNG.
"""
from __future__ import annotations

import argparse
import io
import json
import math
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

DEFAULT_PNG_OUT = REPO_ROOT / "assets" / "ui_3d" / "app_icon_3d.png"
DEFAULT_ICO_OUT = REPO_ROOT / "assets" / "ui_3d" / "ants_3d.ico"
DEFAULT_BLENDER = Path("/Applications/Blender.app/Contents/MacOS/Blender")

ICO_SIZES: Tuple[int, ...] = (16, 32, 48, 64, 256)
RGB = Tuple[float, float, float]

# Bold 11-spike asymmetric starburst contour: (angle_deg, tip_radius, valley_radius_after).
# Angles in Blender XZ plane (0=+X right, 90=+Z up, 180=-X left, 270=-Z down).
# Spikes frame BOTH arching antennae cleanly out of valleys so all 11 spikes & both clubbed
# antennae have razor-clear silhouette separation from 512x512 down to 16x16!
STARBURST_SPIKES: Tuple[Tuple[float, float, float], ...] = (
    (7.0,   1.14, 0.68),   # bold right spike
    (38.0,  1.16, 0.66),   # bold upper-right spike (cleanly right of right antenna)
    (89.0,  1.13, 0.64),   # strong upper-center spike framing between both antennae
    (150.0, 1.16, 0.68),   # dramatic upper-left spike (cleanly left of left antenna club!)
    (176.0, 1.04, 0.67),   # energetic mid-left accent spike
    (199.0, 1.14, 0.68),   # bold lower-mid-left spike
    (226.0, 1.18, 0.69),   # dramatic lower-left corner spike
    (255.0, 1.04, 0.68),   # sturdy bottom-left spike
    (284.0, 1.12, 0.67),   # bold bottom spike framing mandibles
    (316.0, 1.17, 0.68),   # dramatic lower-right corner spike
    (343.0, 1.03, 0.67),   # energetic lower-mid-right accent spike
)

HEAD_KEEP_NODES = frozenset({
    "head",
    "eyes",
    "eyelid_left",
    "eyelid_right",
    "mandibles",
    "antenna_left",
    "antenna_right",
})
BODY_KEEP_PARTS = frozenset({"neck_collar", "neck_joint"})


# ---------------------------------------------------------------------------
# Stage 1 (standard Python): extract REAL in-game Worker Ant head geometry
# ---------------------------------------------------------------------------

def _gltf_to_blender_pos(pos):
    """Convert glTF (+X right, +Y up, +Z front) -> Blender (+X right, -Y front, +Z up)."""
    import numpy as np

    out = np.empty_like(pos, dtype=np.float32)
    out[:, 0] = pos[:, 0]
    out[:, 1] = -pos[:, 2]
    out[:, 2] = pos[:, 1]
    return out


def _extract_worker_head_bundle(bundle_dir: Path) -> Path:
    """Build `ant_worker` at showcase LOD and export only its real head/neck parts."""
    import numpy as np
    from tools.ant_models.ant_worker import build_worker

    scene = build_worker(blink=0.0, lod="showcase")

    raw_parts: List[Dict[str, object]] = []
    cranium_pos = None
    eye_centers: Dict[str, "np.ndarray"] = {}
    pupil_centers: Dict[str, "np.ndarray"] = {}

    for node_name, parts in scene.nodes.items():
        if not parts:
            continue
        if node_name not in HEAD_KEEP_NODES and node_name != "body":
            continue
        mat = scene.get_world_matrix(node_name)
        for p in parts:
            if node_name == "body" and p.name not in BODY_KEEP_PARTS:
                continue
            wp = p.transform(mat) if mat is not None else p
            b_pos = _gltf_to_blender_pos(wp.positions)
            if p.name == "cranium":
                cranium_pos = b_pos
            elif p.name == "sclera_left":
                eye_centers["left"] = 0.5 * (b_pos.min(axis=0) + b_pos.max(axis=0))
            elif p.name == "sclera_right":
                eye_centers["right"] = 0.5 * (b_pos.min(axis=0) + b_pos.max(axis=0))
            elif p.name == "pupil_left":
                pupil_centers["left"] = 0.5 * (b_pos.min(axis=0) + b_pos.max(axis=0))
            elif p.name == "pupil_right":
                pupil_centers["right"] = 0.5 * (b_pos.min(axis=0) + b_pos.max(axis=0))
            raw_parts.append({
                "node": node_name,
                "name": p.name,
                "material": p.material,
                "pos": b_pos,
                "idx": wp.indices.astype(np.uint32),
                "col": wp.colors.astype(np.float32),
            })

    if cranium_pos is None or not raw_parts:
        raise RuntimeError("Failed to extract cranium from tools.ant_models.ant_worker")

    # Center cleanly around the cranium bounding center so posing rotates around the skull.
    center = 0.5 * (cranium_pos.min(axis=0) + cranium_pos.max(axis=0))

    # Paint a seamless 360-deg conformal perimeter weight into sclera vertex colors so the warm
    # golden-yellow eye rim wraps around the exact Worker eye contour with zero cranium clipping!
    # Also gently enlarge pupils (+16%) and catchlights (+25%) around their own centers for 32px pop.
    for entry in raw_parts:
        pname = str(entry["name"])
        pos = entry["pos"]
        tag = "left" if pname.endswith("_left") else ("right" if pname.endswith("_right") else "")
        if not tag or tag not in eye_centers or tag not in pupil_centers:
            continue
        ec = eye_centers[tag]
        pc = pupil_centers[tag]
        if pname.startswith("sclera_"):
            # Normalized ellipsoid coordinates around sclera center.
            rel = pos - ec
            span = np.maximum(1e-5, 0.5 * (pos.max(axis=0) - pos.min(axis=0)))
            rn = rel / span
            rn_len = np.maximum(1e-5, np.linalg.norm(rn, axis=1, keepdims=True))
            rn_dir = rn / rn_len
            fwd = (pc - ec) / span
            fwd /= max(1e-5, float(np.linalg.norm(fwd)))
            cos_ang = np.clip(rn_dir @ fwd, -1.0, 1.0)
            # Store cos_ang in R channel (1.0 at pupil axis -> 0.0 at sclera equator).
            # Outer golden-yellow rim wraps smoothly around the perimeter (cos_ang <= 0.72)!
            col = np.column_stack([cos_ang, cos_ang, cos_ang]).astype(np.float32)
            entry["col"] = col
        elif pname.startswith(("pupil_", "iris_", "limbal_")):
            # Heroic bold pupils (~1.20x) centered conformally on each eye axis.
            rel_p = pos - pc
            fwd_w = pc - ec
            fwd_w /= max(1e-5, float(np.linalg.norm(fwd_w)))
            # Scale tangentially 1.22x and push slightly forward along optical axis to hug sclera cleanly.
            along = (rel_p @ fwd_w)[:, None] * fwd_w[None, :]
            tang = rel_p - along
            entry["pos"] = (pc + tang * 1.22 + along * 1.08 + fwd_w * 0.0018).astype(np.float32)
        elif pname.startswith("catchlight_main_"):
            cc = 0.5 * (pos.min(axis=0) + pos.max(axis=0))
            fwd_w = pc - ec
            fwd_w /= max(1e-5, float(np.linalg.norm(fwd_w)))
            # Crisp, luminous upper-left catchlight sparkle sized cleanly for both 512px and 32px!
            entry["pos"] = (cc + (pos - cc) * 1.55 + fwd_w * 0.0045 + np.array([-0.004, 0.0, 0.004], dtype=np.float32)).astype(np.float32)

    manifest: List[Dict[str, object]] = []
    arrays: Dict[str, "np.ndarray"] = {}
    for idx, entry in enumerate(raw_parts):
        key = f"p{idx:02d}"
        pos_centered = (entry["pos"] - center).astype(np.float32)
        if entry["name"] in ("neck_collar", "neck_joint"):
            # Tuck solid anatomical neck collar snugly into the lower-rear jawline (zero dangling loop!).
            nc = 0.5 * (pos_centered.min(axis=0) + pos_centered.max(axis=0))
            pos_centered = nc + (pos_centered - nc) * np.array([0.84, 0.84, 0.62], dtype=np.float32)
            pos_centered[:, 1] += 0.022
            pos_centered[:, 2] += 0.044
        arrays[f"{key}_pos"] = pos_centered
        arrays[f"{key}_idx"] = entry["idx"]
        arrays[f"{key}_col"] = entry["col"]
        manifest.append({
            "key": key,
            "node": entry["node"],
            "name": entry["name"],
            "material": entry["material"],
        })

    bundle_dir.mkdir(parents=True, exist_ok=True)
    npz_path = bundle_dir / "worker_head.npz"
    meta_path = bundle_dir / "worker_head.json"
    np.savez(npz_path, **arrays)
    meta_path.write_text(json.dumps({"parts": manifest}, indent=2), encoding="utf-8")
    return meta_path


# ---------------------------------------------------------------------------
# Stage 2 (inside Blender Cycles): shaders, starburst badge, head rig & render
# ---------------------------------------------------------------------------

def _map_range(nt, val_out, fmin: float, fmax: float, tmin: float = 0.0, tmax: float = 1.0, *, interp: str = "SMOOTHSTEP"):
    n = nt.nodes.new("ShaderNodeMapRange")
    n.interpolation_type = interp
    n.inputs["From Min"].default_value = fmin
    n.inputs["From Max"].default_value = fmax
    n.inputs["To Min"].default_value = tmin
    n.inputs["To Max"].default_value = tmax
    n.clamp = True
    nt.links.new(val_out, n.inputs["Value"])
    return n.outputs["Result"]


def _mix_rgba(nt, fac_out, a, b, *, blend_type: str = "MIX"):
    n = nt.nodes.new("ShaderNodeMix")
    n.data_type = "RGBA"
    n.blend_type = blend_type
    if isinstance(fac_out, (int, float)):
        n.inputs["Factor"].default_value = float(fac_out)
    else:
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
    if isinstance(a, (int, float)):
        n.inputs[0].default_value = float(a)
    else:
        nt.links.new(a, n.inputs[0])
    if b is not None:
        if isinstance(b, (int, float)):
            n.inputs[1].default_value = float(b)
        else:
            nt.links.new(b, n.inputs[1])
    return n.outputs["Value"]


def _noise(nt, vec_out, scale: float, detail: float = 6.0, rough: float = 0.65):
    n = nt.nodes.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = scale
    n.inputs["Detail"].default_value = detail
    n.inputs["Roughness"].default_value = rough
    nt.links.new(vec_out, n.inputs["Vector"])
    return n.outputs["Fac"]


def _set_input(node, name: str, value) -> None:
    if name in node.inputs:
        node.inputs[name].default_value = value


def _build_emerald_chitin_material(bpy_mod):
    """Deep, lush emerald-green satin chitin matching the naturalized in-game Green Worker ant."""
    mat = bpy_mod.data.materials.new("EmeraldWorkerChitin")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    geom = nt.nodes.new("ShaderNodeNewGeometry")
    tc = nt.nodes.new("ShaderNodeTexCoord")
    sep_nrm = nt.nodes.new("ShaderNodeSeparateXYZ")
    sep_obj = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(geom.outputs["Normal"], sep_nrm.inputs["Vector"])
    nt.links.new(tc.outputs["Object"], sep_obj.inputs["Vector"])

    # Lush jewel-forest emerald shading: rich deep forest lower jaw -> vibrant emerald crown (zero pastel mint!).
    vert_grad = _map_range(nt, sep_obj.outputs["Z"], -0.22, 0.22, 0.0, 1.0)
    up_bias = _map_range(nt, sep_nrm.outputs["Z"], -0.50, 0.85, 0.0, 1.0)
    grad_fac = _math(nt, "MULTIPLY", _math(nt, "ADD", vert_grad, up_bias), 0.5)
    base_col = _mix_rgba(nt, grad_fac, (0.008, 0.088, 0.026), (0.036, 0.305, 0.082))

    # Subtle biological chitin variation so close-up carapace feels genuinely organic.
    n_macro = _noise(nt, tc.outputs["Object"], 16.0, detail=5.0, rough=0.58)
    mottle_col = _mix_rgba(nt, _map_range(nt, n_macro, 0.30, 0.72, 0.0, 0.26), base_col, (0.056, 0.385, 0.095))

    # Grazing Fresnel emerald rim lift keeps the rounded cranium crisp against red spikes.
    lw = nt.nodes.new("ShaderNodeLayerWeight")
    lw.inputs["Blend"].default_value = 0.26
    rim_col = _mix_rgba(nt, _map_range(nt, lw.outputs["Facing"], 0.45, 0.92, 0.0, 0.32), mottle_col, (0.072, 0.430, 0.120))

    # Modulate by the Worker cranium's sculpted vertex AO colors (orbital cups & cheek apples).
    vcol = nt.nodes.new("ShaderNodeAttribute")
    vcol.attribute_name = "Col"
    with_vcol = _mix_rgba(nt, 0.78, rim_col, vcol.outputs["Color"], blend_type="MULTIPLY")

    # Cycles contact AO in eye sockets, antenna bases, and jaw seam.
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples = 12
    ao.inputs["Distance"].default_value = 0.24
    nt.links.new(with_vcol, ao.inputs["Color"])
    final_col = _mix_rgba(nt, _map_range(nt, ao.outputs["AO"], 0.24, 0.86, 0.70, 0.0), with_vcol, (0.003, 0.026, 0.010))
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Satin biological chitin: controlled specular highlight (no washed-out chalky glare!).
    n_fine = _noise(nt, tc.outputs["Object"], 72.0, detail=7.0, rough=0.68)
    nt.links.new(_map_range(nt, n_fine, 0.25, 0.75, 0.34, 0.46), bsdf.inputs["Roughness"])
    _set_input(bsdf, "Metallic", 0.0)
    _set_input(bsdf, "Specular IOR Level", 0.42)
    _set_input(bsdf, "Coat Weight", 0.36)
    _set_input(bsdf, "Coat Roughness", 0.16)
    _set_input(bsdf, "Coat IOR", 1.52)
    _set_input(bsdf, "Subsurface Weight", 0.05)
    _set_input(bsdf, "Subsurface Scale", 0.014)

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.075
    bump.inputs["Distance"].default_value = 0.004
    nt.links.new(n_fine, bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _build_dark_chitin_material(
    bpy_mod, name: str, *, base_lo: RGB, base_hi: RGB, rough_lo: float = 0.28, rough_hi: float = 0.38, coat: float = 0.40,
):
    """Deep emerald `chitin_dark` satin chitin for antennae, mandibles, neck, and socket eyeliner."""
    mat = bpy_mod.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    tc = nt.nodes.new("ShaderNodeTexCoord")
    lw = nt.nodes.new("ShaderNodeLayerWeight")
    lw.inputs["Blend"].default_value = 0.30
    n_micro = _noise(nt, tc.outputs["Object"], 64.0, detail=6.0, rough=0.64)

    col = _mix_rgba(nt, _map_range(nt, lw.outputs["Facing"], 0.42, 0.92, 0.0, 0.46), base_lo, base_hi)
    nt.links.new(col, bsdf.inputs["Base Color"])
    nt.links.new(_map_range(nt, n_micro, 0.25, 0.75, rough_lo, rough_hi), bsdf.inputs["Roughness"])
    _set_input(bsdf, "Metallic", 0.0)
    _set_input(bsdf, "Specular IOR Level", 0.44)
    _set_input(bsdf, "Coat Weight", coat)
    _set_input(bsdf, "Coat Roughness", 0.16)

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.05
    bump.inputs["Distance"].default_value = 0.003
    nt.links.new(n_micro, bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _build_sclera_with_yellow_rim_material(bpy_mod):
    """Bright warm-ivory optical sclera with a crisp, seamless 360-deg warm-yellow outer rim.

    Uses the exact normalized eye-axis `Col` attribute computed from the Worker Ant's real
    sclera/pupil geometry, guaranteeing zero forehead clipping or nose-bridge poke-through
    while making the golden-yellow eye rims pop unmistakably from 512px down to 16px!
    """
    mat = bpy_mod.data.materials.new("IconEyeScleraYellowRim")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    vcol = nt.nodes.new("ShaderNodeAttribute")
    vcol.attribute_name = "Col"
    sep = nt.nodes.new("ShaderNodeSeparateColor")
    nt.links.new(vcol.outputs["Color"], sep.inputs["Color"])

    # Outer golden-yellow rim band where cos_ang drops below ~0.76 (smooth crisp transition 0.77 -> 0.66),
    # deepening to warm honey-amber at the outer socket crease (0.56 -> 0.34).
    rim_mask = _map_range(nt, sep.outputs["Red"], 0.66, 0.77, 1.0, 0.0)
    outer_edge = _map_range(nt, sep.outputs["Red"], 0.34, 0.58, 1.0, 0.0)

    yellow_band = _mix_rgba(nt, outer_edge, (1.00, 0.66, 0.006), (0.82, 0.34, 0.004))
    sclera_ivory = (0.98, 0.97, 0.91)
    base_col = _mix_rgba(nt, rim_mask, sclera_ivory, yellow_band)
    nt.links.new(base_col, bsdf.inputs["Base Color"])

    # Warm rich golden emission on the rim keeps it unmistakably yellow under AgX & at 32px!
    emit_col = _mix_rgba(nt, rim_mask, (0.98, 0.97, 0.92), (1.00, 0.62, 0.005))
    nt.links.new(emit_col, bsdf.inputs["Emission Color"])
    nt.links.new(_map_range(nt, rim_mask, 0.0, 1.0, 0.05, 0.32), bsdf.inputs["Emission Strength"])

    nt.links.new(_map_range(nt, rim_mask, 0.0, 1.0, 0.14, 0.28), bsdf.inputs["Roughness"])
    _set_input(bsdf, "Specular IOR Level", 0.34)
    _set_input(bsdf, "Coat Weight", 0.36)
    _set_input(bsdf, "Coat Roughness", 0.12)

    # Subtle sculpted ridge step right along the inner border of the golden-yellow eye rim!
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.24
    bump.inputs["Distance"].default_value = 0.006
    nt.links.new(rim_mask, bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _build_pupil_material(bpy_mod):
    """Deep velvety-glossy jet-black eye pupil (zero distracting secondary glare so catchlight pops)."""
    mat = bpy_mod.data.materials.new("IconEyePupil")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    _set_input(bsdf, "Base Color", (0.004, 0.005, 0.007, 1.0))
    _set_input(bsdf, "Roughness", 0.18)
    _set_input(bsdf, "Specular IOR Level", 0.12)
    _set_input(bsdf, "Coat Weight", 0.0)
    return mat


def _build_catchlight_material(bpy_mod):
    """Crisp pure white eye catchlight sparkle."""
    mat = bpy_mod.data.materials.new("IconEyeCatchlight")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    _set_input(bsdf, "Base Color", (1.0, 1.0, 1.0, 1.0))
    _set_input(bsdf, "Roughness", 0.02)
    _set_input(bsdf, "Emission Color", (1.0, 1.0, 1.0, 1.0))
    _set_input(bsdf, "Emission Strength", 2.2)
    return mat


def _build_starburst_scarlet_material(bpy_mod):
    """Rich velvety scarlet-crimson satin enamel shader (zero blown-out white glare!)."""
    mat = bpy_mod.data.materials.new("StarburstScarlet")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    geom = nt.nodes.new("ShaderNodeNewGeometry")
    sep_pos = nt.nodes.new("ShaderNodeSeparateXYZ")
    sep_nrm = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(geom.outputs["Position"], sep_pos.inputs["Vector"])
    nt.links.new(geom.outputs["Normal"], sep_nrm.inputs["Vector"])

    r2 = _math(
        nt,
        "ADD",
        _math(nt, "MULTIPLY", sep_pos.outputs["X"], sep_pos.outputs["X"]),
        _math(nt, "MULTIPLY", sep_pos.outputs["Z"], sep_pos.outputs["Z"]),
    )
    rad_t = _map_range(nt, _math(nt, "SQRT", r2), 0.20, 1.12, 0.0, 1.0)
    up_t = _map_range(nt, sep_pos.outputs["Z"], -1.05, 1.05, 0.0, 1.0)
    front_mask = _map_range(nt, sep_nrm.outputs["Y"], -0.25, -0.78, 0.0, 1.0)

    # Blazing jewel scarlet-crimson center -> deep blood-crimson tips (pure low-GB keeps AgX true crimson!).
    face_scarlet = _mix_rgba(nt, rad_t, (0.90, 0.005, 0.006), (0.52, 0.002, 0.005))
    face_lit = _mix_rgba(nt, up_t, (0.44, 0.002, 0.004), face_scarlet)
    # Beveled edge drops cleanly into deep velvety ruby-maroon for crisp silhouette contrast!
    with_bevel = _mix_rgba(nt, front_mask, (0.13, 0.001, 0.003), face_lit)

    # Strong Cycles contact AO directly behind the 3D ant head casts a rich grounded shadow!
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples = 16
    ao.inputs["Distance"].default_value = 0.62
    nt.links.new(with_bevel, ao.inputs["Color"])
    final_col = _mix_rgba(nt, _map_range(nt, ao.outputs["AO"], 0.24, 0.90, 0.78, 0.0), with_bevel, (0.030, 0.001, 0.002))
    nt.links.new(final_col, bsdf.inputs["Base Color"])

    # Velvety satin enamel: sculptural crimson bevel catch with zero pale washout!
    n_enamel = _noise(nt, geom.outputs["Position"], 32.0, detail=6.0, rough=0.64)
    nt.links.new(_map_range(nt, n_enamel, 0.25, 0.75, 0.46, 0.58), bsdf.inputs["Roughness"])
    _set_input(bsdf, "Metallic", 0.0)
    _set_input(bsdf, "Specular IOR Level", 0.18)
    _set_input(bsdf, "Coat Weight", 0.08)
    _set_input(bsdf, "Coat Roughness", 0.36)
    # Subtle inner crimson glow keeps shadow sides lush scarlet-crimson instead of dull terracotta.
    _set_input(bsdf, "Emission Color", (0.86, 0.004, 0.006, 1.0))
    _set_input(bsdf, "Emission Strength", 0.09)

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.045
    bump.inputs["Distance"].default_value = 0.004
    nt.links.new(n_enamel, bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def _build_starburst_rim_material(bpy_mod):
    """Deep oxblood-ruby outer beveled collar for crisp separation on light & dark desktops."""
    mat = bpy_mod.data.materials.new("StarburstRubyRim")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    lw = nt.nodes.new("ShaderNodeLayerWeight")
    lw.inputs["Blend"].default_value = 0.28
    col = _mix_rgba(nt, _map_range(nt, lw.outputs["Facing"], 0.35, 0.90, 0.0, 0.40), (0.095, 0.002, 0.004), (0.24, 0.006, 0.009))
    nt.links.new(col, bsdf.inputs["Base Color"])
    _set_input(bsdf, "Roughness", 0.44)
    _set_input(bsdf, "Metallic", 0.04)
    _set_input(bsdf, "Specular IOR Level", 0.24)
    _set_input(bsdf, "Coat Weight", 0.12)
    _set_input(bsdf, "Coat Roughness", 0.36)
    return mat


def _starburst_perimeter_points(scale: float = 1.0, valley_boost: float = 0.0) -> List[Tuple[float, float]]:
    """Return alternating (tip, valley) 2D points in Blender XZ plane."""
    n = len(STARBURST_SPIKES)
    pts: List[Tuple[float, float]] = []
    for i, (deg, r_tip, r_val) in enumerate(STARBURST_SPIKES):
        a_tip = math.radians(deg)
        pts.append((r_tip * scale * math.cos(a_tip), r_tip * scale * math.sin(a_tip)))

        next_deg = STARBURST_SPIKES[(i + 1) % n][0]
        if next_deg <= deg:
            next_deg += 360.0
        a_val = math.radians(0.5 * (deg + next_deg))
        rv = (r_val + valley_boost) * scale
        pts.append((rv * math.cos(a_val), rv * math.sin(a_val)))
    return pts


def _build_starburst_mesh(
    bpy_mod,
    name: str,
    *,
    scale: float,
    valley_boost: float,
    y_center_front: float,
    y_rim_front: float,
    y_back: float,
    bevel_inset: float,
    bevel_depth: float,
    material,
):
    """Build a watertight sculpted 3D faceted-pillow starburst badge with crisp beveled edges."""
    import bmesh

    pts = _starburst_perimeter_points(scale=scale, valley_boost=valley_boost)
    m = len(pts)

    ring_specs = [
        (1.000, y_back),
        (1.000, y_rim_front + bevel_depth * 2.2),
        (1.000 - bevel_inset * 0.28, y_rim_front + bevel_depth * 0.95),
        (1.000 - bevel_inset * 0.78, y_rim_front + bevel_depth * 0.20),
        (1.000 - bevel_inset * 1.32, y_rim_front),
        (0.620, 0.42 * y_rim_front + 0.58 * y_center_front),
    ]

    bm = bmesh.new()
    rings = []
    for r_scale, y_val in ring_specs:
        ring_verts = []
        for idx, (px, pz) in enumerate(pts):
            is_tip = (idx % 2 == 0)
            ridge_dy = (-0.012 if is_tip else +0.008) if r_scale < 0.96 else 0.0
            ring_verts.append(bm.verts.new((px * r_scale, y_val + ridge_dy, pz * r_scale)))
        rings.append(ring_verts)

    center_front = bm.verts.new((0.0, y_center_front, 0.0))
    center_back = bm.verts.new((0.0, y_back, 0.0))

    for r_idx in range(len(rings) - 1):
        r0 = rings[r_idx]
        r1 = rings[r_idx + 1]
        for i in range(m):
            ni = (i + 1) % m
            bm.faces.new((r0[i], r0[ni], r1[ni], r1[i]))

    inner_front = rings[-1]
    outer_back = rings[0]
    for i in range(m):
        ni = (i + 1) % m
        bm.faces.new((inner_front[i], inner_front[ni], center_front))
        bm.faces.new((outer_back[ni], outer_back[i], center_back))

    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy_mod.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()

    for poly in mesh.polygons:
        poly.use_smooth = True
    mesh.materials.append(material)

    obj = bpy_mod.data.objects.new(name, mesh)
    bpy_mod.context.collection.objects.link(obj)
    return obj


def _import_worker_head_in_blender(bpy_mod, meta_path: Path):
    """Instantiate our real Worker Ant head MeshParts into Blender with macro subdivision & shaders."""
    import numpy as np

    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    npz = np.load(meta_path.with_suffix(".npz"))

    mat_emerald = _build_emerald_chitin_material(bpy_mod)
    # Deep emerald `chitin_dark` aligned with tools/ant_models/materials.py TEAM_COLORS["green"]["chitin_dark"]
    # (sRGB [0.19, 0.44, 0.29] -> linear (0.030, 0.162, 0.068)) so antennae, mandibles, and neck match live 3D ants.
    mat_antenna = _build_dark_chitin_material(
        bpy_mod, "AntennaEmeraldDark", base_lo=(0.014, 0.082, 0.034), base_hi=(0.042, 0.215, 0.090), rough_lo=0.28, rough_hi=0.38, coat=0.40,
    )
    mat_mandible = _build_dark_chitin_material(
        bpy_mod, "MandibleEmeraldDark", base_lo=(0.016, 0.090, 0.038), base_hi=(0.045, 0.230, 0.096), rough_lo=0.26, rough_hi=0.36, coat=0.40,
    )
    mat_socket = _build_dark_chitin_material(
        bpy_mod, "EyeSocketLiner", base_lo=(0.005, 0.026, 0.011), base_hi=(0.016, 0.064, 0.028), rough_lo=0.45, rough_hi=0.55, coat=0.10,
    )
    mat_neck = _build_dark_chitin_material(
        bpy_mod, "NeckEmeraldDark", base_lo=(0.012, 0.068, 0.029), base_hi=(0.030, 0.162, 0.068), rough_lo=0.38, rough_hi=0.48, coat=0.24,
    )
    mat_sclera = _build_sclera_with_yellow_rim_material(bpy_mod)
    mat_pupil = _build_pupil_material(bpy_mod)
    mat_catch = _build_catchlight_material(bpy_mod)

    rig = bpy_mod.data.objects.new("AntHeadRig", None)
    bpy_mod.context.collection.objects.link(rig)

    for entry in meta["parts"]:
        key = str(entry["key"])
        node_name = str(entry["node"])
        part_name = str(entry["name"])
        mat_name = str(entry["material"])

        pos = npz[f"{key}_pos"]
        idx = npz[f"{key}_idx"].reshape(-1, 3)
        col = npz[f"{key}_col"]

        verts = [(float(v[0]), float(v[1]), float(v[2])) for v in pos]
        faces = [(int(f[0]), int(f[1]), int(f[2])) for f in idx]

        mesh = bpy_mod.data.meshes.new(f"Worker_{part_name}")
        mesh.from_pydata(verts, [], faces)
        mesh.update()

        if len(col) == len(verts):
            c_attr = mesh.color_attributes.new(name="Col", type="FLOAT_COLOR", domain="POINT")
            flat_rgba = np.ones((len(verts), 4), dtype=np.float32)
            flat_rgba[:, :3] = col
            c_attr.data.foreach_set("color", flat_rgba.reshape(-1))

        for poly in mesh.polygons:
            poly.use_smooth = True

        if part_name.startswith("eye_socket_rim_"):
            mesh.materials.append(mat_socket)
        elif mat_name == "eye_white":
            mesh.materials.append(mat_sclera)
        elif mat_name in ("eye_pupil", "eye_iris", "eye_limbal"):
            mesh.materials.append(mat_pupil)
        elif mat_name == "eye_catchlight":
            mesh.materials.append(mat_catch)
        elif node_name in ("antenna_left", "antenna_right"):
            mesh.materials.append(mat_antenna)
        elif node_name == "mandibles" or part_name == "mouth_cleft":
            mesh.materials.append(mat_mandible)
        elif node_name == "body":
            mesh.materials.append(mat_neck)
        else:
            mesh.materials.append(mat_emerald)

        obj = bpy_mod.data.objects.new(f"Worker_{part_name}", mesh)
        bpy_mod.context.collection.objects.link(obj)
        obj.parent = rig

        # Catmull-Clark smooth subdivision for silky macro silhouette with zero faceting.
        sub = obj.modifiers.new(name="MacroSubsurf", type="SUBSURF")
        sub.levels = 2
        sub.render_levels = 2

    return rig


def _blender_add_area_light(
    bpy_mod,
    name: str,
    location: RGB,
    target: RGB,
    *,
    energy: float,
    color: RGB,
    size: float,
    size_y: Optional[float] = None,
):
    from mathutils import Vector

    ld = bpy_mod.data.lights.new(name=name, type="AREA")
    ld.energy = energy
    ld.color = color
    ld.size = size
    if size_y is not None:
        ld.shape = "RECTANGLE"
        ld.size_y = size_y
    else:
        ld.shape = "DISK"
    lo = bpy_mod.data.objects.new(name, ld)
    bpy_mod.context.collection.objects.link(lo)
    lo.location = location
    lo.rotation_euler = (Vector(target) - Vector(location)).to_track_quat("-Z", "Y").to_euler()
    return lo


def _blender_render_scene(meta_path: Path, raw_png_path: Path, render_size: int, samples: int) -> None:
    """Assemble our real Worker Ant head + sculpted 3D red spiky starburst and render Cycles RGBA."""
    import bpy
    from mathutils import Vector

    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples = samples
    sc.cycles.seed = 42
    sc.cycles.use_adaptive_sampling = True
    sc.cycles.adaptive_threshold = 0.010
    sc.cycles.max_bounces = 8
    sc.cycles.diffuse_bounces = 4
    sc.cycles.glossy_bounces = 4
    sc.cycles.use_denoising = True
    try:
        sc.cycles.denoiser = "OPENIMAGEDENOISE"
    except Exception:
        pass

    try:
        prefs = bpy.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "METAL"
        prefs.get_devices()
        has_metal = any(d.type == "METAL" for d in prefs.devices)
        for d in prefs.devices:
            d.use = d.type == "METAL"
        sc.cycles.device = "GPU" if has_metal else "CPU"
    except Exception:
        sc.cycles.device = "CPU"

    sc.render.resolution_x = render_size
    sc.render.resolution_y = render_size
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
    sc.view_settings.exposure = 0.06

    # Balanced outdoor-studio ambient dome (rich emerald shadows without chalky sky glare).
    world = bpy.data.worlds.new("AppIconStudioWorld")
    sc.world = world
    world.use_nodes = True
    wnt = world.node_tree
    wnt.nodes.clear()
    w_out = wnt.nodes.new("ShaderNodeOutputWorld")
    w_bg = wnt.nodes.new("ShaderNodeBackground")
    w_bg.inputs["Strength"].default_value = 0.24
    w_tc = wnt.nodes.new("ShaderNodeTexCoord")
    w_sep = wnt.nodes.new("ShaderNodeSeparateXYZ")
    w_ramp = wnt.nodes.new("ShaderNodeValToRGB")
    elems = w_ramp.color_ramp.elements
    elems[0].position, elems[0].color = 0.0, (0.10, 0.08, 0.07, 1.0)
    elems.new(0.48).color = (0.32, 0.38, 0.44, 1.0)
    elems[2].position, elems[2].color = 0.90, (0.78, 0.82, 0.88, 1.0)
    wnt.links.new(w_tc.outputs["Generated"], w_sep.inputs["Vector"])
    wnt.links.new(w_sep.outputs["Z"], w_ramp.inputs["Fac"])
    wnt.links.new(w_ramp.outputs["Color"], w_bg.inputs["Color"])
    wnt.links.new(w_bg.outputs["Background"], w_out.inputs["Surface"])

    # 1. Bold sculpted 3D crimson-red spiky starburst backing + deep ruby outer beveled collar.
    mat_scarlet = _build_starburst_scarlet_material(bpy)
    mat_ruby_rim = _build_starburst_rim_material(bpy)

    _build_starburst_mesh(
        bpy,
        "StarburstMain",
        scale=1.00,
        valley_boost=0.0,
        y_center_front=0.22,
        y_rim_front=0.27,
        y_back=0.46,
        bevel_inset=0.044,
        bevel_depth=0.036,
        material=mat_scarlet,
    )
    _build_starburst_mesh(
        bpy,
        "StarburstRubyCollar",
        scale=1.055,
        valley_boost=0.022,
        y_center_front=0.29,
        y_rim_front=0.33,
        y_back=0.50,
        bevel_inset=0.034,
        bevel_depth=0.032,
        material=mat_ruby_rim,
    )

    # 2. Real in-game 3D Worker Ant head posed heroically in front of the red starburst!
    head_rig = _import_worker_head_in_blender(bpy, meta_path)
    # Scaled boldly to fill ~68-72% of the 512x512 canvas so it commands the icon at every size!
    head_rig.scale = (3.24, 3.24, 3.24)
    head_rig.location = (-0.015, -0.14, -0.11)
    # Charismatic 3/4-front portrait angle: turned slightly right (+Z yaw), jaunty tilt (-Y roll).
    head_rig.rotation_euler = (
        math.radians(6.5),
        math.radians(-8.0),
        math.radians(19.0),
    )

    # 3. Sculptural 4-point hero portrait lighting (angled to carve emerald sheen & soft contact shadow
    #    on the red starburst without blowing flat mirror glare onto the starburst face!).
    _blender_add_area_light(
        bpy, "HeroSunKey", location=(-3.4, -2.5, 3.7), target=(0.0, 0.05, -0.02),
        energy=940.0, color=(1.0, 0.94, 0.84), size=1.15,
    )
    _blender_add_area_light(
        bpy, "CoolSkyFill", location=(3.6, -2.3, 1.5), target=(0.0, 0.0, 0.0),
        energy=255.0, color=(0.74, 0.88, 1.0), size=2.4,
    )
    _blender_add_area_light(
        bpy, "CrownRim", location=(-0.2, 2.0, 3.3), target=(0.0, -0.05, 0.14),
        energy=880.0, color=(1.0, 0.96, 0.88), size=3.4, size_y=1.1,
    )
    _blender_add_area_light(
        bpy, "ChinBounce", location=(0.3, -2.6, -2.8), target=(0.0, -0.10, -0.22),
        energy=260.0, color=(1.0, 0.86, 0.68), size=2.4,
    )

    # 4. Tight telephoto 85mm framing so the starburst fills ~92-95% of 512x512 cleanly!
    cam_data = bpy.data.cameras.new("IconCamera")
    cam_data.lens = 85.0
    cam_data.sensor_width = 36.0
    cam_obj = bpy.data.objects.new("IconCamera", cam_data)
    bpy.context.collection.objects.link(cam_obj)
    cam_pos = Vector((0.0, -5.68, 0.02))
    cam_target = Vector((0.0, 0.0, 0.00))
    cam_obj.location = cam_pos
    cam_obj.rotation_euler = (cam_target - cam_pos).to_track_quat("-Z", "Y").to_euler()
    sc.camera = cam_obj

    sc.render.filepath = str(raw_png_path)
    bpy.ops.render.render(write_still=True)


# ---------------------------------------------------------------------------
# Stage 3 (standard Python): premultiplied SSAA, PNG, multi-size ICO & review
# ---------------------------------------------------------------------------

def _premul_resize_u8(img, size: Tuple[int, int]):
    """Resize an RGBA PIL image with premultiplied-alpha LANCZOS (zero edge fringes)."""
    import numpy as np
    from PIL import Image

    arr = np.asarray(img.convert("RGBA"), dtype=np.float32) / 255.0
    pm = np.concatenate([arr[:, :, :3] * arr[:, :, 3:4], arr[:, :, 3:4]], axis=2)
    pm_img = Image.fromarray(np.clip(pm * 255.0 + 0.5, 0, 255).astype(np.uint8), mode="RGBA")
    sm = np.asarray(pm_img.resize(size, Image.Resampling.LANCZOS), dtype=np.float32) / 255.0
    a = sm[:, :, 3:4]
    rgb = np.where(a > 1e-4, np.clip(sm[:, :, :3] / np.maximum(a, 1e-4), 0.0, 1.0), 0.0)
    u8 = np.clip(np.concatenate([rgb, a], axis=2) * 255.0 + 0.5, 0, 255).astype(np.uint8)
    u8[:, :, 3] = np.where(u8[:, :, 3] <= 3, 0, u8[:, :, 3])
    u8[u8[:, :, 3] == 0, :3] = 0
    return u8


def _bitmap_frame(image) -> bytes:
    """Encode an RGBA frame as a 32-bit BGRA ICO bitmap + 1-bit transparency mask."""
    w, h = image.size
    px = image.load()
    pixels = b"".join(
        bytes((px[x, y][2], px[x, y][1], px[x, y][0], px[x, y][3]))
        for y in range(h - 1, -1, -1)
        for x in range(w)
    )
    stride = (w + 31) // 32 * 4
    mask = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray(stride)
        for x in range(w):
            if px[x, y][3] == 0:
                row[x // 8] |= 0x80 >> (x % 8)
        mask += row
    header = struct.pack("<IiiHHIIiiII", 40, w, 2 * h, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0)
    return header + pixels + bytes(mask)


def _write_multisize_ico(master_img, ico_out: Path) -> int:
    """Write standard multi-size Windows ICO (16, 32, 48, 64 BMP + 256 PNG)."""
    from PIL import Image, ImageFilter

    frames: List[Tuple[int, bytes]] = []
    for sz in ICO_SIZES:
        u8 = _premul_resize_u8(master_img, (sz, sz))
        frame_img = Image.fromarray(u8, mode="RGBA")
        if sz <= 48:
            r, g, b, a = frame_img.split()
            sharp_rgb = Image.merge("RGB", (r, g, b)).filter(
                ImageFilter.UnsharpMask(radius=0.8, percent=45, threshold=4)
            )
            sr, sg, sb = sharp_rgb.split()
            frame_img = Image.merge("RGBA", (sr, sg, sb, a))
        if sz == 256:
            buf = io.BytesIO()
            frame_img.save(buf, format="PNG", optimize=True, compress_level=9)
            frames.append((sz, buf.getvalue()))
        else:
            frames.append((sz, _bitmap_frame(frame_img)))

    out = struct.pack("<HHH", 0, 1, len(frames))
    offset = 6 + 16 * len(frames)
    for sz, data in frames:
        out += struct.pack("<BBBBHHII", sz % 256, sz % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    ico_out.parent.mkdir(parents=True, exist_ok=True)
    ico_out.write_bytes(out + b"".join(data for _, data in frames))
    return ico_out.stat().st_size


def _write_review_contact_sheet(icon_512, master_img, review_path: Path) -> None:
    """Write 4-panel visual review contact sheet (dark Dock, light desktop, 128px, 32px/16px)."""
    from PIL import Image, ImageDraw

    pw, ph = 540, 540
    sheet = Image.new("RGB", (pw * 2, ph * 2), (24, 25, 29))
    draw = ImageDraw.Draw(sheet)

    def _comp(fg_rgba, bg_rgb: Tuple[int, int, int]) -> Image.Image:
        bg = Image.new("RGBA", fg_rgba.size, bg_rgb + (255,))
        return Image.alpha_composite(bg, fg_rgba).convert("RGB")

    # Panel 1 (Top-Left): 512px on dark macOS Dock charcoal
    dark_bg = (30, 31, 36)
    draw.rectangle((0, 0, pw - 1, ph - 1), fill=dark_bg)
    sheet.paste(_comp(icon_512, dark_bg), (14, 22))
    draw.text((16, 4), "512x512 on Dark Dock (#1E1F24)", fill=(215, 220, 230))

    # Panel 2 (Top-Right): 512px on light desktop gray
    light_bg = (232, 234, 238)
    draw.rectangle((pw, 0, pw * 2 - 1, ph - 1), fill=light_bg)
    sheet.paste(_comp(icon_512, light_bg), (pw + 14, 22))
    draw.text((pw + 16, 4), "512x512 on Light Desktop (#E8EAEE)", fill=(35, 38, 44))

    # Panel 3 (Bottom-Left): 128px & 64px previews on dark and light tiles
    draw.rectangle((0, ph, pw - 1, ph * 2 - 1), fill=(40, 42, 48))
    draw.text((16, ph + 8), "128px & 64px Dock / App Switcher Preview", fill=(225, 228, 235))
    icon_128 = Image.fromarray(_premul_resize_u8(master_img, (128, 128)), mode="RGBA")
    icon_64 = Image.fromarray(_premul_resize_u8(master_img, (64, 64)), mode="RGBA")
    draw.rounded_rectangle((28, ph + 48, 248, ph + 268), radius=24, fill=dark_bg)
    sheet.paste(_comp(icon_128, dark_bg), (74, ph + 94))
    draw.rounded_rectangle((284, ph + 48, 504, ph + 268), radius=24, fill=light_bg)
    sheet.paste(_comp(icon_128, light_bg), (330, ph + 94))
    draw.rounded_rectangle((28, ph + 306, 248, ph + 466), radius=18, fill=dark_bg)
    sheet.paste(_comp(icon_64, dark_bg), (106, ph + 354))
    draw.rounded_rectangle((284, ph + 306, 504, ph + 466), radius=18, fill=light_bg)
    sheet.paste(_comp(icon_64, light_bg), (362, ph + 354))
    draw.text((104, ph + 276), "128px dark", fill=(195, 200, 210))
    draw.text((358, ph + 276), "128px light", fill=(195, 200, 210))
    draw.text((108, ph + 474), "64px dark", fill=(195, 200, 210))
    draw.text((362, ph + 474), "64px light", fill=(195, 200, 210))

    # Panel 4 (Bottom-Right): 32px & 16px (actual size + 4x zoomed nearest pixel check)
    draw.rectangle((pw, ph, pw * 2 - 1, ph * 2 - 1), fill=(48, 50, 56))
    draw.text((pw + 16, ph + 8), "32px & 16px Taskbar / Titlebar Readability (1x & 4x)", fill=(225, 228, 235))
    icon_32 = Image.fromarray(_premul_resize_u8(master_img, (32, 32)), mode="RGBA")
    icon_16 = Image.fromarray(_premul_resize_u8(master_img, (16, 16)), mode="RGBA")

    draw.rounded_rectangle((pw + 28, ph + 48, pw + 252, ph + 268), radius=16, fill=dark_bg)
    sheet.paste(_comp(icon_32, dark_bg), (pw + 46, ph + 72))
    sheet.paste(_comp(icon_32, dark_bg).resize((128, 128), Image.Resampling.NEAREST), (pw + 104, ph + 114))

    draw.rounded_rectangle((pw + 280, ph + 48, pw + 504, ph + 268), radius=16, fill=light_bg)
    sheet.paste(_comp(icon_32, light_bg), (pw + 298, ph + 72))
    sheet.paste(_comp(icon_32, light_bg).resize((128, 128), Image.Resampling.NEAREST), (pw + 356, ph + 114))

    draw.rounded_rectangle((pw + 28, ph + 306, pw + 252, ph + 466), radius=16, fill=dark_bg)
    sheet.paste(_comp(icon_16, dark_bg), (pw + 54, ph + 368))
    sheet.paste(_comp(icon_16, dark_bg).resize((64, 64), Image.Resampling.NEAREST), (pw + 128, ph + 354))

    draw.rounded_rectangle((pw + 280, ph + 306, pw + 504, ph + 466), radius=16, fill=light_bg)
    sheet.paste(_comp(icon_16, light_bg), (pw + 306, ph + 368))
    sheet.paste(_comp(icon_16, light_bg).resize((64, 64), Image.Resampling.NEAREST), (pw + 380, ph + 354))

    draw.text((pw + 76, ph + 276), "32px (1x + 4x) dark", fill=(195, 200, 210))
    draw.text((pw + 324, ph + 276), "32px (1x + 4x) light", fill=(195, 200, 210))
    draw.text((pw + 76, ph + 474), "16px (1x + 4x) dark", fill=(195, 200, 210))
    draw.text((pw + 324, ph + 474), "16px (1x + 4x) light", fill=(195, 200, 210))

    draw.line((pw, 0, pw, ph * 2), fill=(85, 88, 96), width=2)
    draw.line((0, ph, pw * 2, ph), fill=(85, 88, 96), width=2)

    review_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(review_path, format="PNG", optimize=True)


def _postprocess_icon(
    raw_png_path: Path,
    png_out: Path,
    ico_out: Path,
    *,
    review_out: Optional[Path] = None,
    copy_out: Optional[Path] = None,
) -> Tuple[int, int, int, int]:
    """3x premultiplied SSAA -> 512x512 RGBA PNG + multi-size ICO (+ optional review sheet)."""
    import numpy as np
    from PIL import Image

    master = Image.open(raw_png_path).convert("RGBA")
    u8_512 = _premul_resize_u8(master, (512, 512))
    u8_512[0, 0] = u8_512[0, -1] = u8_512[-1, 0] = u8_512[-1, -1] = 0
    if int(u8_512[:, :, 3].max()) == 0:
        raise RuntimeError("Rendered 3D app icon is completely transparent")

    png_out.parent.mkdir(parents=True, exist_ok=True)
    icon_512 = Image.fromarray(u8_512, mode="RGBA")
    icon_512.save(png_out, format="PNG", optimize=True, compress_level=9)

    max_bytes = 240_000
    for rgb_step, a_step in ((2, 1), (3, 1), (4, 2)):
        if png_out.stat().st_size <= max_bytes:
            break
        q = u8_512.copy()
        q[:, :, :3] = np.clip(np.round(q[:, :, :3] / rgb_step) * rgb_step, 0, 255).astype(np.uint8)
        if a_step > 1:
            q[:, :, 3] = np.clip(np.round(q[:, :, 3] / a_step) * a_step, 0, 255).astype(np.uint8)
        q[q[:, :, 3] == 0, :3] = 0
        icon_512 = Image.fromarray(q, mode="RGBA")
        icon_512.save(png_out, format="PNG", optimize=True, compress_level=9)

    ico_bytes_len = _write_multisize_ico(master, ico_out)
    if copy_out is not None:
        copy_out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(png_out, copy_out)
    if review_out is not None:
        _write_review_contact_sheet(icon_512, master, review_out)
    return 512, 512, png_out.stat().st_size, ico_bytes_len


def build_app_icon(
    png_out: Path = DEFAULT_PNG_OUT,
    ico_out: Path = DEFAULT_ICO_OUT,
    *,
    blender_bin: Path = DEFAULT_BLENDER,
    render_size: int = 1536,
    samples: int = 128,
    review_out: Optional[Path] = None,
    copy_out: Optional[Path] = None,
) -> Tuple[int, int, int, int]:
    """Run the full deterministic Blender Cycles 3D desktop app icon pipeline."""
    if not blender_bin.is_file():
        found = shutil.which("blender")
        if not found:
            raise FileNotFoundError(f"Blender executable not found at {blender_bin} or on PATH")
        blender_bin = Path(found)

    with tempfile.TemporaryDirectory(prefix="ants_app_icon_") as tmp:
        tmp_dir = Path(tmp)
        meta_path = _extract_worker_head_bundle(tmp_dir)
        raw_png = tmp_dir / "icon_raw.png"
        cmd = [
            str(blender_bin),
            "--background",
            "--factory-startup",
            "--python",
            str(Path(__file__).resolve()),
            "--",
            "--blender-render",
            "--head-meta",
            str(meta_path),
            "--raw-out",
            str(raw_png),
            "--render-size",
            str(render_size),
            "--samples",
            str(samples),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0 or not raw_png.is_file():
            raise RuntimeError(
                f"Blender render failed (code {res.returncode}):\n{res.stdout[-1500:]}\n{res.stderr[-1500:]}"
            )
        return _postprocess_icon(
            raw_png, png_out, ico_out, review_out=review_out, copy_out=copy_out,
        )


def _parse_args(argv: Sequence[str]) -> argparse.Namespace:
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    p = argparse.ArgumentParser(description="Build the sculpted 3D Ants desktop app icon PNG & ICO.")
    p.add_argument("--png-out", type=Path, default=DEFAULT_PNG_OUT)
    p.add_argument("--ico-out", type=Path, default=DEFAULT_ICO_OUT)
    p.add_argument("--blender", type=Path, default=DEFAULT_BLENDER)
    p.add_argument("--render-size", type=int, default=1536)
    p.add_argument("--samples", type=int, default=128)
    p.add_argument("--review-out", type=Path, default=None)
    p.add_argument("--copy-out", type=Path, default=None)
    p.add_argument("--blender-render", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--head-meta", type=Path, default=None, help=argparse.SUPPRESS)
    p.add_argument("--raw-out", type=Path, default=None, help=argparse.SUPPRESS)
    return p.parse_args(list(argv))


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _parse_args(sys.argv[1:] if argv is None else argv)
    if args.blender_render:
        assert args.head_meta is not None and args.raw_out is not None
        _blender_render_scene(args.head_meta, args.raw_out, args.render_size, args.samples)
        return 0
    w, h, png_bytes, ico_bytes = build_app_icon(
        png_out=args.png_out,
        ico_out=args.ico_out,
        blender_bin=args.blender,
        render_size=args.render_size,
        samples=args.samples,
        review_out=args.review_out,
        copy_out=args.copy_out,
    )
    print(f"Wrote {args.png_out} ({w}x{h} RGBA, {png_bytes:,} bytes)")
    print(f"Wrote {args.ico_out} ({len(ICO_SIZES)} frames, {ico_bytes:,} bytes)")
    if args.review_out is not None:
        print(f"Wrote review sheet {args.review_out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
