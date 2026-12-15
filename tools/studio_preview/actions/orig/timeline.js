// Share the transport with the sprite comparison. Free-camera playback samples
// the model's authored poses, independent of the sprite exposure sequence.
export function timeline({el,canvas,camera,controls,stopSpin,context,redraw}){
 const bar=el('strToggle').closest('.strTransport'), seek=el('strSeek')
 bar.closest('.strideTools').after(bar)
 bar.hidden=true
 const copy=document.createElement('button')
 copy.textContent='Copy pose link'
 copy.hidden=true
 document.querySelector('.spinHint div').prepend(copy)
 const rate=el('strRate'),out=el('strFrame')
 let times=[],duration=0,t=0,frame=-1,paused=false,ready=false,feedback
 const available=()=>ready&&times.length>0&&!context().compare
 function mark(){
  const i=Math.max(0,times.findLastIndex(x=>x<=t+1e-7))
  if(frame===i)return
  frame=i
  seek.value=i+1
  out.value=(i+1)+' / '+times.length
  seek.setAttribute('aria-valuetext','Frame '+(i+1)+' of '+times.length)
 }
 function sample(){
  for(const {mixer} of context().active)mixer.setTime(t)
  mark()
  redraw()
 }
 function url(includeCamera=false){
  const {ant,clip,view}=context()
  const part=view.startsWith('Full ')?'':'-'+view.toLowerCase()
  const motion=clip==='Walk'?'stride':clip==='Idle'?'rest':''
  let hash='#3d-'+ant+(motion?'-'+motion:'')+part
  if(paused&&motion){
   const q=new URLSearchParams({frame:String(frame+1)})
   if(includeCamera){
    const pose=[...camera.position.toArray(),...controls.target.toArray()]
    q.set('view',pose.map(x=>Number(x.toFixed(6))).join(','))
   }
   hash+='?'+q
  }
  return hash
 }
 function remember(){
  if(!available())return
  const hash=url(paused)
  if(location.hash!==hash)history.replaceState(history.state,'',hash)
 }
 function update(){
  const b=el('strToggle')
  b.title=paused?'Play':'Pause'
  b.setAttribute('aria-label',b.title)
  b.innerHTML='<svg viewBox="0 0 20 20"><path d="'+(paused?'M5 2v16l13-8z':'M4 3h4v14H4zM12 3h4v14h-4z')+'"/></svg>'
  copy.hidden=!paused
  copy.textContent='Copy pose link'
 }
 function jump(i,save=true){
  if(!available())return
  paused=true
  stopSpin()
  t=times[(i+times.length)%times.length]
  sample()
  update()
  if(save)remember()
 }
 function toggle(){
  if(!available())return
  if(!paused)return jump(frame)
  paused=false;update();remember()
 }
 function prepare(keep=false){
  const {active,clip,compare}=context()
  const was=keep&&paused,prev=t
  ready=false;frame=-1;times=[];t=0;paused=false
  copy.hidden=true
  bar.hidden=!compare&&clip==='Still'
  seek.removeAttribute('aria-valuetext')
  if(compare||clip==='Still')return
  const ref=active.flatMap(m=>m.clips).filter(c=>c.name===clip).sort((a,b)=>b.duration-a.duration)[0]
  if(!ref){bar.hidden=true;return}
  duration=ref.duration
  // The last key closes the loop by repeating frame one.
  times=Array.from(ref.tracks[0].times).filter(x=>x<duration-1e-6)
  if(!times.length)times=[0]
  seek.max=times.length
  ready=true
  if(keep)t=prev%duration
  paused=was
  sample();update()
  if(keep)remember()
 }
 function restore(q){
  const pos=Number(q.get('frame'))
  if(!available()||!Number.isInteger(pos)||pos<1)return
  jump(Math.min(times.length,pos)-1,false)
  const a=q.get('view')?.split(',').map(Number)
  if(a?.length===6&&a.every(v=>Number.isFinite(v)&&Math.abs(v)<80)&&Math.hypot(a[0]-a[3],a[1]-a[4],a[2]-a[5])>.001){
   controls.target.fromArray(a,3)
   camera.position.fromArray(a)
   controls.update(0)
  }
 }
 function advance(dt){
  if(!available()||paused||document.hidden)return
  t=(t+dt*Number(rate.value))%duration
  for(const {mixer} of context().active)mixer.update(dt*Number(rate.value))
  mark()
  redraw()
 }
 function bind(id,event,act){
  el(id).addEventListener(event,e=>{
   if(!available())return
   e.stopImmediatePropagation()
   act()
  },true)
 }
 bind('strToggle','click',toggle)
 bind('strPrev','click',()=>jump(frame-1))
 bind('strNext','click',()=>jump(frame+1))
 bind('strSeek','input',()=>jump(Number(seek.value)-1,false))
 seek.addEventListener('pointerdown',()=>{if(available()&&!paused)jump(frame,false)})
 seek.addEventListener('change',remember)
 seek.addEventListener('pointerup',remember)
 for(const elem of [canvas,seek])elem.addEventListener('keydown',e=>{
  if(!available())return
  if(e.code==='Space')toggle()
  else if(e.key===','||e.key==='.')jump(frame+(e.key===','?-1:1))
  else return
  e.preventDefault()
 })
 copy.onclick=async()=>{
  remember()
  const link=location.href
  try{
   if(navigator.clipboard?.writeText)await navigator.clipboard.writeText(link)
   else{
    const field=document.createElement('textarea')
    field.value=link;field.style.cssText='position:fixed;top:0;left:0;opacity:0'
    document.body.append(field)
    try{field.focus();field.select();if(!document.execCommand('copy'))throw Error('Copy blocked')}
    finally{field.remove();copy.focus({preventScroll:true})}
   }
   copy.textContent='Link copied'
   clearTimeout(feedback);feedback=setTimeout(()=>{copy.textContent='Copy pose link'},1600)
  }catch{window.prompt('Copy this pose link',link)}
 }
 function loading(){ready=false;paused=false;bar.hidden=copy.hidden=true}
 return {prepare,restore,advance,remember,loading,get paused(){return paused}}
}
