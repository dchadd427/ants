"""Procedural Cycles grunge shaders for the dirt-rolled 3D `ants!` title logo.

Contains zero-clearcoat matte-mineral letter paint + mud/grime/chipping layers,
raw dug-out earth carved cavity walls, dusty game-ant chitin tuning, and dirt crumb
materials. Kept separate from geometry/cutout logic in `logo_grunge_fx.py`.
"""
from __future__ import annotations

from typing import Tuple


def blender_build_grungy_letter_material(
    bpy_mod,
    name: str,
    *,
    paint_top: Tuple[float, float, float],
    paint_bot: Tuple[float, float, float],
    paint_fade: Tuple[float, float, float],
    side_mud: Tuple[float, float, float] = (0.075, 0.040, 0.017),
    seed_offset: float = 0.0,
):
    """Build a 100% non-plastic, dirt-rolled, mud-splattered matte-mineral Cycles shader.

    Deep weathered dusty cobalt/indigo-teal mineral paint heavily worn with chipped
    raw terracotta edges, rolled-in-the-dirt dark mud splatters & dried soil streaks
    across the faces, crevice AO grime, settled dry sand dust, zero clearcoat,
    zero metallic gloss, roughness 0.78-0.97, and 3-scale granular soil bump.
    """
    mat = bpy_mod.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    tc = nt.nodes.new("ShaderNodeTexCoord")
    geom = nt.nodes.new("ShaderNodeNewGeometry")

    w_map = nt.nodes.new("ShaderNodeMapping")
    w_map.inputs["Location"].default_value = (seed_offset * 1.9, seed_offset * 0.9, seed_offset * 1.4)
    nt.links.new(geom.outputs["Position"], w_map.inputs["Vector"])

    sep_obj = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(tc.outputs["Object"], sep_obj.inputs["Vector"])

    sep_wnrm = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(geom.outputs["Normal"], sep_wnrm.inputs["Vector"])

    nrm_obj = nt.nodes.new("ShaderNodeVectorTransform")
    nrm_obj.vector_type = "NORMAL"
    nrm_obj.convert_from = "WORLD"
    nrm_obj.convert_to = "OBJECT"
    nt.links.new(geom.outputs["Normal"], nrm_obj.inputs["Vector"])
    sep_onrm = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(nrm_obj.outputs["Vector"], sep_onrm.inputs["Vector"])

    front_mask = nt.nodes.new("ShaderNodeMapRange")
    front_mask.inputs["From Min"].default_value = 0.28
    front_mask.inputs["From Max"].default_value = 0.65
    front_mask.clamp = True
    nt.links.new(sep_onrm.outputs["Z"], front_mask.inputs["Value"])

    # 1. Deep weathered dusty cobalt/indigo-slate mineral paint base (NEVER pastel!).
    h_grad = nt.nodes.new("ShaderNodeMapRange")
    h_grad.inputs["From Min"].default_value = 0.0
    h_grad.inputs["From Max"].default_value = 1.15
    h_grad.clamp = True
    nt.links.new(sep_obj.outputs["Y"], h_grad.inputs["Value"])

    base_grad = nt.nodes.new("ShaderNodeMix")
    base_grad.data_type = "RGBA"
    base_grad.inputs["A"].default_value = (*paint_bot, 1.0)
    base_grad.inputs["B"].default_value = (*paint_top, 1.0)
    nt.links.new(h_grad.outputs["Result"], base_grad.inputs["Factor"])

    # Subtle weathered sun-faded scuffs & mottled pigment patches.
    n_fade = nt.nodes.new("ShaderNodeTexNoise")
    n_fade.inputs["Scale"].default_value = 3.8
    n_fade.inputs["Detail"].default_value = 8.0
    n_fade.inputs["Roughness"].default_value = 0.72
    nt.links.new(w_map.outputs["Vector"], n_fade.inputs["Vector"])

    fade_ramp = nt.nodes.new("ShaderNodeValToRGB")
    fade_ramp.color_ramp.elements[0].position = 0.44
    fade_ramp.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    fade_ramp.color_ramp.elements[1].position = 0.74
    fade_ramp.color_ramp.elements[1].color = (0.42, 0.42, 0.42, 1.0)
    nt.links.new(n_fade.outputs["Fac"], fade_ramp.inputs["Fac"])

    paint_scuffed = nt.nodes.new("ShaderNodeMix")
    paint_scuffed.data_type = "RGBA"
    paint_scuffed.inputs["B"].default_value = (*paint_fade, 1.0)
    nt.links.new(fade_ramp.outputs["Color"], paint_scuffed.inputs["Factor"])
    nt.links.new(base_grad.outputs["Result"], paint_scuffed.inputs["A"])

    # Extruded sides: dark packed earthy mud-clay & rough bark-soil streaks.
    n_side = nt.nodes.new("ShaderNodeTexNoise")
    n_side.inputs["Scale"].default_value = 10.5
    n_side.inputs["Detail"].default_value = 10.0
    n_side.inputs["Roughness"].default_value = 0.78
    nt.links.new(w_map.outputs["Vector"], n_side.inputs["Vector"])

    side_col_mix = nt.nodes.new("ShaderNodeMix")
    side_col_mix.data_type = "RGBA"
    side_col_mix.inputs["A"].default_value = (*side_mud, 1.0)
    side_col_mix.inputs["B"].default_value = (0.21, 0.12, 0.055, 1.0)
    nt.links.new(n_side.outputs["Fac"], side_col_mix.inputs["Factor"])

    front_vs_side = nt.nodes.new("ShaderNodeMix")
    front_vs_side.data_type = "RGBA"
    nt.links.new(front_mask.outputs["Result"], front_vs_side.inputs["Factor"])
    nt.links.new(side_col_mix.outputs["Result"], front_vs_side.inputs["A"])
    nt.links.new(paint_scuffed.outputs["Result"], front_vs_side.inputs["B"])

    # 2. Chipped raw clay/terracotta edge wear driven by Pointiness + bevel rim + noise.
    n_chip = nt.nodes.new("ShaderNodeTexNoise")
    n_chip.inputs["Scale"].default_value = 12.0
    n_chip.inputs["Detail"].default_value = 9.0
    n_chip.inputs["Roughness"].default_value = 0.74
    nt.links.new(w_map.outputs["Vector"], n_chip.inputs["Vector"])

    pt_ramp = nt.nodes.new("ShaderNodeValToRGB")
    pt_ramp.color_ramp.elements[0].position = 0.502
    pt_ramp.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    pt_ramp.color_ramp.elements[1].position = 0.555
    pt_ramp.color_ramp.elements[1].color = (1.0, 1.0, 1.0, 1.0)
    nt.links.new(geom.outputs["Pointiness"], pt_ramp.inputs["Fac"])

    bevel_edge = nt.nodes.new("ShaderNodeValToRGB")
    bevel_edge.color_ramp.elements[0].position = 0.30
    bevel_edge.color_ramp.elements[0].color = (0.0, 0.0, 0.0, 1.0)
    be_mid = bevel_edge.color_ramp.elements.new(0.62)
    be_mid.color = (0.85, 0.85, 0.85, 1.0)
    bevel_edge.color_ramp.elements[2].position = 0.90
    bevel_edge.color_ramp.elements[2].color = (0.0, 0.0, 0.0, 1.0)
    nt.links.new(sep_onrm.outputs["Z"], bevel_edge.inputs["Fac"])

    edge_cand = nt.nodes.new("ShaderNodeMath")
    edge_cand.operation = "MAXIMUM"
    nt.links.new(pt_ramp.outputs["Color"], edge_cand.inputs[0])
    nt.links.new(bevel_edge.outputs["Color"], edge_cand.inputs[1])

    chip_mul = nt.nodes.new("ShaderNodeMath")
    chip_mul.operation = "MULTIPLY"
    nt.links.new(edge_cand.outputs["Value"], chip_mul.inputs[0])
    nt.links.new(n_chip.outputs["Fac"], chip_mul.inputs[1])

    chip_thresh = nt.nodes.new("ShaderNodeMapRange")
    chip_thresh.inputs["From Min"].default_value = 0.24
    chip_thresh.inputs["From Max"].default_value = 0.52
    chip_thresh.inputs["To Min"].default_value = 0.0
    chip_thresh.inputs["To Max"].default_value = 0.90
    chip_thresh.clamp = True
    nt.links.new(chip_mul.outputs["Value"], chip_thresh.inputs["Value"])

    edge_col = nt.nodes.new("ShaderNodeMix")
    edge_col.data_type = "RGBA"
    edge_col.inputs["A"].default_value = (0.18, 0.095, 0.042, 1.0)
    edge_col.inputs["B"].default_value = (0.34, 0.21, 0.100, 1.0)
    nt.links.new(n_side.outputs["Fac"], edge_col.inputs["Factor"])

    after_chips = nt.nodes.new("ShaderNodeMix")
    after_chips.data_type = "RGBA"
    nt.links.new(chip_thresh.outputs["Result"], after_chips.inputs["Factor"])
    nt.links.new(front_vs_side.outputs["Result"], after_chips.inputs["A"])
    nt.links.new(edge_col.outputs["Result"], after_chips.inputs["B"])

    # 3. Heavy rolled-in-the-dirt mud splatters, caked soil smears & gritty face blotches!
    bot_dirt = nt.nodes.new("ShaderNodeMapRange")
    bot_dirt.inputs["From Min"].default_value = 0.00
    bot_dirt.inputs["From Max"].default_value = 0.62
    bot_dirt.inputs["To Min"].default_value = 0.95
    bot_dirt.inputs["To Max"].default_value = 0.24
    bot_dirt.clamp = True
    nt.links.new(sep_obj.outputs["Y"], bot_dirt.inputs["Value"])

    n_mud = nt.nodes.new("ShaderNodeTexNoise")
    n_mud.inputs["Scale"].default_value = 4.6
    n_mud.inputs["Detail"].default_value = 11.0
    n_mud.inputs["Roughness"].default_value = 0.80
    n_mud.inputs["Distortion"].default_value = 0.60
    nt.links.new(w_map.outputs["Vector"], n_mud.inputs["Vector"])

    smear_map = nt.nodes.new("ShaderNodeMapping")
    smear_map.inputs["Scale"].default_value = (1.6, 0.55, 1.4)
    smear_map.inputs["Rotation"].default_value = (0.2, 0.45, 0.35)
    nt.links.new(w_map.outputs["Vector"], smear_map.inputs["Vector"])

    n_smear = nt.nodes.new("ShaderNodeTexNoise")
    n_smear.inputs["Scale"].default_value = 6.5
    n_smear.inputs["Detail"].default_value = 9.0
    n_smear.inputs["Roughness"].default_value = 0.75
    nt.links.new(smear_map.outputs["Vector"], n_smear.inputs["Vector"])

    vor_splat = nt.nodes.new("ShaderNodeTexVoronoi")
    vor_splat.inputs["Scale"].default_value = 15.0
    nt.links.new(w_map.outputs["Vector"], vor_splat.inputs["Vector"])

    mud_comb = nt.nodes.new("ShaderNodeMath")
    mud_comb.operation = "MULTIPLY"
    nt.links.new(bot_dirt.outputs["Result"], mud_comb.inputs[0])
    nt.links.new(n_mud.outputs["Fac"], mud_comb.inputs[1])

    # Mid & upper rolled-in-the-dirt irregular mud blotches & diagonal soil smears (NO polka dots!).
    n_splatter = nt.nodes.new("ShaderNodeTexNoise")
    n_splatter.inputs["Scale"].default_value = 2.8
    n_splatter.inputs["Detail"].default_value = 11.0
    n_splatter.inputs["Roughness"].default_value = 0.82
    n_splatter.inputs["Distortion"].default_value = 1.35
    nt.links.new(w_map.outputs["Vector"], n_splatter.inputs["Vector"])

    upper_blotch = nt.nodes.new("ShaderNodeMapRange")
    upper_blotch.inputs["From Min"].default_value = 0.56
    upper_blotch.inputs["From Max"].default_value = 0.69
    upper_blotch.inputs["To Min"].default_value = 0.0
    upper_blotch.inputs["To Max"].default_value = 0.88
    upper_blotch.clamp = True
    nt.links.new(n_splatter.outputs["Fac"], upper_blotch.inputs["Value"])

    smear_blotch = nt.nodes.new("ShaderNodeMapRange")
    smear_blotch.inputs["From Min"].default_value = 0.56
    smear_blotch.inputs["From Max"].default_value = 0.72
    smear_blotch.inputs["To Min"].default_value = 0.0
    smear_blotch.inputs["To Max"].default_value = 0.76
    smear_blotch.clamp = True
    nt.links.new(n_smear.outputs["Fac"], smear_blotch.inputs["Value"])

    n_clump = nt.nodes.new("ShaderNodeTexNoise")
    n_clump.inputs["Scale"].default_value = 8.4
    n_clump.inputs["Detail"].default_value = 10.0
    n_clump.inputs["Roughness"].default_value = 0.78
    n_clump.inputs["Distortion"].default_value = 0.85
    nt.links.new(w_map.outputs["Vector"], n_clump.inputs["Vector"])

    clump_mask = nt.nodes.new("ShaderNodeMapRange")
    clump_mask.inputs["From Min"].default_value = 0.65
    clump_mask.inputs["From Max"].default_value = 0.75
    clump_mask.inputs["To Min"].default_value = 0.0
    clump_mask.inputs["To Max"].default_value = 0.82
    clump_mask.clamp = True
    nt.links.new(n_clump.outputs["Fac"], clump_mask.inputs["Value"])

    mud_max1 = nt.nodes.new("ShaderNodeMath")
    mud_max1.operation = "MAXIMUM"
    nt.links.new(mud_comb.outputs["Value"], mud_max1.inputs[0])
    nt.links.new(upper_blotch.outputs["Result"], mud_max1.inputs[1])

    mud_max2 = nt.nodes.new("ShaderNodeMath")
    mud_max2.operation = "MAXIMUM"
    nt.links.new(mud_max1.outputs["Value"], mud_max2.inputs[0])
    nt.links.new(smear_blotch.outputs["Result"], mud_max2.inputs[1])

    mud_max3 = nt.nodes.new("ShaderNodeMath")
    mud_max3.operation = "MAXIMUM"
    nt.links.new(mud_max2.outputs["Value"], mud_max3.inputs[0])
    nt.links.new(clump_mask.outputs["Result"], mud_max3.inputs[1])

    mud_mask = nt.nodes.new("ShaderNodeMapRange")
    mud_mask.inputs["From Min"].default_value = 0.24
    mud_mask.inputs["From Max"].default_value = 0.54
    mud_mask.inputs["To Min"].default_value = 0.0
    mud_mask.inputs["To Max"].default_value = 0.90
    mud_mask.clamp = True
    nt.links.new(mud_max3.outputs["Value"], mud_mask.inputs["Value"])

    mud_col = nt.nodes.new("ShaderNodeMix")
    mud_col.data_type = "RGBA"
    mud_col.inputs["A"].default_value = (0.068, 0.036, 0.015, 1.0)
    mud_col.inputs["B"].default_value = (0.26, 0.16, 0.075, 1.0)
    nt.links.new(vor_splat.outputs["Distance"], mud_col.inputs["Factor"])

    after_mud = nt.nodes.new("ShaderNodeMix")
    after_mud.data_type = "RGBA"
    nt.links.new(mud_mask.outputs["Result"], after_mud.inputs["Factor"])
    nt.links.new(after_chips.outputs["Result"], after_mud.inputs["A"])
    nt.links.new(mud_col.outputs["Result"], after_mud.inputs["B"])

    # 4. Settled dry sandy dust on upward-facing rims + fine mineral grit specks.
    up_dust = nt.nodes.new("ShaderNodeMapRange")
    up_dust.inputs["From Min"].default_value = 0.34
    up_dust.inputs["From Max"].default_value = 0.86
    up_dust.inputs["To Min"].default_value = 0.0
    up_dust.inputs["To Max"].default_value = 0.42
    up_dust.clamp = True
    nt.links.new(sep_wnrm.outputs["Z"], up_dust.inputs["Value"])

    n_dust = nt.nodes.new("ShaderNodeTexNoise")
    n_dust.inputs["Scale"].default_value = 30.0
    n_dust.inputs["Detail"].default_value = 10.0
    n_dust.inputs["Roughness"].default_value = 0.82
    nt.links.new(w_map.outputs["Vector"], n_dust.inputs["Vector"])

    dust_speck = nt.nodes.new("ShaderNodeMapRange")
    dust_speck.inputs["From Min"].default_value = 0.62
    dust_speck.inputs["From Max"].default_value = 0.84
    dust_speck.inputs["To Min"].default_value = 0.0
    dust_speck.inputs["To Max"].default_value = 0.34
    dust_speck.clamp = True
    nt.links.new(n_dust.outputs["Fac"], dust_speck.inputs["Value"])

    dust_fac = nt.nodes.new("ShaderNodeMath")
    dust_fac.operation = "MAXIMUM"
    nt.links.new(up_dust.outputs["Result"], dust_fac.inputs[0])
    nt.links.new(dust_speck.outputs["Result"], dust_fac.inputs[1])

    after_dust = nt.nodes.new("ShaderNodeMix")
    after_dust.data_type = "RGBA"
    after_dust.inputs["B"].default_value = (0.39, 0.28, 0.16, 1.0)
    nt.links.new(dust_fac.outputs["Value"], after_dust.inputs["Factor"])
    nt.links.new(after_mud.outputs["Result"], after_dust.inputs["A"])

    # 5. Cycles Ambient Occlusion packs deep dark soil grime into crevices & cutout walls.
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
    ao.samples = 12
    ao.inputs["Distance"].default_value = 0.36
    nt.links.new(after_dust.outputs["Result"], ao.inputs["Color"])

    ao_inv = nt.nodes.new("ShaderNodeMapRange")
    ao_inv.inputs["From Min"].default_value = 0.30
    ao_inv.inputs["From Max"].default_value = 0.88
    ao_inv.inputs["To Min"].default_value = 0.76
    ao_inv.inputs["To Max"].default_value = 0.0
    ao_inv.clamp = True
    nt.links.new(ao.outputs["AO"], ao_inv.inputs["Value"])

    final_col = nt.nodes.new("ShaderNodeMix")
    final_col.data_type = "RGBA"
    final_col.inputs["B"].default_value = (0.032, 0.017, 0.008, 1.0)
    nt.links.new(ao_inv.outputs["Result"], final_col.inputs["Factor"])
    nt.links.new(after_dust.outputs["Result"], final_col.inputs["A"])
    nt.links.new(final_col.outputs["Result"], bsdf.inputs["Base Color"])

    # STRICTLY ZERO plastic gloss: high matte mineral roughness (0.78..0.97), 0 coat, 0 metal!
    dirt_amount = nt.nodes.new("ShaderNodeMath")
    dirt_amount.operation = "MAXIMUM"
    nt.links.new(mud_mask.outputs["Result"], dirt_amount.inputs[0])
    nt.links.new(chip_thresh.outputs["Result"], dirt_amount.inputs[1])

    rough_map = nt.nodes.new("ShaderNodeMapRange")
    rough_map.inputs["From Min"].default_value = 0.0
    rough_map.inputs["From Max"].default_value = 1.0
    rough_map.inputs["To Min"].default_value = 0.78
    rough_map.inputs["To Max"].default_value = 0.97
    rough_map.clamp = True
    nt.links.new(dirt_amount.outputs["Value"], rough_map.inputs["Value"])
    nt.links.new(rough_map.outputs["Result"], bsdf.inputs["Roughness"])

    bsdf.inputs["Metallic"].default_value = 0.0
    bsdf.inputs["Coat Weight"].default_value = 0.0
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.18

    # 6. Multi-scale gritty dirt, mud-clump & sand-grain bump.
    n_grain = nt.nodes.new("ShaderNodeTexNoise")
    n_grain.inputs["Scale"].default_value = 92.0
    n_grain.inputs["Detail"].default_value = 10.0
    n_grain.inputs["Roughness"].default_value = 0.84
    nt.links.new(w_map.outputs["Vector"], n_grain.inputs["Vector"])

    b_mix1 = nt.nodes.new("ShaderNodeMath")
    b_mix1.operation = "ADD"
    nt.links.new(n_mud.outputs["Fac"], b_mix1.inputs[0])
    nt.links.new(n_dust.outputs["Fac"], b_mix1.inputs[1])

    b_mix2 = nt.nodes.new("ShaderNodeMath")
    b_mix2.operation = "ADD"
    nt.links.new(b_mix1.outputs["Value"], b_mix2.inputs[0])
    nt.links.new(n_grain.outputs["Fac"], b_mix2.inputs[1])

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.78
    bump.inputs["Distance"].default_value = 0.024
    nt.links.new(b_mix2.outputs["Value"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def blender_build_carved_cavity_material(bpy_mod):
    """Raw dug-out dark clay/mud cross-section material for the Boolean-carved `'n'` walls."""
    mat = bpy_mod.data.materials.new(name="RawCarvedDirtWall")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    geom = nt.nodes.new("ShaderNodeNewGeometry")
    n_soil = nt.nodes.new("ShaderNodeTexNoise")
    n_soil.inputs["Scale"].default_value = 14.0
    n_soil.inputs["Detail"].default_value = 10.0
    n_soil.inputs["Roughness"].default_value = 0.82
    nt.links.new(geom.outputs["Position"], n_soil.inputs["Vector"])

    n_grit = nt.nodes.new("ShaderNodeTexNoise")
    n_grit.inputs["Scale"].default_value = 72.0
    n_grit.inputs["Detail"].default_value = 8.0
    nt.links.new(geom.outputs["Position"], n_grit.inputs["Vector"])

    sep_pos = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(geom.outputs["Position"], sep_pos.inputs["Vector"])
    depth_ramp = nt.nodes.new("ShaderNodeMapRange")
    depth_ramp.inputs["From Min"].default_value = -0.25
    depth_ramp.inputs["From Max"].default_value = 0.14
    depth_ramp.inputs["To Min"].default_value = 1.0
    depth_ramp.inputs["To Max"].default_value = 0.0
    depth_ramp.clamp = True
    nt.links.new(sep_pos.outputs["Y"], depth_ramp.inputs["Value"])

    soil_var = nt.nodes.new("ShaderNodeMix")
    soil_var.data_type = "RGBA"
    soil_var.inputs["A"].default_value = (0.048, 0.025, 0.011, 1.0)
    soil_var.inputs["B"].default_value = (0.165, 0.095, 0.044, 1.0)
    nt.links.new(n_soil.outputs["Fac"], soil_var.inputs["Factor"])

    rim_crust = nt.nodes.new("ShaderNodeMix")
    rim_crust.data_type = "RGBA"
    rim_crust.inputs["B"].default_value = (0.28, 0.165, 0.080, 1.0)
    nt.links.new(depth_ramp.outputs["Result"], rim_crust.inputs["Factor"])
    nt.links.new(soil_var.outputs["Result"], rim_crust.inputs["A"])
    nt.links.new(rim_crust.outputs["Result"], bsdf.inputs["Base Color"])

    bsdf.inputs["Roughness"].default_value = 0.95
    bsdf.inputs["Metallic"].default_value = 0.0
    bsdf.inputs["Coat Weight"].default_value = 0.0
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.14

    b_add = nt.nodes.new("ShaderNodeMath")
    b_add.operation = "ADD"
    nt.links.new(n_soil.outputs["Fac"], b_add.inputs[0])
    nt.links.new(n_grit.outputs["Fac"], b_add.inputs[1])

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.92
    bump.inputs["Distance"].default_value = 0.026
    nt.links.new(b_add.outputs["Value"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat


def build_crumb_material(bpy_mod, name: str, base_rgb: Tuple[float, float, float], rough: float = 0.94):
    """Matte granular dirt clod / chipped paint fleck Cycles material."""
    mat = bpy_mod.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    geom = nt.nodes.new("ShaderNodeNewGeometry")
    n_tex = nt.nodes.new("ShaderNodeTexNoise")
    n_tex.inputs["Scale"].default_value = 38.0
    n_tex.inputs["Detail"].default_value = 6.0
    nt.links.new(geom.outputs["Position"], n_tex.inputs["Vector"])

    cmix = nt.nodes.new("ShaderNodeMix")
    cmix.data_type = "RGBA"
    cmix.inputs["A"].default_value = (base_rgb[0] * 0.62, base_rgb[1] * 0.62, base_rgb[2] * 0.62, 1.0)
    cmix.inputs["B"].default_value = (min(1.0, base_rgb[0] * 1.25), min(1.0, base_rgb[1] * 1.25), min(1.0, base_rgb[2] * 1.25), 1.0)
    nt.links.new(n_tex.outputs["Fac"], cmix.inputs["Factor"])
    nt.links.new(cmix.outputs["Result"], bsdf.inputs["Base Color"])

    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Coat Weight"].default_value = 0.0
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.14

    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.70
    bump.inputs["Distance"].default_value = 0.012
    nt.links.new(n_tex.outputs["Fac"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    return mat
