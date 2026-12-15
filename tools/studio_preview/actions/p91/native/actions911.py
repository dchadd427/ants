from pathlib import Path as P
import json,struct
root=P(sys.argv[1]).resolve()/'src/ants_app/render3d'
s=P('units_3d.cpp').read_text()
a=s.index('                    // Authentic 1998 Thief Raid')
b=s.index('                // 360-degree smooth volcano',a)
s=s[:a]+P('raid911.inc').read_text()+s[b:]
# Reach the adjacent diagonal tile without stretching the character.
s=s.replace('        float hill_y = 0.0f;', '''        if(ant.state==S::Attacking && ant.type==ants::sim::AntType::Combat && (ant.facing&1u)){
            const float lean=.355f*smooth01((clip_u-.245f)/.122f)*(1.f-smooth01((clip_u-.398f)/.248f));
            render_wx+=std::sin(yaw)*lean;
            render_wz+=std::cos(yaw)*lean;
        }
        float hill_y = 0.0f;''')
# The refreshed swimmer's waterline is at 0.51 in model space.
# Keep his feet submerged and allow the blade to break the surface.
old='water_y_offset = kSwimmerWorkDepthFrac * ant_scale;'
assert s.count(old)==1
s=s.replace(old, 'water_y_offset = -.51f * ant_scale;')
P('units_3d.cpp').write_text(s)
s=P('gltf_asset.cpp').read_text()
s=s.replace('if (strip_root_xz && root_bone_idx >= 0)', 'if (strip_root_xz && root_bone_idx >= 0 && !(articulated && pc.meta.key_lower=="steal"))')
s=s.replace('pc.meta.key_lower=="drown" || pc.meta.key_lower=="attack"', 'pc.meta.key_lower=="drown" || pc.meta.key_lower=="attack" || pc.meta.key_lower=="steal" || pc.meta.key_lower=="shovel" || pc.meta.key_lower=="shovelwater" || pc.meta.key_lower=="bridgedemolishland" || pc.meta.key_lower=="bridgedemolishwater"')
P('gltf_asset.cpp').write_text(s)
data=P('../../out/bomber.glb').read_bytes()
length=struct.unpack_from('<I',data,12)[0]
g=json.loads(data[20:20+length])
clip=next(c for c in g['animations'] if c['name']=='PlantBomb')
def trajectory(attr):
 ch=next(c for c in clip['channels'] if g['nodes'][c['target']['node']]['name']=='Carried charge' and c['target']['path']==attr)
 acc=g['accessors'][clip['samplers'][ch['sampler']]['output']]
 view=g['bufferViews'][acc['bufferView']]
 return [struct.unpack_from('<fff',data,28+length+view['byteOffset']+acc.get('byteOffset',0)+12*i) for i in range(acc['count'])]
samples=[(x*1.379,y*1.379,z*1.379,sz*1.379) for (x,y,z),(sz,_,_) in zip(trajectory('translation'),trajectory('scale'),strict=True)]
assert abs(samples[-1][2]-1)<1e-5
frames='\n'.join('            {'+','.join('%.8ff'%x for x in row)+'},' for row in samples)
s=(root/'items_3d.cpp').read_text()
a=s.index('    // 1b. Smooth set-down')
b=s.index('    for (const SceneAnt& ant',a)
s=s[:a]+s[b:]
s=s.replace('        if (u < 0.62f) continue;', '        if (u < 0.027f) continue;')
a=s.index('        const float du = clamp01((u - 0.62f)')
b=s.index('        const float phase =',a)
s=s[:a]+P('handoff911.inc').read_text().replace('@FRAMES@',frames)+s[b:]
P('items_3d.cpp').write_text(s)
