from pathlib import Path as P
import sys,json
root=P(sys.argv[1]).resolve()/'src/ants_app/render3d'
inc=P('preview-include/ants_app/render3d')
inc.mkdir(exist_ok=True,parents=True)
header=(root.parents[2]/'include/ants_app/render3d/units_3d.hpp').read_text()
header=header.replace('        flights_.clear();','        residue_.clear();\n        flights_.clear();')
header=header.replace('    GlModelAsset models_', '''    struct RenderResidue {
        InstanceData3D visual;
        size_t cls;
        uint32_t variant;
        float elapsed, sample_time, duration;
        uint64_t epoch;
    };
    std::unordered_map<uint32_t, RenderResidue> residue_;
    GlModelAsset models_''')
def write(p,s):
 if not p.exists() or p.read_text()!=s:p.write_text(s)
write(inc/'units_3d.hpp',header)
clock=json.loads(P('../../linger.json').read_text())
params=P('residue.inc').read_text()
for k,v in clock.items():params=params.replace('@'+k.upper()+'@',','.join(str(v[key])+'f' for key in ('start','cruise','extra','fade')))
src=P('units_3d.cpp').read_text()
i=src.index('\n',src.index('float smooth01('))
src=src[:i]+'\n'+params+src[i:]
src=src.replace('    walks_.clear();','    walks_.clear();\n    residue_.clear();')
i=src.index('        // Two-stage land-death')
j=src.index('        const bool is_drowning',i)
src=src[:i]+src[j:]
i=src.index('        float death_u =')
j=src.index('        // `getpow`',i)
src=src[:i]+'''        const uint32_t variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u)
            ? ant.loco_clip - 102u : ant.id & 3u;
        const float duration=static_cast<float>(ants::sim::effect_spec::kDeathMs[variant])*.001f;
        const float elapsed=static_cast<float>(ant.clip_elapsed_ms)*.001f;
        const auto& clock=drift_clock(variant);
        const float death_u=is_land_death?clock.phase(elapsed,duration):0.f;
'''+src[j:]
src=src.replace('        buckets_[cls_idx].push_back(inst);','''        if(is_land_death){
            if(death_u>=clock.start)inst.extra=clock.opacity(death_u)-1.001f;
            if(elapsed>=duration-.135f)
                residue_[ant.id]={inst,cls_idx,variant,elapsed,time_sec,duration,collect_epoch_};
        }
        buckets_[cls_idx].push_back(inst);''')
src=src.replace('    // Prune stale flight',P('drift.inc').read_text()+'\n    // Prune stale flight')
# Drowning uses the same transparent pond and shore bounds as swimming.
# Values above 1 select a separate dissolve for the body under the surface.
src=src.replace('(in_water_pose || submerged) ? compute_shoreline_clearance','(in_water_pose || submerged || is_drowning) ? compute_shoreline_clearance')
src=src.replace('        // Cancel `strip_root_xz`',"""        if(is_drowning){
            shore_w = smooth01((elapsed-.4f)/.96f);
            z_anchor_offset = lerpf(kGroundAnchorZOffset,shore.parallax_z,shore_w);
        }
        // Cancel `strip_root_xz`""")
src=src.replace('if (!submerged && !anthills.empty())','if (!submerged && !is_drowning && !anthills.empty())')
src=src.replace('inst.allow_underwater = (in_water_pose || submerged) ? 1.0f : 0.0f;',"""inst.allow_underwater = is_drowning
            ? 2.f+smooth01((elapsed-1.68f)/.54f)
            : (in_water_pose || submerged) ? 1.0f : 0.0f;""")
assert 'is_drowning && !anthills' in src and '2.f+smooth01' in src and 'shore_w = smooth01((elapsed' in src
P('units_3d.cpp').write_text(src)
f=P('gltf_asset.cpp')
s=f.read_text()
token='= classify_mat_kind(mname, metallic, roughness, has_norm);'
assert s.count(token)==1
write(f,s.replace(token,'= mname=="drifting_cloud" ? 12.f : classify_mat_kind(mname, metallic, roughness, has_norm);'))
s=(root/'shaders_3d_pbr.inc').read_text()
s=s.replace('    if (alpha < 0.99) {',"""    if (matKind == 12) {
        // Cloud particles taper toward their edges without a glass rim.
        if(!gl_FrontFacing) discard;
        outAlpha = alpha * smoothstep(0.03,0.74,NoV) * 0.87;
        outCol = mix(outCol, linearToSrgb(bakedCol) * 0.86, 0.44);
    } else if (alpha < 0.99) {""")
s=s.replace('out float v_fogExempt;', 'out float v_fogExempt;\nflat out float v_driftFade;',1)
s=s.replace('in float v_fogExempt;', 'in float v_fogExempt;\nflat in float v_driftFade;',1)
s=s.replace('void main() {','''void main() {
    v_driftFade = i_teamMeta.z>=0.0 && i_teamMeta.z<=1.0 && i_animScale.w<0.0
        ? clamp(-i_animScale.w-.001,0.0,1.0) : 0.0;''',1)
s=s.replace('    fragColor = vec4(outCol * fogVis, outAlpha);','    fragColor = vec4(outCol * fogVis, outAlpha*(1.0-v_driftFade));')
s=s.replace('    float sc = i_animScale.z;\n    vec2 rad', '''    float sc = i_animScale.w<0. && i_teamMeta.z>=0. && i_teamMeta.z<=1. ? 0.0 : i_animScale.z;
    vec2 rad''')
# Screen-door coverage keeps the depth-tested shell intact behind the
# water layer. Positive-height bubbles are independent of the dissolve.
s=s.replace('        float depth = clamp(-v_worldPos.y, 0.0, 1.2);', """        if(v_allowUnderwater>1.5){
            float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(.06711056,.00583715))));
            if(grain < v_allowUnderwater-2.0) discard;
        }
        float depth = clamp(-v_worldPos.y, 0.0, 1.2);""")
s=s.replace('        outCol = mix(outCol * vec3(0.55, 0.86, 1.16)', """        if(v_allowUnderwater>1.5) {
            // The translucent pond already applies its own layer of color.
            float absorb = 1.0 - exp(-depth * 1.35);
            outCol = mix(outCol, outCol*vec3(.64,.95,1.06) + vec3(.01,.067,.14), absorb);
        } else outCol = mix(outCol * vec3(0.55, 0.86, 1.16)""")
assert 'float absorb' in s
assert 'if(grain < v_allowUnderwater' in s
write(P('shaders_3d_pbr.inc'),s)
write(P('renderer_3d.cpp'),(root/'renderer_3d.cpp').read_text())
# Offset the drowning spray toward the sides and rear, preserving every
# other water interaction. Leave an unobstructed window for the head.
s=P('vfx_3d_collect.cpp').read_text()
s=s.replace('float scale = 1.0f, uint32_t seed_salt = 0u) {','float scale = 1.0f, uint32_t seed_salt = 0u, bool plunge = false) {',1)
s=s.replace('const float rad = (0.08f + cu * 0.26f) * scale;', '''const float rad = (plunge ? .52f + cu*.21f : .08f + cu*.26f) * scale;
            const float front=plunge?std::max(0.f,std::sin(ang)):0.f;''')
s=s.replace('const float py = (0.14f + env * 0.44f) * scale;', 'const float py = (0.14f + env * 0.44f) * scale * (1.f-.8f*front);')
s=s.replace('(0.18f + 0.14f * env) * scale, cu, 1.55f','(0.18f + 0.14f * env) * scale * (plunge?.61f:1.f), cu, 1.55f')
s=s.replace('env * 0.84f,','env * (plunge?.64f-.4f*front:.84f),',1)
s=s.replace('x + std::cos(ang) * spd_h * t, py, z + std::sin(ang) * spd_h * t,','''x + std::cos(ang) * (spd_h*t+(plunge?.39f:0.f)),
            py*(plunge?1.f-.63f*std::max(0.f,std::sin(ang)):1.f),
            z + std::sin(ang)*(spd_h*t+(plunge?.39f:0.f)),''',1)
s=s.replace('(1.0f - u * 0.32f) * scale,','(1.0f - u * 0.32f) * scale * (plunge?.57f:1.f),',1)
s=s.replace('end, out, 1.15f, ant.id * 37u + 101u);','end, out, 1.03f, ant.id * 37u + 101u, true);')
s=s.replace('emit_water_splash(wx, wz, se.elapsed_ms, se.duration_ms, out);','''const bool at_plunge=std::any_of(scene.ants.begin(),scene.ants.end(),[&](const SceneAnt& a){
                return a.is_drowning && std::hypot(static_cast<float>(a.draw_x)/32.f-wx,
                                                    static_cast<float>(a.draw_y)/32.f-wz)<.48f;
            });
            if(!at_plunge)emit_water_splash(wx, wz, se.elapsed_ms, se.duration_ms, out);''')
s=s.replace('ra * 0.94f,','ra * (plunge?.72f:.94f),',1).replace('ra2 * 0.76f,','ra2 * (plunge?.57f:.76f),',1)
P('vfx_3d_collect.cpp').write_text(s)
