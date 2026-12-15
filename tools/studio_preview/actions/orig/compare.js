import { OrthographicCamera } from 'three'
import sprites from './atlas.png'
import cues from './cues.json'

export function comparison({el,trio,canvas,redraw,play,updateSize}){
 // An older tab can still request the bundle before the page is reloaded.
 if(!el('strOpen'))return {start(){},attach(){},aim(){},ready(){},setClip:play,enabled:false}
 const dirs=['n','ne','e','se','s','sw','w','nw']
 const names=['North','Northeast','East','Southeast','South','Southwest','West','Northwest']
 const group=el('spin'),stage=el('turntable'),sprite=el('strSprite'),ctx=sprite.getContext('2d')
 const atlas=new Image(),cam=new OrthographicCamera(-1,1,1,-1,.05,40)
 const pitch=53*Math.PI/180
 cam.position.set(0,10*Math.sin(pitch),10*Math.cos(pitch))
 cam.lookAt(0,0,0)
 const scale={worker:1.015,fire:.96,thief:.985,combat:.945,swimmer:.96,bomber:.985}
 let enabled=false,key='',ant=null,dir=0,motion='walk',mode='pair',place='align',t=0,row=null,index=-1,running=true
 let alpha=50,split=50,width=0,height=0,rect={},pointer=null
 const button=(sel,chosen)=>{for(const b of trio(sel))b.setAttribute('aria-pressed',String(chosen(b)))}
 const toggle=on=>{
  running=on
  const b=el('strToggle'),label=on?'Pause':'Play'
  b.setAttribute('aria-label',label);b.title=label
  b.innerHTML='<svg viewBox="0 0 20 20"><path d="'+(on?'M4 3h4v14H4zM12 3h4v14h-4z':'M5 2v16l13-8z')+'"/></svg>'
 }
 const href=k=>'#3d-'+k+'-'+motion+'-'+dirs[dir]+'-'+mode+'-'+place
 let queued=0
 function links(save=true){
  clearTimeout(queued)
  if(enabled&&save){
   const scene=location.hash,target=href(key)
   if(target!==scene)queued=setTimeout(()=>{
    if(enabled&&location.hash===scene&&target===href(key))history.replaceState(null,'',target)
   },180)
  }
  el('strOpen').href=href(key==='all'?'combat':key)
  el('strOpen').hidden=!(key in scale)
  const all=el('spinAll')
  if(enabled)all.removeAttribute('aria-current')
  all.href=enabled?'#3d-'+key:'#3d-all'
  all.textContent=enabled?'Rotate in 3D':'All nine'
  for(const link of trio('#roster a')){
   let k=link.dataset.character
   link.href=enabled&&k in scale?href(k):'#3d-'+k
   if(k===key)link.setAttribute('aria-current','true')
   else link.removeAttribute('aria-current')
  }
 }
 function setClip(m){
  if(enabled){motion=m==='Idle'?'idle':'walk';switchLoop()}
  else{
   if(m!=='Still')motion=m.toLowerCase()
   el('strOpen').href=href(key==='all'?'combat':key)
   play(m)
  }
 }
 function start(hash,k){
  const [,,action,angle,style,pos]=hash.split('-')
  const was=enabled
  enabled=(action==='walk'||action==='idle')&&k in scale
  key=k;ant=null;row=null
  if(enabled){
   dir=dirs.includes(angle)?dirs.indexOf(angle):0
   motion=action
   mode=['pair','wipe','fade'].includes(style)?style:'pair'
   place=pos==='game'?'game':'align'
   if(!atlas.src)atlas.src=sprites
   toggle(was?running:!matchMedia('(prefers-reduced-motion: reduce)').matches)
  }
  group.classList.toggle('checking',enabled)
  for(const n of trio('.strideTools,.strMenu'))n.hidden=!enabled
  sprite.hidden=el('strLabel').hidden=!enabled
  delete sprite.dataset.slot
  ctx.clearRect(0,0,sprite.width,sprite.height)
  el('strDivider').hidden=true
  if(enabled)stage.dataset.style=mode
  else delete stage.dataset.style
  if(enabled)canvas.setAttribute('aria-label','3D model at game scale')
  else canvas.setAttribute('aria-label','Drag to rotate, middle-drag to pan. Space pauses playback. Zoom with plus and minus.')
  canvas.tabIndex=enabled?-1:0
  links(false)
 }
 function attach(item){
  links(false)
  if(!enabled)return
  ant=item
  setMode(mode,false)
  switchLoop(false)
 }
 function updateCut(){
  const wipe=mode==='wipe',value=wipe?split:alpha
  el('strDivider').hidden=!wipe
  el('strParameter').textContent=wipe?'Wipe':'3D opacity'
  el('strSlider').value=value
  el('strPercent').value=value+'%'
  stage.style.setProperty('--cut',value+'%')
 }
 function setMode(style,save=true){
  mode=style;stage.dataset.style=mode
  button('[data-view]',b=>b.dataset.view===mode)
  group.querySelector('.strBlend').hidden=mode==='pair'
  updateCut();links(save);updateSize()
 }
 function geometry(){
  if(!row||!enabled)return
  const w=canvas.width,h=canvas.height
  if(!w||!h)return
  width=w;height=h
  sprite.width=w;sprite.height=h
  const pad=canvas.clientWidth<520?60:77
  const px=Math.max(.5,Math.min(w/row.span[0],(h-pad*h/Math.max(1,canvas.clientHeight))/row.span[1]))
  const [sx,sy]=place==='align'?row.align:[0,0]
  const [cx,cy]=row.center
  // Both halves use the same virtual pixel size. Registration is one translation for the whole loop.
  const scale3D=32*1.4*scale[key],lens=Math.sin(pitch)/scale3D
  cam.left=(cx-sx-w/(2*px))/scale3D;cam.right=(cx-sx+w/(2*px))/scale3D
  cam.top=(5.12+sy-cy+h/(2*px))*lens;cam.bottom=(5.12+sy-cy-h/(2*px))*lens
  cam.updateProjectionMatrix()
  rect={px,x:w/2-px*cx,y:h/2-px*cy}
  index=-1;redraw()
 }
 function switchLoop(save=true,keep=false){
  if(!ant)return
  row=cues[key][dir][motion==='idle'?'st':'wg']
  ant.anchor.rotation.y=(4-dir)*Math.PI/4
  const clip=motion==='idle'?'Idle':'Walk'
  play(clip)
  const duration=row.seq.at(-1)[1]
  t=keep?t%duration:0
  el('strSeek').max=row.seq.length
  el('strHeading').textContent=names[dir]
  button('#strDirections button',b=>b.dataset.heading===dirs[dir])
  button('[data-place]',b=>b.dataset.place===place)
  const native=Math.round(1000*ant.clips.find(c=>c.name===clip).duration)
  const note=place==='align'?'Both use the game scale. Only the 3D model moves to align the outlines.':'Both use their in-game positions and the same scale.'
  el('strNote').textContent=note+(duration<native?' This angle uses the opening '+(duration/1000)+' s of the 3D idle.':duration>native?' The 3D idle repeats before the sprite loop ends.':'')
  links(save);geometry()
 }
 function draw(dt,force){
  if(!ant||!row||!enabled)return
  if(canvas.width!==width||canvas.height!==height)geometry()
  if(running&&!document.hidden)t=(t+dt*1000*Number(el('strRate').value))%row.seq.at(-1)[1]
  const i=row.seq.findIndex(frame=>frame[1]>t)
  if(index===i&&!force)return
  index=i
  const [slot,end]=row.seq[i],start=i===0?0:row.seq[i-1][1]
  // Sample the animated mesh at the midpoint of the original exposure.
  ant.mixer.setTime((start+end)/2000)
  el('strFrame').value=(i+1)+' / '+row.seq.length
  el('strSeek').value=i+1
  sprite.dataset.slot=slot
  const {x,y,px}=rect
  ctx.clearRect(0,0,width,height);ctx.save()
  ctx.translate(x,y);ctx.scale(dir>4?-px:px,px)
  ctx.imageSmoothingEnabled=false
  ctx.drawImage(atlas,slot%22*96,Math.floor(slot/22)*100,96,100,dir>4?-49:-48,-51,96,100)
  ctx.restore()
  return cam
 }
 function seek(i){
  if(!row)return
  toggle(false)
  const n=row.seq.length
  i=(i+n)%n
  t=((i?row.seq[i-1][1]:0)+row.seq[i][1])/2
  index=-1;redraw()
 }
 for(const [i,heading]of dirs.entries()){
  const b=document.createElement('button')
  b.dataset.heading=heading;b.setAttribute('aria-label',names[i]);b.textContent=heading.toUpperCase()
  b.onclick=()=>{dir=i;switchLoop(true,true)}
  el('strDirections').appendChild(b)
 }
 for(const b of trio('[data-place]'))b.onclick=()=>{place=b.dataset.place;switchLoop(true,true)}
 for(const b of trio('[data-view]'))b.onclick=()=>setMode(b.dataset.view)
 el('strToggle').onclick=()=>toggle(!running)
 el('strPrev').onclick=()=>seek(index-1)
 el('strNext').onclick=()=>seek(index+1)
 el('strSeek').oninput=e=>seek(+e.target.value-1)
 el('strSlider').oninput=e=>{if(mode==='fade')alpha=+e.target.value;else split=+e.target.value;updateCut()}
 function wipe(e){
  const r=stage.getBoundingClientRect()
  split=Math.max(0,Math.min(100,Math.round((e.clientX-r.left)*100/r.width)));updateCut()
 }
 stage.addEventListener('pointerdown',e=>{
  if(!enabled||mode!=='wipe'||!e.isPrimary)return
  pointer=e.pointerId;stage.setPointerCapture(pointer);wipe(e)
 })
 stage.addEventListener('pointermove',e=>{if(e.pointerId===pointer)wipe(e)})
 stage.addEventListener('lostpointercapture',()=>{pointer=null})
 function aim(az){
  if(enabled||!key)return
  const next=(Math.round(az/(Math.PI/4))+12)%8
  if(next===dir)return
  dir=next
  el('strOpen').href=href(key)
 }
 return {start,attach,setClip,draw,geometry,aim,get enabled(){return enabled},ready(){return enabled?atlas.decode():Promise.resolve()}}
}
