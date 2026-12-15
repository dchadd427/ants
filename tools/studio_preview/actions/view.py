from pathlib import Path as P
import shutil
old=P('actions/orig')
stage=P('../Treasure Eight/Art')
def swap(s,start,end,new):
 i=s.index(start);j=s.index(end,i)
 return s[:i]+new+s[j:]
def sub(s,a,b):
 assert a in s,a
 return s.replace(a,b)
html=(old/'spin.html').read_text().replace('R8.4','R9.11')
html=html.replace('<div class="strideTools" hidden>',"""<div id="actMenu" hidden>
  <button id="prevMove" title="Previous action" aria-label="Previous action">‹</button>
  <select id="moreMoves" aria-label="More animations"></select>
  <button id="nextMove" title="Next action" aria-label="Next action">›</button>
</div>
<div class="strideTools" hidden>""")
css=(old/'spin.css').read_text()+"""
#actMenu{display:flex;gap:7px;align-items:center;margin:10px 0 0}
#actMenu[hidden]{display:none}
#actMenu button{min-width:42px;min-height:42px;font-size:25px;line-height:1;padding:2px}
#moreMoves{min-width:0;flex:1;border:1px solid #b8c6b9;background:#fffefa;color:#123e35;border-radius:9px;padding:8px 12px;font:inherit;font-size:16px;font-weight:650;height:42px;cursor:pointer}
#moreMoves.featured{background-color:#143f35;color:white;border-color:#143f35}
#moreMoves option,#moreMoves optgroup{background:#fffefa;color:#143f35}
#strDirections button:disabled{opacity:.32;cursor:default}
#spin [hidden]{display:none!important}
@media(max-width:800px){#actMenu{margin-top:7px}#moreMoves{padding-inline:6px}#actMenu button{min-width:38px}#spin .spinDisplay{min-width:0}}
"""
for name,part,out in [('index.html','spin.html',html),('studio.css','spin.css',css)]:
 src=(old/name).read_text()
 result=sub(src,(old/part).read_text().strip(),out.strip())
 (stage/name).write_text(result)
 P(part).write_text(out)
time=(old/'timeline.js').read_text().replace("clip==='Idle'?'rest':''","clip==='Idle'?'rest':clip==='Still'?'':'action-'+clip.toLowerCase()")
time=time.replace("if(!times.length)times=[0]", """if(!times.length)times=[0]
  if(clip!=='Idle'&&clip!=='Walk')times.push(duration-1e-6)""")
P('timeline.js').write_text(time)
s=(old/'viewer.js').read_text()
s="""import {linger} from './actions/linger.mjs'
import moves from './actions/moves.json'
import {actionList,available,names as actionNames} from './actions/menu.js'
"""+s
s=s.replace('let generation=','let stillBounds, generation=')
s=s.replace('if(p.userData.face)user.face=true','''if(p.userData.face)user.face=true
    if(p.userData.effect)user.effect=true''')
s=s.replace('o.castShadow=o.receiveShadow=true','''o.castShadow=o.receiveShadow=!user.effect
   if(o.isSkinnedMesh)o.frustumCulled=false''')
s=s.replace('function play(name,keep=false){' ,"""const choose=actionList(el,name=>{
 if(!review.enabled&&view!=='Full ant'){
  clip=name;display(active,'',false);player.remember()
 }else{
  review.setClip(name)
  if(!review.enabled)player.remember()
 }
})
function play(name,keep=false){
 if(!available(ant,name))name='Still'
 const hadAction=!!moves.bounds[ant]?.[clip]
 choose(ant,name,review.enabled)
 const ext=moves.bounds[ant]?.[name]
 if(!review.enabled&&stillBounds&&view==='Full ant'){
  bounds=ext?new T.Box3(new T.Vector3(...ext.slice(0,3)),new T.Vector3(...ext.slice(3))):stillBounds
  if(ext||hadAction)reset(false,camera.position.clone().sub(controls.target).normalize())
  if(active[0])active[0].shade.visible=!/^(Blown|Death|Hatch|Drown|Swim|Enter|Surface|Dive|Steal|IdleWater|.*Water)/.test(name)
 }""")
s=s.replace("for(const {o,kit,face} of meshes)","for(const {o,kit,face,effect} of meshes)")
s=s.replace('if(!o.visible)continue','if(!o.visible||effect)continue')
s=s.replace(" if(bounds.isEmpty())"," stillBounds=bounds.clone()\n if(bounds.isEmpty())")
s=s.replace(" else{reset();play(clip,keep);review.attach(null);review.aim(controls.getAzimuthalAngle())}"," else{reset();review.attach(null);review.setClip(clip,keep);review.aim(controls.getAzimuthalAngle())}")
s=s.replace(" if(part==='stride'||part==='rest'){",""" if(part==='action'){
  clip=actionNames[detail]||'Still'
  part=hash.split('-')[4]||''
 }else if(part==='stride'||part==='rest'){""")
s=s.replace(" if(!open){open=true;", """ if(!available(key,clip))clip='Idle'
 if(!open){open=true;""")
s=s.replace('if(review.enabled)spin(false)',"if(review.enabled)spin(false)\n choose(key,clip,review.enabled)")
s=s.replace("if(!review.enabled&&hash.endsWith('-front'))","if(!review.enabled&&part==='front')")
for a in ['back','profile','side','rear','seal','low','hip']:
 s=s.replace("if(!review.enabled&&hash.endsWith('-"+a+"'))","if(!review.enabled&&part==='"+a+"')")
s=s.replace("const hash='#3d-'+ant+(label===full?'':'-'+label.toLowerCase())","const hash='#3d-'+ant+(moves.bounds[ant]?.[clip]?'-action-'+clip.toLowerCase():'')+(label===full?'':'-'+label.toLowerCase())")
s=s.replace("loader.loadAsync(k+'.glb')","loader.loadAsync(k+'.glb?review=R9.11')")
s=s.replace('o.castShadow=o.receiveShadow=!user.effect','o.castShadow=o.receiveShadow=!user.effect||o.name.startsWith("Remains")')
s=sub(s,'const meshes=[],model=g.scene','linger(g)\n  const meshes=[],model=g.scene')
s=sub(s," clip=name\n for(const {mixer,clips} of active){",""" clip=name
 renderer.clippingPlanes=name==='Steal'?[new T.Plane(new T.Vector3(0,1,0),.002)]:[]
 ground.visible=!review.enabled&&view==='Full ant'&&name!=='Steal'
 for(const {mixer,clips} of active){""")
s=sub(s,'  display(list,part)','  display(list,review.enabled?"":part)')
P('viewer.js').write_text(s)
s=(old/'compare.js').read_text()
s="""import extra from '../actions/moves.json'
import effects from '../actions/sprites.png'
import {names as actionNames} from '../actions/menu.js'
"""+s
s=s.replace("const atlas=new Image(),cam=","const actionAtlas=new Image(),atlas=new Image(),cam=")
s=s.replace(" const href=k=>", """ const support=(k,tag)=>tag!=='blink'&&extra.views[k]?.[tag]
 const extraMode=()=>!!support(key,motion)
 const href=k=>""")
s=sub(s,"'+motion+'-'+dirs[dir]", "'+(support(k,motion)||['walk','idle'].includes(motion)?motion:'walk')+'-'+dirs[dir]")
s=s.replace("+'-'+dirs[dir]+'-'+mode", "+'-'+dirs[support(k,motion)&&!support(k,motion).includes(dir)?4:dir]+'-'+mode")
s=s.replace("el('strOpen').hidden=!(key in scale)","el('strOpen').hidden=!(key in scale)||motion==='blink'")
s=s.replace("all.href=enabled?'#3d-'+key:'#3d-all'","all.href=enabled?'#3d-'+key+(extraMode()?'-action-'+motion:''):'#3d-all'")
s=swap(s," function setClip(m)"," function start(hash",""" function setClip(m,keep=false){
  motion=m==='Still'?'walk':m.toLowerCase()
  if(enabled){switchLoop()}
  else{
   el('strOpen').hidden=!(key in scale)||motion==='blink'
   el('strOpen').href=href(key==='all'?'combat':key)
   play(m,keep)
  }
 }
""")
s=s.replace("enabled=(action==='walk'||action==='idle')&&k in scale","enabled=!!(action==='walk'||action==='idle'||support(k,action))&&k in scale")
s=s.replace("if(!atlas.src)atlas.src=sprites","if(!atlas.src)atlas.src=sprites\n   if(!actionAtlas.src)actionAtlas.src=effects")
s=s.replace("  row=cues[key][dir][motion==='idle'?'st':'wg']", """  const valid=support(key,motion)
  if(valid&&!valid.includes(dir))dir=valid.includes(4)?4:valid[0]
  for(const [i,b] of Array.from(el('strDirections').children).entries())b.disabled=!!valid&&!valid.includes(i)
  row=valid?extra.rows[key][dir][motion]:cues[key][dir][motion==='idle'?'st':'wg']""")
s=s.replace("const clip=motion==='idle'?'Idle':'Walk'","const clip=actionNames[motion]||(motion==='idle'?'Idle':'Walk')")
s=s.replace("  links(save);geometry()", """  if(valid)el('strNote').textContent=(motion==='idlelookout'?'Reference uses Thief’s idle. ':'')+(valid.length===1?'The original has one view. ':valid.length===4?'The original has four directions. ':'')+(place==='align'?'Aligned at the same scale. ':'Game placement. ')+'Timing follows the selected sprite.'
  links(save||!!valid);geometry()""")
s=s.replace("ant.mixer.setTime((start+end)/2000)","ant.mixer.setTime(extraMode()?(start+end)/2/row.dur*ant.clips.find(c=>c.name===actionNames[motion]).duration:(start+end)/2000)")
s=s.replace("ctx.drawImage(atlas,slot%22", """if(extraMode()){
   const layers=row.seq[i][2]
   for(let j=layers.length-1;j>=0;j--){
    const [id,xx,yy]=layers[j],[u,v,w,h]=extra.regions[id]
    ctx.drawImage(actionAtlas,u,v,w,h,xx-(dir>4?1:0),yy,w,h)
   }
  }else ctx.drawImage(atlas,slot%22""")
s=s.replace("enabled?atlas.decode():Promise.resolve()", "enabled?Promise.all([atlas.decode(),actionAtlas.decode()]):Promise.resolve()")
# Smooth the 3D effect even on the 200 ms reference holds. Scrubbing
# continues to land on the exact midpoint of the selected sprite.
s=sub(s,'  if(index===i&&!force)return',"""  const continuous=running&&(/^(death[1-4]|drown)$/.test(motion)||(motion==='attack'&&key==='thief'))
  if(continuous)ant.mixer.setTime(t/row.dur*ant.clips.find(c=>c.name===actionNames[motion]).duration)
  if(index===i&&!force)return continuous?cam:undefined""")
s=sub(s,'  ant.mixer.setTime(extraMode()?', '  if(!continuous)ant.mixer.setTime(extraMode()?')
s=sub(s," const dirs="," let trailMs=0\n const dirs=")
s=sub(s,"  t=keep?t%duration:0","""  trailMs=/^death[1-4]$/.test(motion)?Math.round(1000*ant.clips.find(c=>c.name===clip).duration):0
  t=keep?t%(trailMs||duration):0""")
s=sub(s,'  links(save||!!valid);geometry()',"""  if(trailMs)el('strNote').textContent='The sprite ends at '+(duration/1000).toFixed(2)+' s. The '+(motion==='death4'?'smoke':'dust')+' keeps drifting in 3D. Scrub the full effect in the free view.'
  links(save||!!valid);geometry()""")
s=sub(s,")%row.seq.at(-1)[1]",")%(trailMs||row.seq.at(-1)[1])")
s=sub(s,'  const i=row.seq.findIndex',"""  if(trailMs && t>=row.dur){
   // The original has ended. Do not hold its final frame, stretch it
   // or restart the next ant before the particles have dispersed.
   if(index!==row.seq.length){
    ctx.clearRect(0,0,width,height);sprite.dataset.slot='clear'
    el('strFrame').value=motion==='death4'?'Smoke':'Dust'
    el('strSeek').value=row.seq.length;index=row.seq.length
   }
   ant.mixer.setTime(t/1000)
   return cam
  }
  const i=row.seq.findIndex""")
s=sub(s,"if(continuous)ant.mixer.setTime(t/row.dur", "if(continuous)ant.mixer.setTime(trailMs?t/1000:t/row.dur")
s=sub(s,"if(!continuous)ant.mixer.setTime(extraMode()?", "if(!continuous)ant.mixer.setTime(trailMs?t/1000:extraMode()?")
s=sub(s,"()=>seek(index+1)","()=>seek(index===row.seq.length?0:index+1)")
s=s.replace("const continuous=running&&(/^(death[1-4]|drown)$/.test(motion)||(motion==='attack'&&key==='thief'))","const continuous=running&&/^(death[1-4]|drown|attack|startfire|plantbomb|steal|idlelookout|shovel(water)?|bridgedemolish(land|water))$/.test(motion)")
P('stride/compare.js').write_text(s)
doc=(old/'Readme.md').read_text()
doc=sub(doc,'The six classic roles also support the original sprite comparison.',"""Select one of the six classic roles and use **More animations** beneath the model. The arrows cycle through actions. Pause to scrub or share a pose. Try [Fire’s magnifier](index.html#3d-fire-action-startfire), [Thief’s bandana](index.html#3d-thief-action-attack) or [Swimmer’s bridge stroke](index.html#3d-swimmer-action-shovelwater).

**Compare sprites** opens the reference angles for the selected action. Use Side by side, Wipe or Overlay and step through the original exposures. The 3D timeline follows the selected reference duration. After a fall or smoke burst, the sprite clears while the 3D particles finish drifting. The free view lets you scrub that extra time. Blink is a 3D study with no separate sprite sequence. Thief’s lookout uses the idle reference. The six GLBs contain 115 action clips in addition to their twelve idle and walk loops. The studio is an art preview independent of game logic.""")
(stage/'Readme.md').write_text(doc)
