from pathlib import Path as P
import sys
root=P(sys.argv[1]).resolve()/'src/ants_app/render3d'
src=(root/'gltf_asset.cpp').read_text()
src=src.replace("    struct PrimRef {",P('skin.inc').read_text()+"    struct PrimRef {")
assert 'auto build_slot' in src
src=src.replace('            const cgltf_accessor* acc_col = nullptr;', '''            const cgltf_accessor* acc_col = nullptr;
            const cgltf_accessor* joint_ids = nullptr;
            const cgltf_accessor* weights = nullptr;''')
src=src.replace('at.index == 0) acc_col = at.data;','''at.index == 0) acc_col = at.data;
                else if (at.type == cgltf_attribute_type_joints && at.index == 0) joint_ids = at.data;
                else if (at.type == cgltf_attribute_type_weights && at.index == 0) weights = at.data;''')
src=src.replace('rv.node_idx = static_cast<uint8_t>(ref.node_idx);','''const auto palette=build_slot(data->nodes[ref.node_idx].skin,joint_ids,weights,v,ref.node_idx);
                if(palette>=kMaxNodesPerAsset){
                    if(error_out!=nullptr)*error_out="Animation palette cannot fit this mesh";
                    return false;
                }
                rv.node_idx = static_cast<uint8_t>(palette);''')
i=src.index('    out.pose_rgba32f.resize(static_cast<size_t>(node_count)')
j=src.index('\n',src.index('write_pose_row(out.pose_rgba32f, 0u, node_count, base_world);',i))
src=src[:i]+P('pose.inc').read_text()+src[j:]
src=src.replace('write_pose_row(out.pose_rgba32f, pc.meta.start_row + fi, node_count, frame_world);','store_pose(pc.meta.start_row + fi,frame_world);')
src=src.replace('rv.node_idx = static_cast<uint8_t>(palette);','''rv.node_idx = static_cast<uint8_t>(palette);
                if (articulated && (starts_with(node_nm,"Body_Foot_") || starts_with(node_nm,"Body_leg_"))) soles.push_back(rv);''')
src=src.replace('pc.meta.sample_fps = fps;', 'pc.meta.sample_fps = articulated && (pc.meta.key_lower=="walk" || pc.meta.key_lower=="carrywalk") ? 60.f : fps;')
src=src.replace('static_cast<double>(pc.meta.duration) * static_cast<double>(fps)', 'static_cast<double>(pc.meta.duration) * static_cast<double>(pc.meta.sample_fps)')
src=src.replace('store_pose(pc.meta.start_row + fi,frame_world);','store_pose(pc.meta.start_row + fi,frame_world,pc.meta.key_lower=="walk" || pc.meta.key_lower=="carrywalk");')
src=src.replace('            frames = static_cast<uint32_t>(clamped);', """            frames = static_cast<uint32_t>(clamped);
            // Capture the splash cutoffs and mask release to the nearest 10 ms.
            if (articulated && (pc.meta.key_lower=="drown" || pc.meta.key_lower=="attack")) {
                pc.meta.sample_fps=100.0f;
                frames=static_cast<uint32_t>(std::lround(pc.meta.duration * 100.0f)) + 1u;
            }""")
P('gltf_asset.cpp').write_text(src)
src=(root/'units_3d.cpp').read_text()
src=src.replace('if (death_u >= 0.35f && sk_model.valid())','if (!kInlineActions && death_u >= 0.35f && sk_model.valid())')
src=src.replace('if (death_u >= 0.40f)', 'if (!kInlineActions && death_u >= 0.40f)').replace('if (is_land_death && death_u > 0.33f)','if (!kInlineActions && is_land_death && death_u > 0.33f)').replace('clip_u = clamp01(death_u / 0.36f);','clip_u = clamp01(death_u / (kInlineActions ? 1.0f : 0.36f));')
src=src.replace('        if (ant.is_holding && !submerged && !is_diving && !is_exiting && !is_burn_overlay &&','        if (!kInlineActions && ant.is_holding && !submerged && !is_diving && !is_exiting && !is_burn_overlay &&')
src=src.replace('namespace {','namespace {\nconstexpr bool kInlineActions = true;',1)
P('units_3d.cpp').write_text(src)
# Fit the Combat art to the game's world scale. Keep its rig, proportions and motion.
src=src.replace('    0.945f,  // 4: Combat','    0.885f,  // 4: Combat')
assert '0.885f,  // 4: Combat' in src
P('units_3d.cpp').write_text(src)
# Half floats have subpixel precision for ant joint matrices in model space.
src=(root/'gltf_gpu.cpp').read_text()
src=src.replace('        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba32f), pose_w, pose_h, 0,','''        const bool local_joints=cpu.clips.size()>=19 &&
            std::any_of(cpu.clips.begin(), cpu.clips.end(), [](const auto& clip){return clip.key_lower=="carrywalk";});
        constexpr gl::GLenum rgba16f=0x881au;
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(local_joints?rgba16f:gl::kRgba32f), pose_w, pose_h, 0,''')
src=src.replace('static_cast<uint64_t>(pose_h) * 16ull;', 'static_cast<uint64_t>(pose_h) * (local_joints ? 8ull : 16ull);')
assert 'rgba16f=0x881a' in src
P('gltf_gpu.cpp').write_text(src)
# Step rate is a render concern only. No simulation inputs or movement change.
src=P('units_3d.cpp').read_text()
i=src.index('constexpr float kStrideTilesPerCycle')
j=src.index('};',i)+2
src=src[:i]+"""constexpr float kStrideTilesPerCycle[UnitsRenderer3D::kAntClassCount] = {
    1.2f, 2.4f, 1.2f, 1.2f, 1.2f, 1.2f
};"""+src[j:]
i=src.index('        if (wt.last_seen == 0u')
j=src.index('        wt.last_seen = collect_epoch_',i)
src=src[:i]+P('walk99.inc').read_text()+src[j:]
# All non-swimming water deaths share one presentation, including a landing
# with a leftover hit frame. The authored timing of the actual splash is intact.
src=src.replace('    if (ant.is_powering_up()) {','    if (ant.is_drowning || ant.state == S::Drowning) { loops_out = false; return "drown"; }\n    if (ant.is_powering_up()) {',1)
src=src.replace('if (ant.frozen && !is_burn_overlay) continue;','if (ant.frozen && !is_burn_overlay && !ant.is_drowning && ant.state!=ants::sim::UnitState::Drowning) continue;')
src=src.replace('            } else if (is_land_death) {','            } else if (is_drowning) {\n                clip_u=clamp01(elapsed/clip->duration);\n            } else if (is_land_death) {',1)
src=src.replace('const bool submerged = clip_is_swim || clip_is_idlewater ||','const bool submerged = !is_drowning && (clip_is_swim || clip_is_idlewater ||').replace('&& !is_diving && !is_exiting);','&& !is_diving && !is_exiting));',1)
src=src.replace('const bool water_wake = in_water_pose || ant.state == S::Drowning;', 'const bool water_wake = in_water_pose || (is_drowning && ant.clip_elapsed_ms < (ant.type == ants::sim::AntType::Bomber ? 460u : 450u));')
P('units_3d.cpp').write_text(src)
src=(root/'vfx_3d_collect.cpp').read_text()
i=src.index('{',src.index('void emit_drowning_thrash_splash('))
j=src.index('\n}',i)+2
src=src[:i]+'''{
    const uint32_t end = ant.type == ants::sim::AntType::Bomber ? 460u : 450u;
    if (ant.clip_elapsed_ms < end)
        emit_water_splash(x, z, ant.clip_elapsed_ms, end, out, 1.15f, ant.id * 37u + 101u);
}'''+src[j:]
P('vfx_3d_collect.cpp').write_text(src)
exec(compile(P("effect_overlay.py").read_text(),"effect_overlay.py","exec"))

# Let macOS own the edge drag throughout a windowed match. Retain the
# existing fullscreen policy, including the native green-button Space.
window=(root.parent/'application_input.cpp').read_text()
target='wants_mouse_grab(sdl_fullscreen, space, config_.headless, active_match_windowed_grab())'
assert window.count(target)==1
window=window.replace(target,'wants_mouse_grab(sdl_fullscreen, space, config_.headless, false)')
write(P('application_input.cpp'),window)
exec(compile(P("actions911.py").read_text(),"actions911.py","exec"))
