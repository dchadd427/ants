import {timeline} from './timeline.js'
import {comparison} from './stride/compare.js'
import * as T from 'three'
import {GLTFLoader} from 'three/addons/loaders/GLTFLoader.js'
import {OrbitControls} from 'three/addons/controls/OrbitControls.js'
import {RoomEnvironment} from 'three/addons/environments/RoomEnvironment.js'
const el=id=>document.getElementById(id),canvas=el('orbit'),state=el('spinStatus')
const recruits=['digger','ranger','medic']
const models=['worker','fire','thief','combat','swimmer','bomber',...recruits]
const title=s=>s==='digger'?'Miner':s==='all'?'All nine':s==='trio'?'New ants':s[0].toUpperCase()+s.slice(1)
const scene=new T.Scene(),camera=new T.PerspectiveCamera(30,1,.006,80)
const renderer=new T.WebGLRenderer({canvas,antialias:true,alpha:true,powerPreference:'high-performance'})
renderer.setPixelRatio(Math.min(2,window.devicePixelRatio))
renderer.toneMapping=T.NeutralToneMapping
renderer.toneMappingExposure=0.97
renderer.shadowMap.enabled=true
renderer.shadowMap.type=T.PCFSoftShadowMap
const controls=new OrbitControls(camera,canvas)
controls.enableDamping=true
controls.dampingFactor=.12
controls.autoRotateSpeed=2.05
controls.enablePan=true
controls.screenSpacePanning=true
controls.mouseButtons.MIDDLE=T.MOUSE.PAN
// Keep browser autoscroll and paste off the model while the wheel is held.
for(const event of ['mousedown','auxclick'])canvas.addEventListener(event,e=>{
 if(e.button===1)e.preventDefault()
})
controls.zoomSpeed=1.05
controls.rotateSpeed=.72
const room=new RoomEnvironment(),pm=new T.PMREMGenerator(renderer)
scene.environment=pm.fromScene(room,.035).texture
scene.environmentIntensity=.38
room.dispose();pm.dispose()
const loader=new GLTFLoader(),cache=new Map(),actors=new T.Group()
scene.add(actors)
scene.add(new T.HemisphereLight(0xfffbec,0xddbfac,.41))
function light(color,strength,x,y,z){
 const l=new T.DirectionalLight(color,strength);l.position.set(x,y,z);scene.add(l);return l
}
const key=light(0xfff3dc,2.18,3,6,2.75)
light(0xd6edff,.71,-4,2.5,3)
light(0xffe3b1,2.72,-2,3,-4)
key.castShadow=true;key.shadow.mapSize.set(1024,1024);key.shadow.bias=-.00024;key.shadow.normalBias=.0021
const ground=new T.Mesh(new T.PlaneGeometry(50,50),new T.ShadowMaterial({color:0x33200d,opacity:.115,depthWrite:false}))
ground.rotation.x=-Math.PI/2;ground.receiveShadow=true;ground.position.y=-.002;scene.add(ground)
const disk=document.createElement('canvas');disk.width=disk.height=128
const ctx=disk.getContext('2d'),shadow=ctx.createRadialGradient(64,64,2,64,64,64)
shadow.addColorStop(0,'rgba(53,28,5,.44)');shadow.addColorStop(.55,'rgba(68,31,5,.15)');shadow.addColorStop(1,'rgba(68,31,5,0)')
ctx.fillStyle=shadow;ctx.fillRect(0,0,128,128)
const patch=new T.Mesh(new T.PlaneGeometry(1,1),new T.MeshBasicMaterial({map:new T.CanvasTexture(disk),transparent:true,depthWrite:false}))
patch.rotation.x=-Math.PI/2
let generation=0,ant,view='Full ant',clip='Still',open=false,last=0,distance=1,dirty=true,active=[],bounds
const trio=(id)=>Array.from(document.querySelectorAll(id))
for(const k of models){
 const link=document.createElement('a');link.href='#3d-'+k;link.dataset.character=k
 link.innerHTML='<img alt="" src="mini-'+k+'.webp">'+title(k)
 el('roster').append(link)
}
const direction=(az,alt)=>new T.Vector3(Math.sin(az)*Math.cos(alt),Math.sin(alt),Math.cos(az)*Math.cos(alt))
function reset(auto=true,vec){
 if(!bounds)return
 const center=bounds.getCenter(new T.Vector3()),size=bounds.getSize(new T.Vector3())
 const team=ant==='all'||ant==='trio'
 const span=team?Math.max(size.y+size.z*.52,size.x/camera.aspect):Math.max(size.y,Math.max(size.x,size.z)/camera.aspect)
 distance=span/(2*Math.tan(camera.fov*Math.PI/360))*(team?1.11:1.18)+size.z*(team?.17:.28)
 // Keep the antennae clear of the comparison button on short phone canvases.
 if(!team&&view==='Full ant'&&canvas.clientHeight<550){
  const side=vec&&Math.abs(vec.x)>.98
  distance*=side?1.115:1.09
  center.y+=size.y*(side?.034:.048)
 }
 controls.minDistance=distance*.15;controls.maxDistance=distance*3
 controls.enableDamping=false
 if(!auto)spin(false)
 controls.update(0)
 controls.target.copy(center)
 camera.position.copy(controls.target).addScaledVector(vec||direction(team?0:.26,ant==='trio'?.12:team?.41:.17),distance)
 controls.update(0)
 controls.enableDamping=true
 dirty=true
}
function resize(){
 const w=canvas.clientWidth,h=canvas.clientHeight
 if(!w||!h)return
 camera.aspect=w/h;camera.updateProjectionMatrix();renderer.setSize(w,h,false)
 if(review.enabled)review.geometry()
 else if(bounds&&!player.paused)reset(true,camera.position.clone().sub(controls.target).normalize())
 dirty=true
}
const review=comparison({el,trio,canvas,redraw(){dirty=true},play,updateSize:resize})
const player=timeline({el,canvas,camera,controls,stopSpin:()=>spin(false),
 context:()=>({ant,active,clip,view,compare:review.enabled}),redraw(){dirty=true}})
new ResizeObserver(resize).observe(canvas)
function spin(value){
 controls.autoRotate=value
 el('rotAuto').setAttribute('aria-pressed',String(value));dirty=true
}
controls.addEventListener('start',()=>spin(false))
controls.addEventListener('change',()=>{dirty=true;review.aim(controls.getAzimuthalAngle())})
el('rotHome').onclick=()=>reset(false)
el('rotAuto').onclick=()=>spin(!controls.autoRotate)
for(const b of trio('[data-angle]'))b.onclick=()=>reset(false,direction(+b.dataset.angle*Math.PI/180,ant==='all'?.46:0))
function zoom(f){camera.position.sub(controls.target).multiplyScalar(f).add(controls.target);controls.update(0);dirty=true}
el('rotCloser').onclick=()=>zoom(.8);el('rotFarther').onclick=()=>zoom(1.25)
canvas.addEventListener('keydown',e=>{
 const dirs={ArrowUp:[0,-.16],ArrowDown:[0,.16],ArrowLeft:[-.22,0],ArrowRight:[.22,0]}
 if(dirs[e.key]){
  const [x,y]=dirs[e.key];spin(false)
  camera.position.copy(controls.target).addScaledVector(direction(controls.getAzimuthalAngle()+x,Math.PI/2-controls.getPolarAngle()-y),controls.getDistance());controls.update(0);dirty=true
 }else if(['+','='].includes(e.key))zoom(.8)
 else if(e.key==='-')zoom(1.25)
 else return
 e.preventDefault()
})
function get(k){
 if(cache.has(k))return cache.get(k)
 const model=loader.loadAsync(k+'.glb').then(g=>{
  const meshes=[],model=g.scene
  model.traverse(o=>{
   if(!o.isMesh)return
   let user={}
   for(let p=o;p;p=p.parent){
    if(p.userData.kit)user.kit=p.userData.kit
    if(p.userData.face)user.face=true
   }
   o.castShadow=o.receiveShadow=true
   meshes.push({o,...user})
  })
  const mixer=new T.AnimationMixer(model),anchor=new T.Group()
  anchor.name=k;anchor.add(model)
  const shade=patch.clone();shade.scale.set(k==='combat'?1.43:.9,.74,1);shade.position.y=.0001;anchor.add(shade)
  return {k,model,anchor,mixer,clips:g.animations,meshes,shade}
 }).catch(e=>{cache.delete(k);throw e})
 cache.set(k,model);return model
}
function play(name,keep=false){
 clip=name
 for(const {mixer,clips} of active){
  mixer.stopAllAction()
  const anim=clips.find(c=>c.name===clip)
  if(anim)mixer.clipAction(anim).reset().play()
  mixer.update(0)
 }
 for(const b of trio('[data-clip]'))b.setAttribute('aria-pressed',String(b.dataset.clip===clip))
 player.prepare(keep)
 dirty=true
}
for(const b of trio('[data-clip]'))b.onclick=()=>{
 review.setClip(b.dataset.clip)
 if(!review.enabled){
  if(clip==='Still')history.replaceState(null,'','#3d-'+ant+(view.startsWith('Full ')?'':'-'+view.toLowerCase()))
  else player.remember()
 }
}
const priority=['Helmet','Headlamp','Cap','Plume','Scarf','Kit','Bow','Bracer','Quiver','Gloves','Tools','Goggles','Harness','Mask','Bandana','Magnifier','Belt','Backpack','Armband','Satchel','Snorkel','Tank','Fins','Shovel','Carapace','Antennae','Mandibles']
function display(list,wanted,keep=false){
 active=list
 const group=ant==='all'||ant==='trio',full=group?'Full squad':'Full ant'
 const used=new Set(list.flatMap(x=>x.meshes.map(m=>m.kit)))
 const menu=[full,'Head',...(group?[]:priority.filter(v=>used.has(v)))]
 view=menu.find(v=>v.toLowerCase()===wanted)||full
 const bar=el('spinParts');bar.replaceChildren()
 for(const label of menu){
  const b=document.createElement('button')
  b.textContent=label;b.setAttribute('aria-pressed',String(label===view));bar.append(b)
  b.onclick=()=>{
   const hash='#3d-'+ant+(label===full?'':'-'+label.toLowerCase())
   history.replaceState(null,'',hash)
   display(list,label.toLowerCase(),true)
  }
 }
 actors.clear();bounds=new T.Box3()
 const axis=group?3.1:1.04,sc=key.shadow.camera
 Object.assign(sc,{left:-axis,right:axis,bottom:-axis,top:axis,near:1,far:13});sc.updateProjectionMatrix()
 for(const {anchor,mixer,meshes,shade,k} of list){
  mixer.stopAllAction()
  const i=[...recruits,'bomber','worker','thief','swimmer','combat','fire'].indexOf(k)
  const row=Math.floor(i/3)
  anchor.position.set(group?(i%3-1)*(ant==='trio'?.75:1.02):0,group?row*.48:0,ant==='all'?(1-row)*1.13:0)
  anchor.rotation.y=group?(1-i%3)*.21:0
  actors.add(anchor);anchor.updateMatrixWorld(true)
  shade.visible=view===full&&!group
  for(const {o,kit,face} of meshes){
   o.visible=view===full||view==='Head'&&!!face||kit===view
   if(!o.visible)continue
   if(o.isSkinnedMesh)o.computeBoundingBox()
   const box=o.isSkinnedMesh?o.boundingBox:o.geometry.boundingBox
   bounds.union(box.clone().applyMatrix4(o.matrixWorld))
  }
 }
 if(bounds.isEmpty())throw Error('No geometry for '+view)
 ground.visible=view===full&&!group
 if(review.enabled){ground.visible=false;active[0].shade.visible=false;review.attach(active[0])}
 else{reset();play(clip,keep);review.attach(null);review.aim(controls.getAzimuthalAngle())}
 el('spinName').textContent=title(ant)
 el('spinFile').hidden=group
 el('spinFile').href=ant+'.glb'
 el('spinFile').textContent='Download '+title(ant)+' GLB ↓'
 el('spinStudy').hidden=recruits.includes(ant)||ant==='trio'
 el('spinTrio').hidden=review.enabled
 el('spinStudy').href=ant==='fire'?'#fire-hat':'#squad'
 el('spinStudy').textContent=ant==='fire'?'Helmet concept':'Squad concept'
 state.hidden=true
 canvas.dataset.model=ant;canvas.dataset.part=view
 dirty=true
}
function tick(ts){
 if(!open)return
 const dt=Math.max(0,Math.min((ts-last)/1000,.06));last=ts
 if(review.enabled){
  if(active.length){
   const fixed=review.draw(dt,dirty)
   if(fixed){renderer.render(scene,fixed);dirty=false}
  }else if(dirty){renderer.clear();dirty=false}
  requestAnimationFrame(tick);return
 }
 controls.update(dt)
 player.advance(dt)
 if(dirty){
  renderer.render(scene,camera);dirty=false
 }
 requestAnimationFrame(tick)
}
async function show(hash){
 const id=++generation
 player.loading()
 const [path,query]=hash.split('?')
 hash=path
 let [,key,part,detail]=hash.split('-')
 if(key==='miner')key='digger'
 // Preserve classic links and allow opening a motion in the free camera.
 if(part==='stride'||part==='rest'){
  clip=part==='stride'?'Walk':'Idle'
  part=detail||''
 }
 if(!models.includes(key)&&key!=='all'&&key!=='trio')key='fire'
 if(!open){open=true;requestAnimationFrame(tick)}
 if(key!==ant)spin(false)
 ant=key;bounds=null;actors.clear();active=[];dirty=true
 review.start(hash,key)
 if(review.enabled)spin(false)
 resize()
 delete canvas.dataset.model;delete canvas.dataset.part
 el('spinName').textContent=title(key)
 el('spinFile').hidden=true
 el('spinParts').replaceChildren()
 for(const b of trio('#roster a, #spinAll, #spinTrio')){
  if(b.hash==='#3d-'+key)b.setAttribute('aria-current','true')
  else b.removeAttribute('aria-current')
 }
 state.hidden=false;state.textContent=key==='all'?'Loading the squad…':'Loading '+title(key)+'…'
 try{
  const [list]=await Promise.all([Promise.all((key==='all'?models:key==='trio'?recruits:[key]).map(get)),review.ready()])
  if(id!==generation||!open)return
  display(list,part)
  if(!review.enabled&&hash.endsWith('-front'))reset(false,direction(0,.04))
  if(!review.enabled&&hash.endsWith('-back'))reset(false,direction(Math.PI,.15))
  if(!review.enabled&&hash.endsWith('-rear'))reset(false,direction(2.45,.14))
  if(!review.enabled&&hash.endsWith('-profile'))reset(false,direction(Math.PI/2,0))
  if(!review.enabled&&hash.endsWith('-side'))reset(false,direction(-Math.PI/2,.04))
  if(!review.enabled&&hash.endsWith('-seal'))reset(false,direction(.24,.61))
  if(!review.enabled&&hash.endsWith('-low'))reset(false,direction(-.3,-.39))
  if(!review.enabled&&hash.endsWith('-hip'))reset(false,direction(-2.04,.17))
  if(!review.enabled)player.restore(new URLSearchParams(query))
 }catch(e){
  if(id!==generation)return
  console.error(e)
  state.textContent='Couldn’t load the model. '
  const b=document.createElement('button');b.textContent='Retry';b.onclick=()=>show(hash);state.append(b)
 }
}
window.squadStudio={show,stop(){generation++;open=false;spin(false)}}
