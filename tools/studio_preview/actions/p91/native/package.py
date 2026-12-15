import sys,shutil,json,struct,plistlib,os
from pathlib import Path as P
root=P(os.environ['ANTS_SOURCE']).resolve()
sys.path.insert(0,str(root/'tools/ant_models'))
from build_game_pack import read_pack,write_pack
app=P('Ants Studio Preview.app/Contents')
assets=app/'Resources'/'Game'
dest=assets/'assets/models_3d'
bin=app/'MacOS'
dest.mkdir(exist_ok=True,parents=True)
bin.mkdir(exist_ok=True,parents=True)
src=P('../../../../inputs/match-assets161')
for f in ['assets','Original-Ants','Community-Maps']:
 shutil.copytree(root/f,assets/f,dirs_exist_ok=True,ignore=shutil.ignore_patterns('*.exe','*.dll','.DS_Store','models_3d','*.ini','chat.txt'))
manifest=json.loads((src/'manifest_3d.json').read_text())
for k in ['items_3d','textures_3d','terrain_3d']:
 p=src/(k+'.pack')
 read_pack(p)
 shutil.copyfile(p,dest/p.name)
items=read_pack(dest/'items_3d.pack')
for f in P('../../p911/game').glob('*bomb.glb'):
 assert f.name in items
 items[f.name]=f.read_bytes()
manifest['packs']['items_3d']=write_pack(dest/'items_3d.pack',items,write_gz=False)
assert read_pack(dest/'items_3d.pack')==items
entries={}
for glb in sorted(P('exports').glob('ant*.glb')):
 data=glb.read_bytes()
 g=json.loads(data[20:20+struct.unpack_from('<I',data,12)[0]])
 _,key,lod=glb.stem.split('_')
 meta=manifest['ants'][key][lod]
 prim=[p for m in g['meshes'] for p in m['primitives']]
 meta.update(bytes=len(data),clips=len(g['animations']),clip_names=[a['name'] for a in g['animations']],vertices=sum(g['accessors'][p['attributes']['POSITION']]['count'] for p in prim),triangles=sum(g['accessors'][p['indices']]['count']//3 for p in prim))
 entries[glb.name]=data
assert len(entries)==12
manifest['total_ant_clips']=sum(m['lod0']['clips']for m in manifest['ants'].values())
pack=dest/'ants_3d.pack'
manifest['packs']['ants_3d']=write_pack(pack,entries,write_gz=False)
assert read_pack(pack)==entries
(dest/'manifest_3d.json').write_text(json.dumps(manifest,indent=2))
shutil.copy2('build/src/ants_app/ants',bin/'ants')
with (app/'Info.plist').open('wb') as f:
 plistlib.dump(dict(CFBundleExecutable='Preview',CFBundleIconFile='Preview.icns',CFBundleIdentifier='local.ants.StudioPreview',CFBundleName='Ants Studio Preview',CFBundleDisplayName='Ants Studio Preview',CFBundlePackageType='APPL',CFBundleVersion='9.11.1',CFBundleShortVersionString='9.11.1',NSHighResolutionCapable=True),f)

import subprocess
def run(*cmd):
 subprocess.run(cmd,check=True,stdout=subprocess.DEVNULL)
shutil.copy2('build/studio_launch',bin/'Preview')
run('build/studio_lineup',root/'Original-Ants/Maps/TREASURE.LVL',assets/'Preview.LVL')
icons=P('Preview.iconset')
icons.mkdir(exist_ok=True)
for w in [16,32,128,256,512]:
 for scale in [1,2]:
  run('sips','-z',str(w*scale),str(w*scale),root/'assets/ui_3d/app_icon_3d.png','--out',icons/f'icon_{w}x{w}{"@2x" if scale==2 else ""}.png')
run('iconutil','-c','icns','--output',app/'Resources/Preview.icns',icons)
run('codesign','--force','--sign','-',bin/'ants')
run('codesign','--force','--sign','-',app.parent)
run('codesign','--verify','--deep','--strict',app.parent)
print('Ready',len(entries),manifest['total_ant_clips'])
