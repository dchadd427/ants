import fs from 'node:fs'
import {T,V,rot,path,smooth} from './glb.mjs'
const rows=JSON.parse(fs.readFileSync(new URL('./p96/reference.json',import.meta.url)))
const atlas=JSON.parse(fs.readFileSync(path+'actions149.json'))[2]
// Each frame's timestamp is exclusive. The final 16 frames are air
// leaving the surface, not another swim/struggle loop.
export function timing(k){
 const track=rows[k]
 if(!track)return null
 const duration=track.at(-1)[0],body=track[k==='combat'?0:1][0],splash=track[5][0]
 // The 3D struggle occupies part of the reference's bubbles-only tail.
 return {track,duration,body,splash,sinkEnd:1220,vanish:2220}
}
export function bubbles(k,rig,blue,foam){
 const {track,duration}=timing(k)
 const arc=new T.TorusGeometry(.9,.091,6,18,4.7).rotateX(-1.07)
 const globe=new T.SphereGeometry(.92,12,8).scale(1,.83,1)
 const dot=new T.SphereGeometry(.22,8,5).translate(-.36,.61,.3)
 const nodes=Array.from({length:3},(_,j)=>rig.make('Air pearl '+j,[rig.part(globe,blue),rig.part(arc,foam),rig.part(dot,foam)]))
 // Follow each plume separately between exposures. Pin the final pop to
 // the last exposure even when the clip doesn't end on a simulation tick.
 const seq=track.map(([end,list],i)=>({start:i?track[i-1][0]:0,end,
  dots:list.filter(a=>a[2]>=1223&&a[2]<=1227).map(([x,y,id])=>{
   const [,,w,h]=atlas[id]
   return {id,x:(x+w/2)/44.8,z:(y+h/2-4)/44.8,r:Math.max(.028,w/90)}
  })}))
 let prev=[]
 for(const {dots} of seq){
  const available=new Set([0,1,2])
  for(const a of dots){
   const near=prev.filter(p=>available.has(p.slot)&&p.id!==1225&&p.id!==1227&&Math.abs(p.x-a.x)<.074&&a.z<=p.z+.014)
    .sort((p,q)=>Math.abs(p.x-a.x)-Math.abs(q.x-a.x))[0]
   if(near){a.slot=near.slot;available.delete(a.slot);a.prev=near;near.next=true}
  }
  for(const a of dots)if(a.slot===undefined){a.slot=[...available][0];available.delete(a.slot)}
  prev=dots
 }
 return (t,level)=>{
  const ms=duration*t,row=seq.find(r=>ms<r.end-1e-6)
  if(!row)return
  const f=(ms-row.start)/(row.end-row.start)
  for(const a of row.dots){
   const p=a.prev||a,o=nodes[a.slot]
   const pop=a.next?0:smooth(.61,1,f),w=a.prev?1:.32+.68*smooth(0,.43,f)
   const r=(p.r+(a.r-p.r)*f)*w*(1-pop)*(1+.15*Math.sin(f*3.14))
   o.position.set(p.x+(a.x-p.x)*f,level+.6*r+.014*pop,p.z+(a.z-p.z)*f)
   o.scale.set(r,r*(1-pop),r)
   o.quaternion.copy(rot(0,19*Math.sin(t*12+a.slot)))
  }
 }
}
